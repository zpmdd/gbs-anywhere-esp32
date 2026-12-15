#include "gbs_smart_steam.h"
#include "hub_cloud.h"
#include "hub_command_coordinator.h"
#include "hub_grinder.h"
#include "hub_brew_timer.h"
#include "hub_wifi.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static SemaphoreHandle_t mutex;
static gbs_steam_policy_t policy;
static gbs_steam_schedule_t schedule;
static hub_machine_selection_identity_t binding;
typedef struct {
    uint32_t version;
    char serial[HUB_CONFIG_MAX_MACHINE_SERIAL_LEN + 1];
    gbs_steam_record_t record;
    gbs_steam_schedule_t schedule;
    uint8_t enabled, deferred;
} steam_state_t;
static steam_state_t saved;
static bool deferred;
static int64_t deferred_offline_ms;
static bool storage_ok, pending;
static char request_id[HUB_COMMAND_REQUEST_ID_CAPACITY];
static int64_t submitted_ms;
static int64_t next_cloud_refresh_ms;
static int64_t observation_not_before_ms;
static atomic_bool enabled, manual_requested, allowed_cloud;
static atomic_uint allowed_window;
static atomic_llong allowed_until;
static atomic_llong allowed_start_unix, allowed_end_unix;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static bool cloud_observation_fresh(const hub_cloud_snapshot_status_t *s, int64_t now)
{
    return s->has_cached_snapshot && s->steam_enabled_known && s->boiler_observed_ms > 0
        && now >= s->boiler_observed_ms && now - s->boiler_observed_ms < 90000;
}

static esp_err_t write_state(const steam_state_t *next)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("gbs_steam", NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(nvs, "state_v2", next, sizeof(*next));
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    return err;
}

static bool save_record(void)
{
    steam_state_t next = {.version=2, .record=policy.record, .schedule=schedule,
        .enabled=atomic_load(&enabled), .deferred=deferred};
    snprintf(next.serial, sizeof(next.serial), "%s", binding.serial_number);
    if (write_state(&next) != ESP_OK) return false;
    saved = next;
    return true;
}

esp_err_t gbs_smart_steam_init(void)
{
    memset(&policy, 0, sizeof(policy)); memset(&binding, 0, sizeof(binding)); memset(&saved, 0, sizeof(saved));
    pending = false;
    submitted_ms = 0;
    next_cloud_refresh_ms = 0;
    observation_not_before_ms = 0;
    atomic_store(&allowed_cloud, false);
    atomic_store(&allowed_window, 0); atomic_store(&manual_requested, false);
    schedule = gbs_steam_default_schedule();
    mutex = xSemaphoreCreateMutex();
    if (!mutex) return ESP_ERR_NO_MEM;
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("gbs_steam", NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    size_t size = sizeof(saved);
    err = nvs_get_blob(nvs, "state_v2", &saved, &size);
    storage_ok = true;
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        // Migrate the previously separate settings and journal without changing their behavior.
        struct { uint32_t version; char serial[HUB_CONFIG_MAX_MACHINE_SERIAL_LEN+1]; gbs_steam_record_t record; } legacy = {0};
        saved.version = 2; saved.schedule = schedule;
        err = nvs_get_u8(nvs, "enabled", &saved.enabled);
        if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) storage_ok = false;
        size = sizeof(saved.schedule);
        err = nvs_get_blob(nvs, "schedule", &saved.schedule, &size);
        if (err != ESP_ERR_NVS_NOT_FOUND && (err != ESP_OK || size != sizeof(saved.schedule))) storage_ok = false;
        size = sizeof(legacy);
        err = nvs_get_blob(nvs, "record", &legacy, &size);
        if (err == ESP_OK && size == sizeof(legacy) && legacy.version == 1) {
            memcpy(saved.serial, legacy.serial, sizeof(saved.serial)); saved.record = legacy.record;
        } else if (err != ESP_ERR_NVS_NOT_FOUND) storage_ok = false;
    } else if (err != ESP_OK || size != sizeof(saved) || saved.version != 2) storage_ok = false;
    if (saved.enabled > 1 || saved.deferred > 1 || !gbs_steam_schedule_valid(&saved.schedule)
        || !memchr(saved.serial, 0, sizeof(saved.serial))
        || (saved.record.window && (saved.record.outcome < GBS_STEAM_READY || saved.record.outcome > GBS_STEAM_UNKNOWN))) storage_ok = false;
    nvs_close(nvs);
    if (storage_ok) schedule = saved.schedule;
    deferred = storage_ok && saved.deferred;
    deferred_offline_ms = 0;
    atomic_store(&enabled, storage_ok && saved.enabled == 1);
    policy.status.enabled = atomic_load(&enabled);
    return storage_ok ? ESP_OK : ESP_ERR_INVALID_STATE;
}

esp_err_t gbs_smart_steam_enable(bool value)
{
    if (!mutex || xSemaphoreTake(mutex, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_INVALID_STATE;
    steam_state_t next = saved;
    next.enabled = value;
    esp_err_t err = storage_ok ? write_state(&next) : ESP_ERR_INVALID_STATE;
    if (err == ESP_OK) {
        saved = next;
        atomic_store(&enabled, value);
        policy.status.enabled = value;
        if (!value) atomic_store(&allowed_window, 0);
    }
    xSemaphoreGive(mutex);
    return err;
}

esp_err_t gbs_smart_steam_configure(bool value, const gbs_steam_schedule_t *next)
{
    if (!gbs_steam_schedule_valid(next)) return ESP_ERR_INVALID_ARG;
    if (!mutex || xSemaphoreTake(mutex, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_INVALID_STATE;
    if (pending) { xSemaphoreGive(mutex); return ESP_ERR_INVALID_STATE; }
    atomic_store(&allowed_window, 0);
    steam_state_t candidate = {.version=2, .schedule=*next, .enabled=value, .deferred=1};
    hub_machine_selection_identity_t selected = {0};
    (void)hub_config_get_machine_selection_identity(&selected);
    snprintf(candidate.serial, sizeof(candidate.serial), "%s", selected.serial_number);
    // One NVS blob: an interrupted edit cannot combine old enablement with new rules.
    esp_err_t err = write_state(&candidate);
    if (err == ESP_OK) {
        saved = candidate; schedule = *next; binding = selected;
        deferred = true; deferred_offline_ms = 0;
        policy.record = (gbs_steam_record_t){0};
        policy.session = true; policy.session_window = 0;
        policy.status.phase = value ? GBS_STEAM_WAIT_MACHINE : GBS_STEAM_DISABLED;
        policy.status.enabled = value;
        atomic_store(&enabled, value);
        storage_ok = true;
    } else { storage_ok = false; policy.status.phase = GBS_STEAM_STORAGE; }
    xSemaphoreGive(mutex);
    return err;
}

void gbs_smart_steam_manual_override(void) { atomic_store(&manual_requested, true); }

bool gbs_smart_steam_write_allowed(void)
{
    uint32_t window = atomic_load(&allowed_window);
    if (atomic_load(&allowed_cloud)) {
        hub_cloud_snapshot_status_t cloud = {0};
        hub_cloud_get_snapshot_status(&cloud);
        if (!cloud_observation_fresh(&cloud, now_ms()) || !cloud.is_connected
            || !cloud.machine_powered_on || cloud.machine_brewing) return false;
    }
    return window && atomic_load(&enabled) && !atomic_load(&manual_requested)
        && now_ms() < atomic_load(&allowed_until)
        && !strcmp(hub_cloud_time_status(), "synchronized")
        && time(NULL) >= atomic_load(&allowed_start_unix) && time(NULL) < atomic_load(&allowed_end_unix)
        && !hub_grinder_busy() && !hub_brew_timer_is_brewing();
}

void gbs_smart_steam_resume(int64_t standby_since_ms)
{
    const int64_t resumed_ms = now_ms();
    if (!mutex || resumed_ms - standby_since_ms < GBS_STEAM_SESSION_GAP_MS) return;
    xSemaphoreTake(mutex, portMAX_DELAY);
    // Grinder standby pauses machine observations. Start a new session with post-wake data.
    policy.session = false;
    policy.offline_since = 0;
    deferred_offline_ms = 0;
    observation_not_before_ms = resumed_ms;
    next_cloud_refresh_ms = 0;
    atomic_store(&allowed_window, 0);
    xSemaphoreGive(mutex);
}

void gbs_smart_steam_tick(const gbs_ui_machine_t *m)
{
    if (!mutex || xSemaphoreTake(mutex, pdMS_TO_TICKS(10)) != pdTRUE) return;
    hub_machine_selection_identity_t selected = {0};
    if (hub_config_get_machine_selection_identity(&selected) != ESP_OK) {
        policy.status.phase = GBS_STEAM_WAIT_MACHINE;
        xSemaphoreGive(mutex); return;
    }
    if (binding.generation != selected.generation || strcmp(binding.serial_number, selected.serial_number)) {
        atomic_store(&allowed_window, 0);
        binding = selected;
        policy = (gbs_steam_policy_t){0};
        if (saved.version == 2 && !strcmp(saved.serial, binding.serial_number)) policy.record = saved.record;
        pending = false;
        submitted_ms = 0;
        next_cloud_refresh_ms = 0;
    }
    policy.status.enabled = atomic_load(&enabled);
    int64_t now = now_ms();
    bool clock_ready = !strcmp(hub_cloud_time_status(), "synchronized");
    bool fresh_ble = m->available && m->steam_enabled_known && m->ble.valid && m->ble.connected
        && m->ble.cached_fresh && m->ble.source_observed_ms > 0
        && m->ble.source_observed_ms >= observation_not_before_ms
        && now >= m->ble.source_observed_ms && now - m->ble.source_observed_ms < 15000;
    hub_cloud_snapshot_status_t cloud = {0};
    hub_cloud_get_snapshot_status(&cloud);
    bool use_cloud = !fresh_ble;
    bool fresh_cloud = cloud_observation_fresh(&cloud, now)
        && cloud.boiler_observed_ms >= observation_not_before_ms;
    bool fresh = fresh_ble || fresh_cloud;
    bool online = use_cloud ? cloud.is_connected && cloud.machine_powered_on : m->machine_mode == 1;
    bool steam_enabled = use_cloud ? cloud.steam_enabled : m->steam_enabled;
    int64_t observed_ms = use_cloud ? cloud.boiler_observed_ms : m->ble.source_observed_ms;
    if (deferred && policy.status.enabled) {
        atomic_store(&allowed_window, 0);
        // A rule edit waits for an observed minute powered off, including across Hub reboot.
        if (fresh && (use_cloud ? !cloud.machine_powered_on : m->machine_mode == 0) && hub_wifi_station_has_ip()) {
            if (!deferred_offline_ms) deferred_offline_ms = now;
            else if (now - deferred_offline_ms >= 60000 && storage_ok) {
                deferred = false; policy.session = false;
                storage_ok = save_record();
                if (!storage_ok) deferred = true;
            }
        } else deferred_offline_ms = 0;
        if (deferred) {
            policy.status.phase = storage_ok ? GBS_STEAM_WAIT_MACHINE : GBS_STEAM_STORAGE;
            xSemaphoreGive(mutex); return;
        }
    }
    if (policy.status.enabled && storage_ok && clock_ready && gbs_steam_schedule_window(time(NULL), &schedule)
        && use_cloud && hub_wifi_station_has_ip() && now >= next_cloud_refresh_ms
        && !hub_cloud_refresh_pending() && !hub_command_idle_background_deferred()
        && !hub_grinder_busy() && !hub_brew_timer_is_brewing()) {
        // Reuse the keeper's TLS path; never read Cloud on the display/data task.
        (void)hub_cloud_request_refresh();
        next_cloud_refresh_ms = now + (pending ? 5000 : 30000);
    }
    gbs_steam_record_t before = policy.record;
    if (clock_ready && atomic_load(&manual_requested)) {
        policy.record = (gbs_steam_record_t){gbs_steam_schedule_window(time(NULL), &schedule), GBS_STEAM_MANUAL};
        policy.status.phase = GBS_STEAM_MANUAL;
        atomic_store(&allowed_window, 0);
        // Persist before clearing the cancellation observed by the command worker.
        storage_ok = save_record();
        if (storage_ok) atomic_store(&manual_requested, false);
    }
    if (pending) {
        hub_control_result_t result = {0};
        esp_err_t error = ESP_FAIL;
        hub_command_lookup_status_t status = hub_command_lookup(request_id, &error, &result);
        bool terminal = status == HUB_COMMAND_LOOKUP_COMPLETE;
        bool confirmed = terminal && error == ESP_OK && result.ok && fresh && online
            && observed_ms > submitted_ms && steam_enabled == policy.status.target;
        int timeout_ms = atomic_load(&allowed_cloud) ? 60000 : 30000;
        if (confirmed || (terminal && !result.ok) || now - submitted_ms >= timeout_ms) {
            pending = false;
            atomic_store(&allowed_window, 0);
            if (policy.record.outcome != GBS_STEAM_MANUAL) {
                policy.record.outcome = confirmed ? GBS_STEAM_READY : terminal && !result.upstream_attempts
                    ? GBS_STEAM_FAILED : GBS_STEAM_UNKNOWN;
            }
            policy.status.phase = (gbs_steam_phase_t)policy.record.outcome;
        }
    } else if (storage_ok) {
        gbs_steam_input_t input = {.now_ms = now, .unix_seconds = time(NULL), .clock_ready = clock_ready,
            .network_ready = hub_wifi_station_has_ip(),
            .fresh = fresh && (!submitted_ms || observed_ms > submitted_ms), .online = online,
            .idle = !hub_command_idle_background_deferred() && !hub_grinder_busy() && !hub_brew_timer_is_brewing()
                && !(use_cloud && cloud.machine_brewing), .steam_enabled = steam_enabled, .schedule = &schedule};
        bool apply = gbs_steam_policy_step(&policy, &input);
        if (apply) {
            // An interrupted/unknown write consumes this window; never replay it after sleep.
            policy.record = (gbs_steam_record_t){policy.session_window, GBS_STEAM_UNKNOWN};
            storage_ok = save_record();
            if (storage_ok) {
                hub_command_request_t command = {.kind = HUB_COMMAND_STEAM_ENABLED,
                    .automatic_steam = true, .client_surface = HUB_API_V2_SURFACE_DIAGNOSTIC};
                snprintf(command.expected_serial_number, sizeof(command.expected_serial_number), "%s", binding.serial_number);
                command.value.enabled.enabled = policy.status.target;
                atomic_store(&allowed_cloud, use_cloud);
                atomic_store(&allowed_until, observed_ms + (use_cloud ? 90000 : 15000));
                const gbs_steam_window_t *w = &schedule.windows[policy.session_window % 3 - 1];
                int64_t midnight = (int64_t)(policy.session_window / 3) * 86400 - schedule.utc_offset_minutes * 60;
                atomic_store(&allowed_start_unix, midnight + w->start_minute * 60);
                atomic_store(&allowed_end_unix, midnight + w->end_minute * 60);
                atomic_store(&allowed_window, policy.session_window);
                submitted_ms = now;
                next_cloud_refresh_ms = now + 5000;
                // Submission does not execute a machine write on this polling task.
                hub_command_submission_t submission;
                hub_command_submit_status_t status = hub_command_submit(&command, NULL, NULL, &submission);
                pending = status == HUB_COMMAND_ACCEPTED;
                if (pending) snprintf(request_id, sizeof(request_id), "%s", submission.result.request_id);
                else {
                    atomic_store(&allowed_window, 0);
                    policy.record.outcome = policy.status.phase = GBS_STEAM_FAILED;
                }
            }
        }
    }
    if (storage_ok && (before.window != policy.record.window || before.outcome != policy.record.outcome))
        storage_ok = save_record();
    if (!storage_ok) { policy.status.phase = GBS_STEAM_STORAGE; atomic_store(&allowed_window, 0); }
    xSemaphoreGive(mutex);
}

gbs_steam_status_t gbs_smart_steam_status(void)
{
    gbs_steam_status_t status = {0};
    if (mutex && xSemaphoreTake(mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
        status = policy.status;
        status.schedule = schedule;
        xSemaphoreGive(mutex);
    }
    return status;
}

bool gbs_smart_steam_json(char *buffer, size_t size)
{
    const char *names[] = {"disabled", "clock_waiting", "machine_waiting", "manual_hours", "idle_waiting",
        "applying", "confirmed", "manual_override", "failed", "unknown", "storage_failed"};
    gbs_steam_status_t status = gbs_smart_steam_status();
    const gbs_steam_schedule_t *s = &status.schedule;
    int offset = s->utc_offset_minutes, absolute = offset < 0 ? -offset : offset;
    int length = snprintf(buffer, size, "{\"enabled\":%s,\"timezone\":\"UTC%c%02d:%02d\","
        "\"utcOffsetMinutes\":%d,\"windows\":[{\"enabled\":%s,\"startMinute\":%u,\"endMinute\":%u,\"targetEnabled\":%s},"
        "{\"enabled\":%s,\"startMinute\":%u,\"endMinute\":%u,\"targetEnabled\":%s}],"
        "\"phase\":\"%s\",\"targetEnabled\":%s,\"ruleChangesApply\":\"next_machine_session\"}",
        status.enabled ? "true" : "false", offset < 0 ? '-' : '+', absolute / 60, absolute % 60, offset,
        s->windows[0].enabled ? "true" : "false", s->windows[0].start_minute, s->windows[0].end_minute,
        s->windows[0].target ? "true" : "false", s->windows[1].enabled ? "true" : "false",
        s->windows[1].start_minute, s->windows[1].end_minute, s->windows[1].target ? "true" : "false",
        names[status.phase], status.target ? "true" : "false");
    return length >= 0 && (size_t)length < size;
}
