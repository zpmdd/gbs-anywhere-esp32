#include "pairing_client.h"
#include "pairing.h"
#include "network.h"
#include "hub_config.h"
#include "hub_features.h"
#include "hub_grinder.h"
#include "hub_wifi.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lwip/inet.h"
#include "lwip/sockets.h"

static SemaphoreHandle_t mutex;
static gbs_pairing_t pair;
static atomic_bool ready, busy;
static atomic_uint generation;
static bool configured;
static struct {
    gbs_pair_record_t record;
    char host[16], identity[37];
} saved;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static bool persist(void)
{
    if (!pair.dirty) return true;
    saved.record = pair.saved;
    snprintf(saved.host, sizeof(saved.host), "%s", gbs_config.grinder_host);
    snprintf(saved.identity, sizeof(saved.identity), "%s", gbs_config.device_id);
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("gbs_cfg", NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_set_blob(nvs, "pair_v1", &saved, sizeof(saved));
        if (err == ESP_OK) err = nvs_commit(nvs);
        nvs_close(nvs);
    }
    if (err != ESP_OK) { gbs_pair_storage_failed(&pair, now_ms()); atomic_store(&ready, false); return false; }
    pair.dirty = false;
    return true;
}

esp_err_t gbs_pair_client_init(bool have_config)
{
    mutex = xSemaphoreCreateMutex();
    if (!mutex) return ESP_ERR_NO_MEM;
    configured = have_config;
    atomic_store(&ready, false);
    atomic_store(&busy, false);
    gbs_pair_record_t record = {.version=1, .pairing_id=gbs_config.pairing_id};
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("gbs_cfg", NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    size_t size = sizeof(saved);
    err = nvs_get_blob(nvs, "pair_v1", &saved, &size);
    nvs_close(nvs);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) return err;
    if (err == ESP_OK) {
        if (size != sizeof(saved) || !memchr(saved.host, 0, sizeof(saved.host)) ||
            !memchr(saved.identity, 0, sizeof(saved.identity)) || !gbs_pair_record_valid(&saved.record)) return ESP_ERR_INVALID_STATE;
        if (!strcmp(saved.host, gbs_config.grinder_host) && !strcmp(saved.identity, gbs_config.device_id)) record = saved.record;
    }
    gbs_pair_init(&pair, &record, now_ms());
    if (!configured) pair.phase = GBS_PAIR_DISABLED;
    gbs_config.pairing_id = pair.saved.pairing_id;
    atomic_store(&ready, configured && gbs_pair_runtime_allowed(&pair));
    atomic_store(&busy, configured && !atomic_load(&ready));
    return ESP_OK;
}

bool gbs_pair_client_ready(void) { return atomic_load(&ready) && hub_features_grinder_enabled(); }
bool gbs_pair_client_busy(void) { return atomic_load(&busy) && hub_features_grinder_enabled(); }
uint32_t gbs_pair_client_generation(void) { return atomic_load(&generation); }

void gbs_pair_client_refused(void)
{
    if (!mutex || xSemaphoreTake(mutex, pdMS_TO_TICKS(100)) != pdTRUE) return;
    if (pair.phase == GBS_PAIR_PAIRED) {
        pair.phase = GBS_PAIR_ASKING;
        pair.issue = "saved_pairing_refused";
        pair.due_ms = now_ms();
        atomic_store(&ready, false);
        atomic_store(&busy, true);
    }
    xSemaphoreGive(mutex);
}

esp_err_t gbs_pair_client_setup(const char *host)
{
    struct in_addr ip;
    if (!host || strlen(host) >= sizeof(gbs_config.grinder_host) || inet_pton(AF_INET, host, &ip) != 1)
        return ESP_ERR_INVALID_ARG;
    uint32_t address = ntohl(ip.s_addr);
    if ((address >> 24) == 127 || (address >> 24) == 0 || (address >> 28) >= 14) return ESP_ERR_INVALID_ARG;
    if (!mutex || !hub_grinder_begin_pairing_configuration()) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(mutex, pdMS_TO_TICKS(100)) != pdTRUE) {
        hub_grinder_end_maintenance(); return ESP_ERR_TIMEOUT;
    }
    if (pair.saved.open || pair.inflight != GBS_PAIR_NONE || pair.phase == GBS_PAIR_HOLDING || pair.phase == GBS_PAIR_QUIET) {
        xSemaphoreGive(mutex); hub_grinder_end_maintenance(); return ESP_ERR_INVALID_STATE;
    }
    bool was_ready = atomic_exchange(&ready, false);
    gbs_config_t *next = calloc(1, sizeof(*next));
    esp_err_t err = next ? ESP_OK : ESP_ERR_NO_MEM;
    if (next) {
        *next = gbs_config;
        snprintf(next->grinder_host, sizeof(next->grinder_host), "%s", host);
        if (!next->device_id[0]) gbs_uuid(next->device_id);
        hub_machine_selection_identity_t machine = {0};
        if (hub_config_get_machine_selection_identity(&machine) == ESP_OK)
            snprintf(next->serial, sizeof(next->serial), "%s", machine.serial_number);
        if (!next->grinder_cert[0]) err = gbs_grinder_enroll_certificate(host, next->grinder_cert, sizeof(next->grinder_cert));
        else err = gbs_grinder_check_certificate(host, next->grinder_cert);
        if (err == ESP_OK) err = gbs_save_config(next);
    }
    if (err == ESP_OK) {
        gbs_config = *next;
        configured = true;
        // Address changes retain the existing identity and pin, but never an open request.
        gbs_pair_record_t record = {.version=1, .pairing_id=gbs_config.pairing_id};
        gbs_pair_init(&pair, &record, now_ms());
        pair.dirty = true;
        if (!persist()) err = ESP_FAIL;
        atomic_fetch_add(&generation, 1);
    }
    if (next) { memset(next, 0, sizeof(*next)); free(next); }
    atomic_store(&ready, err == ESP_OK ? gbs_pair_runtime_allowed(&pair) : was_ready && pair.phase != GBS_PAIR_STORAGE);
    atomic_store(&busy, configured && !atomic_load(&ready));
    xSemaphoreGive(mutex);
    hub_grinder_end_maintenance();
    return err;
}

static bool uint_field(const cJSON *j, const char *key, uint32_t *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, key);
    if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble) || v->valuedouble < 0 ||
        v->valuedouble > UINT32_MAX || floor(v->valuedouble) != v->valuedouble) return false;
    *out = (uint32_t)v->valuedouble; return true;
}

esp_err_t gbs_pair_client_action(const cJSON *j)
{
    const cJSON *action = cJSON_GetObjectItemCaseSensitive(j, "action");
    if (!cJSON_IsString(action)) return ESP_ERR_INVALID_ARG;
    if (!mutex || xSemaphoreTake(mutex, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_TIMEOUT;
    bool ok = false;
    uint32_t id = 0, code = 0;
    if (!strcmp(action->valuestring, "accepted") && uint_field(j, "applicationId", &id) && uint_field(j, "pairingCode", &code))
        ok = gbs_pair_confirm(&pair, id, code, now_ms());
    else if (!strcmp(action->valuestring, "pairing_id") && uint_field(j, "pairingId", &id))
        ok = gbs_pair_enter_id(&pair, id, now_ms());
    else if (!strcmp(action->valuestring, "restarted") && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "noPairingId")))
        ok = gbs_pair_retry_after_restart(&pair, now_ms());
    if (ok) ok = persist();
    xSemaphoreGive(mutex);
    return ok ? ESP_OK : ESP_ERR_INVALID_STATE;
}

void gbs_pair_client_tick(void)
{
    if (!mutex || !hub_features_grinder_enabled() || !hub_wifi_station_has_ip() ||
        xSemaphoreTake(mutex, pdMS_TO_TICKS(10)) != pdTRUE) return;
    if (!configured || pair.phase == GBS_PAIR_PAIRED || pair.phase == GBS_PAIR_STORAGE) {
        xSemaphoreGive(mutex); return;
    }
    gbs_pair_operation_t op = gbs_pair_due(&pair, now_ms());
    if (op != GBS_PAIR_NONE && persist()) {
        uint32_t application_id=pair.saved.application_id, candidate_id=pair.candidate_id;
        xSemaphoreGive(mutex);
        cJSON *reply = NULL;
        int http = 0;
        esp_err_t err = gbs_grinder_pair_request(op, application_id, candidate_id, &http, &reply);
        xSemaphoreTake(mutex, portMAX_DELAY);
        if (err == ESP_ERR_NOT_FINISHED) {
            pair.inflight = GBS_PAIR_NONE;
            pair.phase = op == GBS_PAIR_APPLY ? GBS_PAIR_APPLYING : op == GBS_PAIR_VERIFY ? GBS_PAIR_VERIFYING : GBS_PAIR_HOLDING;
            pair.due_ms = now_ms() + 1000;
        } else {
            gbs_pair_reply(&pair, http > 0, http, reply, now_ms());
            if (persist() && gbs_pair_runtime_allowed(&pair)) {
                gbs_config.pairing_id = pair.saved.pairing_id;
                atomic_store(&ready, true);
                atomic_store(&busy, false);
                atomic_fetch_add(&generation, 1);
            }
        }
        cJSON_Delete(reply);
    }
    xSemaphoreGive(mutex);
}

bool gbs_pair_client_json(char *out, size_t size)
{
    if (!mutex || xSemaphoreTake(mutex, pdMS_TO_TICKS(10)) != pdTRUE) return false;
    int64_t remaining = pair.due_ms - now_ms();
    bool show_code = pair.phase == GBS_PAIR_ACCEPTING && pair.saved.has_code;
    cJSON *j = cJSON_CreateObject();
    if (j) {
        cJSON_AddStringToObject(j, "phase", gbs_pair_phase_name(pair.phase));
        cJSON_AddStringToObject(j, "issue", pair.issue ? pair.issue : "");
        cJSON_AddStringToObject(j, "host", gbs_config.grinder_host);
        cJSON_AddNumberToObject(j, "waitMs", remaining > 0 ? remaining : 0);
        cJSON_AddBoolToObject(j, "enabled", hub_features_grinder_enabled());
        cJSON_AddBoolToObject(j, "paired", gbs_pair_runtime_allowed(&pair));
        if (show_code) {
            cJSON_AddNumberToObject(j, "applicationId", pair.saved.application_id);
            cJSON_AddNumberToObject(j, "pairingCode", pair.saved.pairing_code);
        }
        if (pair.saved.pairing_id) cJSON_AddNumberToObject(j, "pairingId", pair.saved.pairing_id);
    }
    bool ok = j && cJSON_PrintPreallocated(j, out, (int)size, false);
    cJSON_Delete(j);
    xSemaphoreGive(mutex);
    return ok;
}
