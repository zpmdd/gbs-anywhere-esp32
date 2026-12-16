#include "network.h"
#include "recipe_follow.h"
#ifdef HUB_GRINDER
#include "hub_grinder_standby.h"
#ifndef GBS_WORKER_TEST
#include "hub_touchscreen.h"
#include "hub_ble.h"
#include "hub_shot_log.h"
#include "hub_state_keeper.h"
#include "hub_wifi.h"
#endif
#endif
#include "hub_features.h"
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifdef GBS_WORKER_TEST
#include "../tests/worker_platform.h"
#else
#include "esp_heap_caps.h"
#include "esp_attr.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "hub_config.h"
#include "hub_cloud.h"
#include "hub_wifi.h"
#include "hub_grinder.h"
#include "hub_command_coordinator.h"
#include "hub_version.h"
#include "hub_features.h"
#include "pairing_client.h"
#include "hub_onboarding.h"
#endif

static const char *TAG = "gbs";
static atomic_bool wifi_online, desired_active;
// One admission gate prevents an OTA from interrupting or accepting a grinder job.
static atomic_int admission; // 0 idle, 1 job, 2 maintenance, 3 read-only recipe probe
bool hub_grinder_busy(void)
{
    return atomic_load(&admission) != 0
#ifndef GBS_WORKER_TEST
        || gbs_pair_client_busy()
#endif
        ;
}
bool hub_grinder_begin_maintenance(void)
{
#ifndef GBS_WORKER_TEST
    if (gbs_pair_client_busy()) return false;
#endif
    int idle=0;
    return atomic_compare_exchange_strong(&admission,&idle,2);
}
bool hub_grinder_begin_pairing_configuration(void)
{
    int idle=0;
    return atomic_compare_exchange_strong(&admission,&idle,2);
}
void hub_grinder_end_maintenance(void)
{
    int updating=2;
    atomic_compare_exchange_strong(&admission,&updating,0);
}
bool hub_grinder_begin_recipe_probe(void)
{
    int idle = 0;
    return atomic_compare_exchange_strong(&admission, &idle, 3);
}
void hub_grinder_end_recipe_probe(void)
{
    int probing = 3;
    atomic_compare_exchange_strong(&admission, &probing, 0);
}
#ifndef GBS_WORKER_TEST
static SemaphoreHandle_t state_mutex;
static EXT_RAM_BSS_ATTR char state_json[6144];
static atomic_bool configured, startup_failed;
#endif
static nvs_handle_t journal_nvs;
static gbs_ledger_t ledger;
static bool active, cloud_initialized, have_job, pending, accepted, canceled, ongoing_missing, invalid_coffee;
static gbs_health_t cloud_health, grinder_health;
static bool baseline_jobs = true, storage_ok = true;
static gbs_job_t current;
static gbs_coffee_t latest, answer;
static gbs_coffee_t last_result;
static char last_job_uuid[37];
static char event_uuid[37], issue[192], storage_issue[128], api_status[80];
static int64_t job_deadline_us, answer_deadline_us;
static int64_t next_jobs;
static uint32_t accepts;
static int64_t pairing_refused_since_us = -1;
static bool pairing_problem;

enum { ECHO_ABSENT, ECHO_MATCH, ECHO_MISMATCH };
typedef struct {
    char grind_uuid[37], brew_uuid[37], status[80];
    int64_t coffee_ms, observed_ms, last_accept_ms, request_ms, response_ms;
    uint32_t accepts, duration_ms, mass_mg;
    int32_t http_status, transport;
    uint8_t type_echo, grind_echo, canceled;
} feedback_receipt_t;

static feedback_receipt_t last_receipt;
static int64_t result_observed_ms, job_last_accept_ms;
static unsigned job_accepts;

static unsigned reply_echo(const cJSON *reply, const char *key, const char *expected, bool uuid)
{
    const cJSON *field = cJSON_GetObjectItemCaseSensitive(reply, key);
    if (!field) return ECHO_ABSENT;
    if (!cJSON_IsString(field)) return ECHO_MISMATCH;
    int cmp = uuid ? strcasecmp(field->valuestring, expected) : strcmp(field->valuestring, expected);
    return cmp == 0 ? ECHO_MATCH : ECHO_MISMATCH;
}

static void restore_feedback_receipt(esp_err_t read_error, size_t size)
{
    const feedback_receipt_t *r = &last_receipt;
    bool valid = read_error == ESP_OK && size == sizeof(*r)
        && r->grind_uuid[36] == 0 && gbs_uuid_valid(r->grind_uuid)
        && r->brew_uuid[36] == 0 && gbs_uuid_valid(r->brew_uuid)
        && memchr(r->status, 0, sizeof(r->status)) && r->type_echo <= ECHO_MISMATCH
        && r->grind_echo <= ECHO_MISMATCH && r->canceled <= 1;
    if (!valid) memset(&last_receipt, 0, sizeof(last_receipt));
}

static void add_feedback_receipt(cJSON *parent)
{
    if (!last_receipt.grind_uuid[0]) return;
    const char *const echoes[] = {"absent", "match", "mismatch"};
    const feedback_receipt_t *r = &last_receipt;
    cJSON *j = cJSON_AddObjectToObject(parent, "last_feedback_receipt");
    if (!j) return;
    cJSON_AddStringToObject(j, "grind_uuid", r->grind_uuid);
    cJSON_AddStringToObject(j, "brew_event_uuid", r->brew_uuid);
    cJSON_AddNumberToObject(j, "accepts", r->accepts);
    cJSON_AddNumberToObject(j, "last_accept_ms", r->last_accept_ms);
    cJSON_AddNumberToObject(j, "coffee_ms", r->coffee_ms);
    cJSON_AddNumberToObject(j, "observed_ms", r->observed_ms);
    cJSON_AddNumberToObject(j, "request_ms", r->request_ms);
    cJSON_AddNumberToObject(j, "response_ms", r->response_ms);
    cJSON_AddNumberToObject(j, "duration_final_ms", r->duration_ms);
    cJSON_AddNumberToObject(j, "mass_final_mg", r->mass_mg);
    cJSON_AddBoolToObject(j, "canceled", r->canceled != 0);
    cJSON_AddNumberToObject(j, "http_status", r->http_status);
    cJSON_AddStringToObject(j, "transport", esp_err_to_name(r->transport));
    cJSON_AddStringToObject(j, "api_status", r->status);
    cJSON_AddStringToObject(j, "reply_type", echoes[r->type_echo]);
    cJSON_AddStringToObject(j, "reply_grind", echoes[r->grind_echo]);
}

static void note_health(gbs_health_t *health, bool ok, const gbs_request_info_t *request,
                        esp_err_t err, const char *api_status)
{
    uint32_t recoveries = health->recoveries;
    char previous[sizeof(health->error)];
    strcpy(previous, health->error);
    gbs_health_update(health, ok, request->operation, request->http_status,
                      esp_err_to_name(err), api_status, gbs_now_ms());
    const char *name = health == &grinder_health ? "grinder" : "cloud";
    if (!ok && strcmp(previous, health->error)) ESP_LOGW(TAG, "%s %s; retrying", name, health->error);
    if (health->recoveries != recoveries) ESP_LOGI(TAG, "%s connection recovered", name);
}

static esp_err_t read_coffee(gbs_coffee_t *coffee)
{
    esp_err_t err = gbs_cloud_coffee(coffee);
    note_health(&cloud_health, err == ESP_OK, &gbs_cloud_request, err, "");
    return err;
}

#ifdef HUB_GRINDER
// Worker-owned display evidence. Only a just-finished, journaled cup can arm
// the read. A restored receipt or an old successful measurement cannot arm it.
static struct {
    char grind[37], brew[37];
    int64_t due_us, expires_us;
    esp_err_t error;
    unsigned elapsed_ms, attempts;
    gbs_export_info_t io;
    bool checking;
    gbs_spacing_t spacing;
} adjustment;

static bool adjustment_current(void)
{
    return storage_ok && !have_job && !pending && last_job_uuid[0] &&
        !strcmp(ledger.last_outcome, "success") && !last_receipt.canceled &&
        last_receipt.transport == ESP_OK && last_receipt.http_status == 200 &&
        !strcmp(last_receipt.status, "Ok") && !strcmp(last_job_uuid, last_receipt.grind_uuid) &&
        last_receipt.brew_uuid[0];
}

static void adjustment_observe(void)
{
    if (!adjustment_current()) {
        memset(&adjustment, 0, sizeof(adjustment));
        return;
    }
    int64_t now = esp_timer_get_time();
    if (strcmp(adjustment.grind, last_job_uuid) || strcmp(adjustment.brew, last_receipt.brew_uuid)) {
        strcpy(adjustment.grind, last_job_uuid);
        strcpy(adjustment.brew, last_receipt.brew_uuid);
        adjustment.spacing = (gbs_spacing_t){0};
        adjustment.error = ESP_OK;
        adjustment.elapsed_ms = 0;
        adjustment.attempts = 0;
        adjustment.io = (gbs_export_info_t){0};
        adjustment.due_us = now + 1200000;
        adjustment.expires_us = now + 18000000;
        adjustment.checking = true;
    }
    if (adjustment.checking && now >= adjustment.expires_us) {
        adjustment.checking = false;
        adjustment.error = ESP_ERR_TIMEOUT;
    }
}

// Run after publishing success and after a subsequent healthy job-list poll.
// Serialize with recipe probes, pairing and OTA. No delivery or journal writes.
static void adjustment_tick(bool polled)
{
    if (!adjustment.checking || !polled || !adjustment_current() ||
        !active || !atomic_load(&desired_active) || !grinder_health.ok ||
        strcmp(grinder_health.operation, "brewJobs") || strcmp(api_status, "Ok") ||
        grinder_health.last_ok_ms <= last_receipt.response_ms ||
        esp_timer_get_time() < adjustment.due_us || esp_timer_get_time() >= adjustment.expires_us ||
        hub_grinder_standby_active() || hub_command_idle_background_deferred() ||
        !hub_grinder_begin_recipe_probe()) return;
    gbs_adjustment_cup_t cup = {
        .grind_uuid = adjustment.grind, .brew_uuid = adjustment.brew,
        .duration_ms = last_receipt.duration_ms, .mass_mg = last_receipt.mass_mg
    };
    gbs_spacing_t spacing = {0};
    gbs_export_info_t io = {0};
    int64_t start = esp_timer_get_time();
    esp_err_t err = gbs_grinder_spacing(&cup, adjustment.expires_us, &spacing, &io);
    int64_t end = esp_timer_get_time();
    hub_grinder_end_recipe_probe();
    // NOT_FINISHED means the shared transport was busy before any request.
    if (err == ESP_ERR_NOT_FINISHED) return;
    adjustment.io = io;
    ++adjustment.attempts;
    unsigned elapsed = (unsigned)((end - start) / 1000);
    adjustment.elapsed_ms += elapsed;
    ESP_LOGI(TAG, "adjustment attempt=%u stage=%s login_ms=%u bytes=%u elapsed_ms=%u result=%s",
             adjustment.attempts, io.stage, io.login_ms, io.bytes, elapsed, esp_err_to_name(err));
    // Retry a timeout only after yielding to the next healthy job poll. Never
    // restart the cup window or retry a rejected / mismatched snapshot.
    if (err == ESP_ERR_TIMEOUT && adjustment.attempts == 1 && adjustment.expires_us - end >= 6000000) {
        adjustment.due_us = end + 250000;
        return;
    }
    adjustment.checking = false;
    adjustment.error = end < adjustment.expires_us ? err : ESP_ERR_TIMEOUT;
    if (adjustment.error == ESP_OK) adjustment.spacing = spacing;
}

static void adjustment_json(cJSON *parent)
{
    if (!adjustment_current() || strcmp(last_job_uuid, adjustment.grind) ||
        strcmp(last_receipt.brew_uuid, adjustment.brew)) return;
    cJSON *j = cJSON_AddObjectToObject(parent, "adjustment");
    if (!j) return;
    cJSON_AddStringToObject(j, "grind_uuid", adjustment.grind);
    cJSON_AddStringToObject(j, "state", adjustment.checking ? "checking" :
        adjustment.spacing.grind_um10 ? "confirmed" : "unknown");
    cJSON_AddNumberToObject(j, "elapsed_ms", adjustment.elapsed_ms);
    cJSON_AddNumberToObject(j, "attempts", adjustment.attempts);
    if (adjustment.io.stage) {
        cJSON_AddStringToObject(j, "stage", adjustment.io.stage);
        cJSON_AddNumberToObject(j, "login_ms", adjustment.io.login_ms);
        cJSON_AddNumberToObject(j, "download_bytes", adjustment.io.bytes);
    }
    if (adjustment.error != ESP_OK) cJSON_AddStringToObject(j, "error", esp_err_to_name(adjustment.error));
    if (adjustment.spacing.grind_um10) {
        cJSON_AddNumberToObject(j, "grind_um10", adjustment.spacing.grind_um10);
        cJSON_AddNumberToObject(j, "recipe_um10", adjustment.spacing.recipe_um10);
        int delta = (int)adjustment.spacing.recipe_um10 - adjustment.spacing.grind_um10;
        cJSON_AddNumberToObject(j, "delta_um10", delta);
        cJSON_AddStringToObject(j, "direction", delta > 0 ? "coarser" : delta < 0 ? "finer" : "unchanged");
    }
}
#endif

static void add_display_state(cJSON *j)
{
    add_feedback_receipt(j);
#ifdef HUB_GRINDER
    adjustment_json(j);
    cJSON_AddBoolToObject(j, "follow_enabled", hub_grinder_follow_enabled());
    cJSON_AddBoolToObject(j, "grinder_standby", hub_grinder_standby_active());
    cJSON_AddNumberToObject(j, "standby_failures", hub_grinder_standby_failures());
    cJSON_AddBoolToObject(j, "wifi_power_save", hub_wifi_modem_sleep());
#endif
    cJSON_AddNumberToObject(j, "uptime_ms", esp_timer_get_time() / 1000);
    cJSON_AddBoolToObject(j, "have_job", have_job);
    cJSON_AddBoolToObject(j, "pending", pending);
    cJSON_AddBoolToObject(j, "canceling", pending && canceled);
    cJSON_AddBoolToObject(j, "coffee_invalid", invalid_coffee);
    cJSON_AddBoolToObject(j, "baseline_pending", baseline_jobs || !cloud_initialized);
    cJSON_AddNumberToObject(j, "watermark_ms", ledger.watermark_ms);
    cJSON_AddNumberToObject(j, "job_deadline_ms", have_job && !pending ? job_deadline_us / 1000 : 0);
    cJSON_AddNumberToObject(j, "answer_deadline_ms", pending ? answer_deadline_us / 1000 : 0);
    cJSON_AddNumberToObject(j, "grinder_retry_at_ms", next_jobs / 1000);
    cJSON_AddBoolToObject(j, "mode_change_failed", !strcmp(issue, "mode persistence failed"));
    cJSON_AddStringToObject(j, "flow_job_uuid", have_job ? current.uuid : last_job_uuid);
    const gbs_coffee_t *result = have_job ? (pending && !canceled ? &answer : NULL) : &last_result;
    bool result_valid = result && result->usable;
    cJSON_AddBoolToObject(j, "flow_result_valid", result_valid);
    if (result_valid) {
        if (result->recipe_mass) cJSON_AddNullToObject(j, "flow_result_grams");
        else cJSON_AddNumberToObject(j, "flow_result_grams", result->mass_mg / 1000.0);
        cJSON_AddStringToObject(j, "flow_weight_source", result->recipe_mass ? "recipe_target" : "measured");
        cJSON_AddNumberToObject(j, "flow_protocol_grams", result->mass_mg / 1000.0);
        cJSON_AddNumberToObject(j, "flow_result_seconds", result->duration_ms / 1000.0);
        cJSON_AddNumberToObject(j, "flow_protocol_seconds", gbs_grinder_duration_ms(result->duration_ms) / 1000.0);
    }
    if (!canceled && answer.usable &&
        (pending || (!have_job && !strcmp(ledger.last_outcome, "delivery_unknown")))) {
        if (answer.recipe_mass) cJSON_AddNullToObject(j, "unconfirmed_grams");
        else cJSON_AddNumberToObject(j, "unconfirmed_grams", answer.mass_mg / 1000.0);
        cJSON_AddNumberToObject(j, "unconfirmed_seconds", answer.duration_ms / 1000.0);
    }
}

#ifndef GBS_WORKER_TEST
static void publish(const char *phase)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return;
    cJSON_AddStringToObject(j, "firmware", LAMABUDDY_FIRMWARE_VERSION);
    cJSON_AddStringToObject(j, "upstream", "companion 423e086; upstream reviewed ebaac65");
    cJSON_AddStringToObject(j, "build", esp_app_get_description()->version);
    cJSON_AddStringToObject(j, "mode", active ? "active" : "monitor");
    cJSON_AddStringToObject(j, "phase", phase);
    cJSON_AddBoolToObject(j, "grinder_disabled", !hub_features_grinder_enabled());
    cJSON_AddStringToObject(j, "clock_status", hub_cloud_time_status());
    cJSON_AddBoolToObject(j, "cloud_app_check", hub_cloud_app_check_suggested());
    cJSON_AddBoolToObject(j, "cloud_policy_required", hub_cloud_policy_acceptance_required());
    add_display_state(j);
    gbs_recipe_follow_diagnostics(j);
    cJSON_AddBoolToObject(j, "wifi", atomic_load(&wifi_online));
    cJSON_AddBoolToObject(j, "grinder", grinder_health.ok && atomic_load(&wifi_online));
    cJSON_AddBoolToObject(j, "cloud", cloud_health.ok && atomic_load(&wifi_online));
    cJSON_AddBoolToObject(j, "storage", storage_ok);
    const char *problem = !storage_ok ? storage_issue : issue[0] ? issue :
                          grinder_health.error[0] ? grinder_health.error : cloud_health.error;
    const char *source = !storage_ok ? "storage" : issue[0] ? "task" :
                         grinder_health.error[0] ? "grinder" : cloud_health.error[0] ? "cloud" : "";
    cJSON_AddStringToObject(j, "issue", problem);
    cJSON_AddStringToObject(j, "issue_source", source);
    cJSON_AddBoolToObject(j, "pairing_required", pairing_problem);
    char pairing_json[1024];
    if (gbs_pair_client_json(pairing_json, sizeof(pairing_json)))
        cJSON_AddItemToObject(j, "pairing", cJSON_Parse(pairing_json));
    cJSON *connections = cJSON_AddObjectToObject(j, "connections");
    cJSON_AddItemToObject(connections, "grinder", gbs_health_json(&grinder_health));
    cJSON_AddItemToObject(connections, "cloud", gbs_health_json(&cloud_health));
    cJSON_AddNumberToObject(j, "grinder_retry_s", next_jobs > esp_timer_get_time() ?
        (next_jobs - esp_timer_get_time()) / 1000000 + 1 : 0);
    cJSON_AddNumberToObject(j, "job_remaining_s", have_job && !pending && job_deadline_us > esp_timer_get_time() ?
        (job_deadline_us - esp_timer_get_time()) / 1000000 : 0);
    cJSON_AddStringToObject(j, "last_outcome", ledger.last_outcome);
    cJSON_AddStringToObject(j, "grind_uuid", have_job ? current.uuid : "");
    cJSON_AddNumberToObject(j, "target_seconds", have_job ? current.target_ms / 1000.0 : 0);
    cJSON_AddNumberToObject(j, "target_grams", have_job ? current.target_grams : 0);
    cJSON_AddNumberToObject(j, "latest_coffee_ms", latest.time_ms);
    cJSON_AddNumberToObject(j, "latest_seconds", latest.duration_ms / 1000.0);
    cJSON_AddNumberToObject(j, "latest_grams", latest.mass_mg / 1000.0);
    cJSON_AddNumberToObject(j, "successes", ledger.successes);
    cJSON_AddNumberToObject(j, "accepts_this_boot", accepts);
    cJSON_AddNumberToObject(j, "last_success_seconds", ledger.last_duration_ms / 1000.0);
    if (ledger.last_mass_mg) cJSON_AddNumberToObject(j, "last_success_grams", ledger.last_mass_mg / 1000.0);
    else cJSON_AddNullToObject(j, "last_success_grams");
    cJSON_AddNumberToObject(j, "now_ms", gbs_now_ms());
    cJSON_AddNumberToObject(j, "uptime_s", esp_timer_get_time() / 1000000);
    cJSON_AddNumberToObject(j, "free_internal", heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(j, "largest_internal", heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(j, "free_psram", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    cJSON_AddNumberToObject(j, "worker_stack_free", uxTaskGetStackHighWaterMark(NULL));
    char *text = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    if (text) {
        xSemaphoreTake(state_mutex, portMAX_DELAY);
        if (strlen(text) < sizeof(state_json)) strcpy(state_json, text);
        xSemaphoreGive(state_mutex);
        cJSON_free(text);
    }
}
#endif

static bool save_ledger(bool include_receipt)
{
    esp_err_t err = nvs_set_blob(journal_nvs, "ledger", &ledger, sizeof(ledger));
    if (err == ESP_OK && include_receipt &&
        nvs_set_blob(journal_nvs, "receipt_v1", &last_receipt, sizeof(last_receipt)) != ESP_OK)
        ESP_LOGW(TAG, "Could not save feedback diagnostics");
    if (err == ESP_OK) err = nvs_commit(journal_nvs);
    if (err != ESP_OK) {
        storage_ok = false;
        snprintf(storage_issue, sizeof(storage_issue), "journal failed: %s", esp_err_to_name(err));
        ESP_LOGE(TAG, "%s; refusing further result delivery", storage_issue);
    }
    return err == ESP_OK;
}

static void restore_ledger(esp_err_t read_error, size_t size)
{
    if (read_error == ESP_ERR_NVS_NOT_FOUND) { memset(&ledger, 0, sizeof(ledger)); ledger.version = 1; }
    else if (read_error != ESP_OK || size != sizeof(ledger) || !gbs_ledger_valid(&ledger)) {
        memset(&ledger, 0, sizeof(ledger));
        storage_ok = false; strcpy(storage_issue, "invalid journal; result delivery disabled");
    }
    if (storage_ok && ledger.inflight[0]) {
        gbs_remember(&ledger, ledger.inflight);
        strcpy(ledger.last_outcome, "interrupted_by_restart");
        ledger.inflight[0] = 0; save_ledger(false);
    } else if (storage_ok && !strcmp(ledger.last_outcome, "success")) {
        // Keep the last measurement as history, not a current cup after a cold boot.
        ledger.last_outcome[0] = 0;
    }
}

static void finish_job(const char *outcome)
{
    gbs_recipe_follow_cancel();
#if defined(HUB_GRINDER) && !defined(GBS_WORKER_TEST)
    hub_shot_job_end(!strcmp(outcome, "success"));
#endif
    // Retain display evidence across a result and acknowledgement in one worker tick.
    snprintf(last_job_uuid, sizeof(last_job_uuid), "%s", current.uuid);
    last_result = pending && !canceled && answer.usable ? answer : (gbs_coffee_t){0};
    snprintf(ledger.last_outcome, sizeof(ledger.last_outcome), "%s", outcome);
    ledger.inflight[0] = 0;
    save_ledger(last_receipt.grind_uuid[0] && !strcmp(last_receipt.grind_uuid, current.uuid));
    have_job = pending = accepted = ongoing_missing = false;
    atomic_store(&admission,0);
    ESP_LOGI(TAG, "job ended: %s", outcome);
}

static esp_err_t grinder_call(const char *endpoint, cJSON *body, cJSON **reply)
{
    if (!body) { strcpy(api_status, "NoMemory"); return ESP_ERR_NO_MEM; }
    esp_err_t err = gbs_grinder(endpoint, body, reply, api_status);
    cJSON_Delete(body);
    if (strcmp(endpoint, "brewJobs") && strcmp(api_status, "LocalBusy"))
        note_health(&grinder_health, err == ESP_OK && (!strcmp(api_status, "Ok") || gbs_job_error(api_status)),
                    &gbs_grinder_request, err, api_status);
    return err;
}

static bool take_job(void)
{
    // Acceptance may succeed even when its reply is lost; an earlier absence is stale.
    ongoing_missing = false;
    cJSON *reply = NULL;
    esp_err_t err = grinder_call("brewAccept", gbs_accept_body(gbs_config.pairing_id, &current), &reply);
    cJSON_Delete(reply);
    if (err == ESP_OK && strcmp(api_status, "Ok") == 0) {
        accepted = true; ++accepts;
        ++job_accepts;
        job_last_accept_ms = gbs_now_ms();
        ESP_LOGI(TAG, "accepted grind=%s target_ms=%" PRIu32, current.uuid, current.target_ms);
        return true;
    }
    if (err == ESP_OK && pending && !strcmp(api_status, "ClientErrorBrewJobNotExisting")) {
        // As upstream: treat it as taken until brewDone explicitly says otherwise.
        accepted = true;
        return true;
    }
    return false;
}

static void prepare_answer(const gbs_coffee_t *coffee, bool cancel)
{
    gbs_recipe_follow_cancel();
    canceled = cancel;
    answer = *coffee;
    result_observed_ms = gbs_now_ms();
    // Keep the existing random v4 fallback for devices with non-v4 job IDs.
    if (!gbs_brew_uuid_from_grind(current.uuid, event_uuid)) gbs_uuid(event_uuid);
    pending = true;
    answer_deadline_us = esp_timer_get_time() + (cancel ? 20000000LL : 120000000LL);
    if (coffee->time_ms > ledger.watermark_ms) ledger.watermark_ms = coffee->time_ms;
    strcpy(ledger.last_outcome, cancel ? "pending_cancel" : "pending_result");
    save_ledger(false);
    ESP_LOGI(TAG, "prepared %s grind=%s event=%s ms=%" PRIu32 " mg=%" PRIu32,
             cancel ? "Canceled" : "Success", current.uuid, event_uuid, coffee->duration_ms, coffee->mass_mg);
}

static void send_answer(void)
{
    if (!storage_ok || !atomic_load(&desired_active)) return;
    if (esp_timer_get_time() > answer_deadline_us) {
        strcpy(issue, "result delivery timed out"); finish_job("delivery_expired"); return;
    }
    if (!accepted && !take_job()) {
        if (!strncmp(api_status, "ClientError", 11) && !gbs_job_error(api_status)) {
            snprintf(issue, sizeof(issue), "brewAccept refused: %.79s", api_status);
            finish_job("delivery_refused");
        }
        return;
    }
    cJSON *reply = NULL;
    int64_t request_ms = gbs_now_ms();
    esp_err_t err = grinder_call("brewDone", gbs_done_body(gbs_config.pairing_id, &current, &answer,
                                                         event_uuid, canceled), &reply);
    if (!strcmp(api_status, "LocalBusy")) { cJSON_Delete(reply); return; }
    last_receipt = (feedback_receipt_t){
        .coffee_ms=answer.time_ms, .observed_ms=result_observed_ms, .last_accept_ms=job_last_accept_ms,
        .request_ms=request_ms, .response_ms=gbs_now_ms(), .accepts=job_accepts,
        .duration_ms=canceled ? 0 : gbs_grinder_duration_ms(answer.duration_ms),
        .mass_mg=canceled ? 0 : answer.mass_mg, .canceled=canceled,
        .http_status=(!strcmp(api_status,"NoMemory") || !strcmp(api_status,"PairingInProgress")) ? 0 : gbs_grinder_request.http_status,
        .transport=err,
        .type_echo=reply_echo(reply, "msgType", "brewDoneRes", false),
        .grind_echo=reply_echo(reply, "grindUuid", current.uuid, true)
    };
    memcpy(last_receipt.grind_uuid, current.uuid, sizeof(last_receipt.grind_uuid));
    memcpy(last_receipt.brew_uuid, event_uuid, sizeof(last_receipt.brew_uuid));
    snprintf(last_receipt.status, sizeof(last_receipt.status), "%s", api_status);
    cJSON_Delete(reply);
    /* Older replies can omit echoes. An explicit mismatch cannot confirm this request,
     * including an error that would otherwise cause the same result to be retried. */
    if (err == ESP_OK && (last_receipt.type_echo == ECHO_MISMATCH || last_receipt.grind_echo == ECHO_MISMATCH)) {
        strcpy(issue, "brewDone reply type or grind ID mismatch");
        finish_job("delivery_unknown");
        return;
    }
    if (err == ESP_OK && strcmp(api_status, "Ok") == 0) {
        if (!canceled) {
            ++ledger.successes;
            ledger.last_duration_ms = answer.duration_ms;
            ledger.last_mass_mg = answer.recipe_mass ? 0 : answer.mass_mg;
        }
        issue[0] = 0;
        finish_job(canceled ? (invalid_coffee ? "invalid_coffee" : "canceled") : "success");
    } else if (err == ESP_OK && strcmp(api_status, "ClientErrorOngoingJobNotExisting") == 0) {
        accepted = false;
        ongoing_missing = true;
    } else {
        // shortcut: ambiguous delivery is not replayed; add retries only after verifying device idempotency.
        snprintf(issue, sizeof(issue), "brewDone %s: %.79s", err == ESP_OK ? "refused" : "outcome unknown", api_status);
        finish_job(err == ESP_OK ? "delivery_refused" : "delivery_unknown");
    }
}

#ifdef HUB_GRINDER
static void observe_grinder(esp_err_t err)
{
    hub_grinder_probe_t result = HUB_PROBE_INCONCLUSIVE;
    if (!hub_wifi_station_has_ip()) result = HUB_PROBE_NETWORK_DOWN;
    else {
        if (gbs_grinder_request.http_status >= 100 && (err == ESP_OK || err == ESP_ERR_INVALID_RESPONSE))
            result = HUB_PROBE_REACHABLE;
        else if (!strcmp(api_status, "TransportError") && gbs_grinder_request.endpoint_unreachable)
            result = HUB_PROBE_UNREACHABLE;
    }
    if (hub_grinder_standby_observe(result, esp_timer_get_time() / 1000)
        && !have_job && hub_touchscreen_begin_sleep()) {
        hub_grinder_standby_confirm();
        hub_touchscreen_end_sleep();
    }
    hub_wifi_follow_standby(hub_grinder_standby_active());
}
#endif

static void jobs_tick(void)
{
    cJSON *request = cJSON_CreateObject(), *reply = NULL;
    if (!request || !cJSON_AddNumberToObject(request, "version", 1) ||
        !cJSON_AddNumberToObject(request, "pairingId", gbs_config.pairing_id)) {
        cJSON_Delete(request); return;
    }
    esp_err_t err = grinder_call("brewJobs", request, &reply);
#ifdef HUB_GRINDER
    observe_grinder(err);
#endif
    if (!strcmp(api_status, "LocalBusy")) { cJSON_Delete(reply); return; }
    if (err == ESP_OK && gbs_grinder_request.http_status == 403 && !gbs_job_error(api_status)) {
        int64_t now = esp_timer_get_time();
        if (pairing_refused_since_us < 0) pairing_refused_since_us = now;
        pairing_problem = now - pairing_refused_since_us >= 60000000LL;
#ifndef GBS_WORKER_TEST
        if (pairing_problem && !have_job) gbs_pair_client_refused();
#endif
    } else {
        // A timeout or any other response interrupts consecutive refusals.
        pairing_refused_since_us = -1;
        pairing_problem = false;
    }
    if (err != ESP_OK || strcmp(api_status, "Ok")) {
        note_health(&grinder_health, false, &gbs_grinder_request, err, api_status);
        cJSON_Delete(reply); return;
    }
    const cJSON *jobs = cJSON_GetObjectItemCaseSensitive(reply, "brewJobs");
    if (!cJSON_IsArray(jobs) || cJSON_GetArraySize(jobs) > GBS_SEEN_CAP) {
        note_health(&grinder_health, false, &gbs_grinder_request, ESP_ERR_INVALID_RESPONSE, "InvalidJobs");
        cJSON_Delete(reply); return;
    }
#ifdef HUB_GRINDER
    /* Presence is local; accepting work still needs a trustworthy clock. */
    if (gbs_now_ms() < 1735689600000LL) { cJSON_Delete(reply); return; }
#endif
    const cJSON *item;
    gbs_job_t job, newest = {0};
    bool fresh = false, listed = false, changed = false;
    cJSON_ArrayForEach(item, jobs) {
        if (!gbs_parse_job(item, &job)) {
            note_health(&grinder_health, false, &gbs_grinder_request, ESP_ERR_INVALID_RESPONSE, "MalformedJob");
            cJSON_Delete(reply); return;
        }
        if (have_job && strcmp(job.uuid, current.uuid) == 0) listed = true;
        if (!gbs_seen(&ledger, job.uuid)) {
            newest = job; fresh = true;
            if (!active || baseline_jobs) { gbs_remember(&ledger, job.uuid); changed = true; }
        }
    }
    note_health(&grinder_health, true, &gbs_grinder_request, ESP_OK, "Ok");
    if (!active || baseline_jobs) {
        if (changed) save_ledger(false);
        if (baseline_jobs) ESP_LOGI(TAG, "job baseline captured; existing tasks will not be replayed");
        baseline_jobs = false;
        cJSON_Delete(reply); return;
    }
    if (!storage_ok) { cJSON_Delete(reply); return; }
    if (have_job) {
        if (listed) accepted = false;
        if (pending) {
            if (gbs_answer_gone(ongoing_missing, listed)) {
                strcpy(issue, canceled ? "cancellation expired" : "result not delivered: grinder no longer has the task");
                finish_job(canceled ? "canceled" : "delivery_expired");
            } else send_answer();
        }
        else if (fresh) {
            gbs_coffee_t empty = {0};
            prepare_answer(&empty, true);
            send_answer();
        } else if (listed) {
            if (!take_job() && !strncmp(api_status, "ClientError", 11)) {
                snprintf(issue, sizeof(issue), "grinder stopped waiting: %.79s", api_status);
                finish_job("job_disappeared");
            }
        } else accepted = true; // A lost accept reply is reconciled by the next job list, as in PR16.
        cJSON_Delete(reply); return;
    }
    if (!fresh) { cJSON_Delete(reply); return; }
    if (!cloud_initialized) {
#ifdef HUB_GRINDER
        /* The first post-standby list can already contain this cup. */
        if (!hub_grinder_follow_bound() || gbs_cloud_connect() != ESP_OK) { cJSON_Delete(reply); return; }
#else
        cJSON_Delete(reply); return;
#endif
    }
    // A successful baseline is mandatory before any new job can be accepted.
    gbs_coffee_t before;
    err = read_coffee(&before);
    if (err != ESP_OK || !atomic_load(&desired_active)) { cJSON_Delete(reply); return; }
    cloud_initialized = true;
    latest = before;
    int64_t now = gbs_now_ms();
    if (before.time_ms > now + 120000) {
        strcpy(issue, "cloud clock is ahead; job not accepted"); cJSON_Delete(reply); return;
    }
    int idle=0;
    if(!atomic_compare_exchange_strong(&admission,&idle,1)) { cJSON_Delete(reply); return; }
    // Rebase a pre-sync wake's future watermark only with a fresh job and Cloud baseline; keep seen IDs.
    if (ledger.watermark_ms > now) {
        ESP_LOGW(TAG, "rebasing future coffee watermark after clock synchronization");
        ledger.watermark_ms = 0;
    }
    if (before.time_ms > ledger.watermark_ms) ledger.watermark_ms = before.time_ms;
    if (now > ledger.watermark_ms) ledger.watermark_ms = now;
    cJSON_ArrayForEach(item, jobs) if (gbs_parse_job(item, &job)) gbs_remember(&ledger, job.uuid);
    current = newest;
    memcpy(ledger.inflight, current.uuid, sizeof(ledger.inflight));
    strcpy(ledger.last_outcome, "waiting_for_coffee");
    if (save_ledger(false)) {
        have_job = true; pending = accepted = ongoing_missing = invalid_coffee = false; issue[0] = 0;
        job_accepts = 0; job_last_accept_ms = 0; result_observed_ms = 0;
#if defined(HUB_GRINDER) && !defined(GBS_WORKER_TEST)
        hub_shot_job();
#endif
        job_deadline_us = esp_timer_get_time() + 180000000LL;
        gbs_recipe_follow_begin(current.uuid, hub_features_feedback_mode() == HUB_FEEDBACK_TIME && current.target_grams <= 0);
        if (take_job() && atomic_load(&desired_active)) {
#ifndef GBS_WORKER_TEST
            publish("waiting_for_coffee");
#endif
            // The baseline was just read; start recipe lookup before another Cloud result poll consumes its window.
            gbs_recipe_follow_tick(true);
        }
    } else atomic_store(&admission,0);
    cJSON_Delete(reply);
}

static void coffee_tick(void)
{
    gbs_coffee_t coffee;
    esp_err_t err = read_coffee(&coffee);
    if (err != ESP_OK) return;
    latest = coffee;
    if (!active || !have_job || pending || !storage_ok || !atomic_load(&desired_active)) return;
    if (coffee.time_ms > gbs_now_ms() + 120000) { strcpy(issue, "cloud timestamp rejected"); return; }
    gbs_coffee_t feedback;
    double target = current.target_grams;
    bool time_only = hub_features_feedback_mode() == HUB_FEEDBACK_TIME;
    if (time_only && target <= 0) gbs_recipe_follow_target(current.uuid, &target);
    if (hub_features_feedback_mode() != HUB_FEEDBACK_OFF &&
        gbs_coffee_feedback(&coffee, time_only, target, &feedback) && gbs_new_coffee(&feedback, ledger.watermark_ms)) {
        invalid_coffee = false;
#if defined(HUB_GRINDER) && !defined(GBS_WORKER_TEST)
        hub_shot_result(feedback.duration_ms, feedback.mass_mg, feedback.recipe_mass);
#endif
        prepare_answer(&feedback, false);
        send_answer();
    } else if (coffee.time_ms > ledger.watermark_ms) {
        // An incomplete record may be corrected under the same timestamp.
        if (!invalid_coffee) ESP_LOGW(TAG, "new cloud coffee invalid or missing measured weight");
        invalid_coffee = true;
        strcpy(issue, time_only ? "missing valid extraction time or matching recipe target" : "new cloud coffee invalid or missing measured weight");
    }
}

static void scheduled_coffee_tick(int64_t *next_cloud)
{
    int64_t now = esp_timer_get_time();
    if (!cloud_initialized || (now < *next_cloud
        && !(have_job && !pending && *next_cloud > now + 3000000))) return;
    // Leave an overdue idle read due; live jobs and their baselines do not wait.
    if (!have_job && !pending && hub_command_idle_background_deferred()) return;
    coffee_tick();
    *next_cloud = esp_timer_get_time()
        + (have_job && !pending ? 3000000 : cloud_health.ok ? 60000000 : 10000000);
}

#ifndef GBS_WORKER_TEST
static void apply_mode(void)
{
    bool requested = atomic_load(&desired_active);
    if (requested == active) return;
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("gbs_cfg", NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_set_u8(nvs, "active", requested ? 1 : 0);
        if (err == ESP_OK) err = nvs_commit(nvs);
        nvs_close(nvs);
    }
    if (err != ESP_OK) { strcpy(issue, "mode persistence failed"); atomic_store(&desired_active, active); return; }
    if (!strcmp(issue, "mode persistence failed")) issue[0] = 0;
    if (have_job) finish_job("stopped_by_mode_change");
    active = requested;
    baseline_jobs = true;
    ESP_LOGI(TAG, "mode=%s; taking a fresh baseline", active ? "active" : "monitor");
}

static void poll_jobs(int64_t now)
{
    jobs_tick();
    unsigned seconds = pairing_problem ? 60 : grinder_health.ok ? (active ? 2 : 5) :
                       gbs_retry_seconds(grinder_health.failures);
    int64_t finished = esp_timer_get_time();
#ifdef HUB_GRINDER
    if (hub_grinder_standby_active()) {
        next_jobs = now + 5000000;
        if (next_jobs < finished + 250000) next_jobs = finished + 250000;
        return;
    }
#else
    (void)now;
#endif
    next_jobs = finished + (int64_t)seconds * 1000000;
}

static void worker(void *unused)
{
    (void)unused;
    int64_t next_cloud = 0, next_status = 0;
    uint32_t configuration_generation = UINT32_MAX;
#ifdef HUB_GRINDER
    bool background_parked = false;
#endif
    for (;;) {
        hub_onboarding_tick();
        atomic_store(&wifi_online, hub_wifi_station_has_ip());
        if (!hub_features_grinder_enabled() || hub_features_feedback_mode() == HUB_FEEDBACK_OFF)
            atomic_store(&desired_active, false);
        apply_mode();
        if(atomic_load(&admission)==2) { publish("maintenance"); vTaskDelay(pdMS_TO_TICKS(500)); continue; }
        int64_t now = esp_timer_get_time();
        gbs_pair_client_tick();
        uint32_t generation = gbs_pair_client_generation();
        if (generation != configuration_generation) {
#ifdef HUB_GRINDER
            hub_grinder_follow_bind(false);
#endif
            configuration_generation = generation;
            cloud_initialized = false; baseline_jobs = true;
            next_cloud = next_jobs = 0;
            memset(&grinder_health, 0, sizeof(grinder_health));
            memset(&cloud_health, 0, sizeof(cloud_health));
            pairing_problem = false; pairing_refused_since_us = -1;
        }
        bool bound = hub_features_grinder_enabled() && gbs_pair_client_ready();
#ifdef HUB_GRINDER
        hub_grinder_follow_bind(bound);
        hub_wifi_follow_standby(hub_grinder_standby_active());
        if (background_parked && !hub_grinder_standby_active()) {
            background_parked = false;
            hub_ble_wake_worker();
            hub_state_keeper_request_recovery();
        }
#endif
        if (!bound) {
            atomic_store(&configured, false);
            publish(hub_features_grinder_enabled() ? "configuration_required" : "disabled");
            vTaskDelay(pdMS_TO_TICKS(200)); continue;
        }
        atomic_store(&configured, true);
        if (!atomic_load(&wifi_online)) {
#ifdef HUB_GRINDER
            hub_grinder_standby_observe(HUB_PROBE_NETWORK_DOWN, now / 1000);
#endif
            publish("wifi_waiting"); vTaskDelay(pdMS_TO_TICKS(1000)); continue;
        }
        bool polled = false;
#ifdef HUB_GRINDER
        if (hub_grinder_follow_bound()) {
            if (now >= next_jobs) { poll_jobs(now); polled = true; }
            if (hub_grinder_standby_active()) {
                background_parked = true;
                cloud_initialized = false;
                next_cloud = 0;
                if (polled) publish("grinder_standby");
                vTaskDelay(pdMS_TO_TICKS(250)); continue;
            }
        }
#endif
        if (gbs_now_ms() < 1735689600000LL) {
            publish("clock_waiting"); vTaskDelay(pdMS_TO_TICKS(1000)); continue;
        }
        if (!cloud_initialized && now >= next_cloud) {
            esp_err_t err = gbs_cloud_connect();
            if (err == ESP_OK) err = read_coffee(&latest);
            else note_health(&cloud_health, false, &gbs_cloud_request, err, "");
            cloud_initialized = err == ESP_OK;
            next_cloud = esp_timer_get_time() + (cloud_initialized ? 60000000 : 10000000);
            if (cloud_initialized) ESP_LOGI(TAG, "cloud connected; latest ms=%" PRIu32 " mg=%" PRIu32,
                                           latest.duration_ms, latest.mass_mg);
        }
        if (!polled && now >= next_jobs) { poll_jobs(now); polled = true; }
        if (have_job && !pending && esp_timer_get_time() >= job_deadline_us) {
            gbs_coffee_t empty = {0};
            prepare_answer(&empty, true); send_answer();
        }
        scheduled_coffee_tick(&next_cloud);
#ifdef HUB_GRINDER
        adjustment_observe();
#endif
        publish(!storage_ok ? "storage_error" : pairing_problem ? "pairing_required" :
                pending ? "sending" : have_job ? "waiting_for_coffee" :
                !grinder_health.ok ? "grinder_waiting" : !cloud_health.ok ? "cloud_waiting" : "ready");
        gbs_recipe_follow_tick(active && have_job && accepted && !pending && storage_ok && atomic_load(&desired_active));
#ifdef HUB_GRINDER
        adjustment_tick(polled);
#endif
        if (now >= next_status) {
            ESP_LOGI(TAG, "health active=%d grinder=%d cloud=%d internal=%u psram=%u stack=%u",
                     active, grinder_health.ok, cloud_health.ok, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned)uxTaskGetStackHighWaterMark(NULL));
            next_status = now + 60000000;
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

bool hub_grinder_state(char *buffer, size_t size)
{
    // Failed startup has no worker or writer; report it even if the mutex allocation failed.
    if (atomic_load(&startup_failed)) {
        if (!buffer || strlen(state_json) >= size) return false;
        strcpy(buffer, state_json);
        return true;
    }
    if (!state_mutex || !buffer || xSemaphoreTake(state_mutex, pdMS_TO_TICKS(10)) != pdTRUE) return false;
    bool fits = strlen(state_json) < size;
    if (fits) strcpy(buffer, state_json);
    xSemaphoreGive(state_mutex);
    return fits;
}

bool hub_grinder_set_active(bool enabled)
{
    if(enabled && (!atomic_load(&configured) || atomic_load(&admission)==2)) return false;
    if(enabled && (!gbs_pair_client_ready() || hub_features_feedback_mode()==HUB_FEEDBACK_OFF)) return false;
    if (!enabled) gbs_recipe_follow_cancel();
    atomic_store(&desired_active,enabled); return true;
}

static esp_err_t grinder_startup_failure(const char *stage, esp_err_t error)
{
    unsigned free_internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    unsigned largest_internal = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    const char *name = esp_err_to_name(error);
    // No allocations: this path must remain observable when internal RAM is exhausted.
    if (state_mutex) xSemaphoreTake(state_mutex, portMAX_DELAY);
    snprintf(state_json, sizeof(state_json),
             "{\"phase\":\"startup_failed\",\"startup_stage\":\"%s\",\"startup_error\":\"%s\","
             "\"startup_internal_free\":%u,\"startup_largest_internal\":%u,"
             "\"have_job\":false,\"pending\":false,\"baseline_pending\":true,"
             "\"issue_source\":\"startup\",\"issue\":\"Grinder startup failed: %s (%s)\"}",
             stage, name, free_internal, largest_internal, stage, name);
    atomic_store(&configured, false);
    atomic_store(&desired_active, false);
    atomic_store(&startup_failed, true);
    if (state_mutex) xSemaphoreGive(state_mutex);
    ESP_LOGE(TAG, "startup stage=%s error=%s internal_free=%u largest=%u",
             stage, name, free_internal, largest_internal);
    return error;
}

#if defined(HUB_GRINDER) && !defined(HUB_TOUCHSCREEN)
bool hub_grinder_set_follow(bool enabled)
{
    if (!hub_grinder_begin_maintenance()) return false;
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("gbs_display", NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        uint8_t saved;
        if (nvs_get_u8(nvs, "follow_grinder", &saved) != ESP_OK || saved != enabled) {
            err = nvs_set_u8(nvs, "follow_grinder", enabled);
            if (err == ESP_OK) err = nvs_commit(nvs);
        }
        nvs_close(nvs);
        if (err == ESP_OK) hub_grinder_follow_enable(enabled);
    }
    hub_grinder_end_maintenance();
    return err == ESP_OK;
}
#endif

esp_err_t hub_grinder_start(void)
{
#ifdef HUB_GRINDER
    nvs_handle_t display_nvs;
    uint8_t follow = 1;
    if (nvs_open("gbs_display", NVS_READONLY, &display_nvs) == ESP_OK) {
        (void)nvs_get_u8(display_nvs, "follow_grinder", &follow);
        nvs_close(display_nvs);
    }
    hub_grinder_follow_enable(follow == 1);
#endif
    state_mutex = xSemaphoreCreateMutex();
    if (!state_mutex) return grinder_startup_failure("state_mutex", ESP_ERR_NO_MEM);
    strcpy(state_json,"{\"phase\":\"booting\"}");
    esp_err_t err = gbs_load_config();
    bool have_configuration = err == ESP_OK;
    if (err != ESP_OK) {
        if (err == ESP_ERR_NO_MEM) return grinder_startup_failure("configuration", err);
        strcpy(state_json, "{\"phase\":\"configuration_required\"}");
        ESP_LOGI(TAG, "Grinder not configured; Hub and touchscreen remain available");
    }
    err = gbs_pair_client_init(have_configuration);
    if (err != ESP_OK) return grinder_startup_failure("pairing", err);
    err = nvs_open("gbs_run", NVS_READWRITE, &journal_nvs);
    if (err != ESP_OK) return grinder_startup_failure("journal_open", err);
    size_t size = sizeof(ledger);
    err = nvs_get_blob(journal_nvs, "ledger", &ledger, &size);
    restore_ledger(err, size);
    size = sizeof(last_receipt);
    err = nvs_get_blob(journal_nvs, "receipt_v1", &last_receipt, &size);
    restore_feedback_receipt(err, size);
    nvs_handle_t settings;
    err = nvs_open("gbs_cfg", NVS_READWRITE, &settings);
    if (err != ESP_OK) return grinder_startup_failure("settings_open", err);
    uint8_t saved = 0;
    err = nvs_get_u8(settings, "active", &saved);
    nvs_close(settings);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) return grinder_startup_failure("mode_read", err);
    active = saved == 1; atomic_store(&desired_active, active);
    err = gbs_recipe_follow_init();
    if (err != ESP_OK) return grinder_startup_failure("recipe_init", err);
    if (xTaskCreate(worker, "hub_grinder", 12288, NULL, 3, NULL) != pdPASS)
        return grinder_startup_failure("worker_task", ESP_ERR_NO_MEM);
    atomic_store(&configured,gbs_pair_client_ready());
    return ESP_OK;
}
#endif
