#include "hub_onboarding.h"
#include "hub_config.h"
#include "hub_features.h"
#include "hub_cloud.h"
#include "hub_wifi.h"
#include "hub_grinder.h"
#include "hub_command_coordinator.h"
#include "hub_version.h"
#ifndef HUB_TOUCHSCREEN
#include "driver/gpio.h"
#endif
#include "gbs_smart_steam.h"
#ifdef HUB_AMOLED_216
#include "gbs_board_amoled216.h"
#endif
#include "pairing_client.h"
#include "network.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static atomic_uint window_until_ms;
static bool restart_requested;
static char *line;
static size_t used;
static bool overflow;

void hub_onboarding_open(void) { atomic_store(&window_until_ms, (uint32_t)(esp_timer_get_time() / 1000) + 600000); }
bool hub_onboarding_active(void)
{
    uint32_t deadline = atomic_load(&window_until_ms);
    return deadline && (int32_t)(deadline - (uint32_t)(esp_timer_get_time() / 1000)) > 0;
}

static const char *string(const cJSON *j, const char *name)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, name);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

esp_err_t hub_onboarding_steam_apply(const cJSON *j)
{
#ifndef HUB_GRINDER
    (void)j; return ESP_ERR_NOT_SUPPORTED;
#else
    const cJSON *enabled = cJSON_GetObjectItemCaseSensitive(j, "enabled");
    const cJSON *windows = cJSON_GetObjectItemCaseSensitive(j, "windows");
    const cJSON *offset = cJSON_GetObjectItemCaseSensitive(j, "utcOffsetMinutes");
    if (!cJSON_IsBool(enabled)) return ESP_ERR_INVALID_ARG;
    if (!windows && !offset) return gbs_smart_steam_enable(cJSON_IsTrue(enabled));
    if (!cJSON_IsNumber(offset) || offset->valuedouble < -720 || offset->valuedouble > 840 ||
        offset->valuedouble != offset->valueint || !cJSON_IsArray(windows) || cJSON_GetArraySize(windows) != 2)
        return ESP_ERR_INVALID_ARG;
    gbs_steam_schedule_t schedule = {.version = 1, .utc_offset_minutes = offset->valueint};
    for (unsigned i = 0; i < 2; ++i) {
        const cJSON *w = cJSON_GetArrayItem(windows, i);
        const cJSON *on = cJSON_GetObjectItemCaseSensitive(w, "enabled"), *target = cJSON_GetObjectItemCaseSensitive(w, "targetEnabled");
        const cJSON *start = cJSON_GetObjectItemCaseSensitive(w, "startMinute"), *end = cJSON_GetObjectItemCaseSensitive(w, "endMinute");
        if (!cJSON_IsBool(on) || !cJSON_IsBool(target) || !cJSON_IsNumber(start) || !cJSON_IsNumber(end) ||
            start->valuedouble < 0 || start->valuedouble >= 1440 || end->valuedouble <= 0 || end->valuedouble > 1440 ||
            start->valuedouble != start->valueint || end->valuedouble != end->valueint) return ESP_ERR_INVALID_ARG;
        schedule.windows[i] = (gbs_steam_window_t){cJSON_IsTrue(on), cJSON_IsTrue(target), start->valueint, end->valueint};
    }
    return gbs_smart_steam_configure(cJSON_IsTrue(enabled), &schedule);
#endif
}

static esp_err_t save_features(const cJSON *j)
{
    const cJSON *scale = cJSON_GetObjectItemCaseSensitive(j, "hasScale"), *grinder = cJSON_GetObjectItemCaseSensitive(j, "grinderEnabled");
    const char *mode = string(j, "feedbackMode");
    if (!cJSON_IsBool(scale) || !cJSON_IsBool(grinder) || !mode) return ESP_ERR_INVALID_ARG;
    hub_features_t f = {.version = 1, .has_scale = cJSON_IsTrue(scale), .grinder_enabled = cJSON_IsTrue(grinder),
        .feedback_mode = !strcmp(mode, "off") ? HUB_FEEDBACK_OFF : !strcmp(mode, "time") ? HUB_FEEDBACK_TIME :
            !strcmp(mode, "measured") ? HUB_FEEDBACK_MEASURED : 255};
    if (!hub_features_valid(&f)) return ESP_ERR_INVALID_ARG;
    if (!hub_grinder_begin_maintenance()) return ESP_ERR_INVALID_STATE;
    if (!hub_command_begin_sleep()) { hub_grinder_end_maintenance(); return ESP_ERR_INVALID_STATE; }
    esp_err_t err = hub_features_save(&f);
    hub_command_end_sleep(); hub_grinder_end_maintenance();
    return err;
}

static void add_json(cJSON *out, const char *key, const char *json)
{
    cJSON *value = cJSON_Parse(json);
    if (value) cJSON_AddItemToObject(out, key, value);
}

static cJSON *status(void)
{
    cJSON *out = cJSON_CreateObject();
    if (!out) return NULL;
    cJSON_AddStringToObject(out, "board", LAMABUDDY_DEVICE_MODEL);
    cJSON_AddStringToObject(out, "build", esp_app_get_description()->version);
    char digest[65];
    for(unsigned i=0;i<32;++i) snprintf(digest+i*2,3,"%02x",esp_app_get_description()->app_elf_sha256[i]);
    cJSON_AddStringToObject(out,"elfSha256",digest);
    cJSON_AddBoolToObject(out, "setupOpen", hub_onboarding_active());
    cJSON_AddBoolToObject(out, "wifiSaved", hub_config_has_wifi_credentials());
    cJSON_AddBoolToObject(out, "wifiConnected", hub_wifi_station_has_ip());
    cJSON_AddBoolToObject(out, "accountSaved", hub_config_has_cloud_credentials());
    if (!hub_onboarding_active()) return out;
#ifdef HUB_AMOLED_216
    cJSON_AddNumberToObject(out, "soundVolumePercent", gbs_board_amoled216_audio_diagnostics().volume_percent);
#endif
    cJSON_AddStringToObject(out, "ip", hub_wifi_ip_address());
    cJSON_AddStringToObject(out, "cloudReadiness", hub_cloud_command_readiness());
    cJSON_AddStringToObject(out, "clock", hub_cloud_time_status());
    cJSON_AddBoolToObject(out, "policyRequired", hub_cloud_policy_acceptance_required());
    cJSON_AddBoolToObject(out, "appCheck", hub_cloud_app_check_suggested());
    hub_machine_selection_t selected = {0};
    if (hub_config_get_machine_selection(&selected) == ESP_OK) {
        cJSON_AddStringToObject(out, "machineSerial", selected.serial_number);
        cJSON_AddStringToObject(out, "machineName", selected.machine_name);
    }
    char buffer[1024];
    if (hub_features_json(buffer, sizeof(buffer))) add_json(out, "features", buffer);
    if (gbs_pair_client_json(buffer, sizeof(buffer))) add_json(out, "pairing", buffer);
#ifdef HUB_GRINDER
    if (gbs_smart_steam_json(buffer, sizeof(buffer))) add_json(out, "steam", buffer);
#endif
    nvs_handle_t nvs;
    if (nvs_open("gbs_cfg", NVS_READONLY, &nvs) == ESP_OK) {
        size_t length = 0; uint8_t follow = 0;
        cJSON_AddBoolToObject(out, "ownerPasswordSaved", nvs_get_str(nvs, "owner_pass", NULL, &length) == ESP_OK && length > 1);
        nvs_get_u8(nvs, "recipe_follow", &follow); cJSON_AddBoolToObject(out, "recipeFollow", follow == 1);
        nvs_close(nvs);
    }
    return out;
}

static esp_err_t finish(const cJSON *j)
{
    const cJSON *active = cJSON_GetObjectItemCaseSensitive(j, "active");
    if (!cJSON_IsBool(active) || !hub_wifi_station_has_ip() || !hub_config_has_cloud_credentials() || !hub_config_has_machine_selection())
        return ESP_ERR_INVALID_STATE;
    if (hub_features_grinder_enabled() && !gbs_pair_client_ready()) return ESP_ERR_INVALID_STATE;
    if (!hub_grinder_set_active(cJSON_IsTrue(active))) return ESP_ERR_INVALID_STATE;
    nvs_handle_t nvs; esp_err_t err = nvs_open("lamabuddy", NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_set_u8(nvs, "setup_done", 1);
        if (err == ESP_OK) err = nvs_commit(nvs);
        nvs_close(nvs);
    }
    return err;
}

#ifndef HUB_TOUCHSCREEN
// GPIO0 is the BOOT key on the supported native USB headless profile.
// An explicit request and local physical presence are both required.
static esp_err_t open_with_boot(void)
{
    if (gpio_get_level(GPIO_NUM_0) != 0) return ESP_ERR_NOT_ALLOWED;
    hub_onboarding_open();
    return ESP_OK;
}
#endif

static esp_err_t dispatch(const char *cmd, const cJSON *j, cJSON **out)
{
    if (!strcmp(cmd, "status")) { *out = status(); return *out ? ESP_OK : ESP_ERR_NO_MEM; }
#ifndef HUB_TOUCHSCREEN
    if (!strcmp(cmd, "open_with_boot")) return open_with_boot();
#endif
    if (!hub_onboarding_active()) return ESP_ERR_NOT_ALLOWED;
    if (!strcmp(cmd, "wifi")) {
        const char *ssid = string(j, "ssid"), *pass = string(j, "password");
        if (!ssid || !ssid[0] || strlen(ssid) > 32 || !pass || strlen(pass) < 8 || strlen(pass) > 63) return ESP_ERR_INVALID_ARG;
        esp_err_t err = hub_config_save_wifi_credentials(ssid, pass);
        if (err == ESP_OK) restart_requested = true;
        return err;
    }
    if (!strcmp(cmd, "account")) return hub_cloud_setup_account(string(j, "username"), string(j, "password"), string(j, "installation"));
    if (!strcmp(cmd, "machines")) return hub_cloud_setup_machines(NULL, out);
    if (!strcmp(cmd, "machine")) {
        const char *serial = string(j, "serial");
        if (!serial || !serial[0] || strlen(serial) > HUB_CONFIG_MAX_MACHINE_SERIAL_LEN || hub_grinder_busy()) return ESP_ERR_INVALID_ARG;
        return hub_cloud_setup_machines(serial, out);
    }
    if (!strcmp(cmd, "refresh")) return hub_cloud_request_refresh();
    if (!strcmp(cmd, "features")) return save_features(j);
    if (!strcmp(cmd, "steam")) return hub_onboarding_steam_apply(j);
    if (!strcmp(cmd, "grinder")) return gbs_pair_client_setup(string(j, "host"));
    if (!strcmp(cmd, "pair")) return gbs_pair_client_action(j);
    if (!strcmp(cmd, "owner")) {
        const cJSON *follow = cJSON_GetObjectItemCaseSensitive(j, "follow");
        const char *password = string(j, "password");
        if (!cJSON_IsBool(follow) || (cJSON_IsTrue(follow) && !hub_features_scale_enabled())) return ESP_ERR_INVALID_ARG;
        return hub_grinder_configure_recipe(cJSON_IsTrue(follow), password && password[0] ? password : NULL) ? ESP_OK : ESP_ERR_INVALID_STATE;
    }
    if (!strcmp(cmd, "logs")) {
        if (!hub_grinder_begin_maintenance()) return ESP_ERR_INVALID_STATE;
        gbs_recipe_match_t match; unsigned bytes, elapsed;
        esp_err_t err = gbs_grinder_recipe(NULL, &match, &bytes, &elapsed);
        hub_grinder_end_maintenance();
        if (err == ESP_OK) { *out = cJSON_CreateObject(); cJSON_AddNumberToObject(*out, "downloadedBytes", bytes); }
        return err;
    }
    if (!strcmp(cmd, "finish")) return finish(j);
    if (!strcmp(cmd, "reset") && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "confirm"))) {
        if (!hub_grinder_begin_maintenance()) return ESP_ERR_INVALID_STATE;
        if (!hub_command_begin_sleep()) { hub_grinder_end_maintenance(); return ESP_ERR_INVALID_STATE; }
        esp_err_t err = hub_config_factory_reset();
        hub_command_end_sleep();
        if (err == ESP_OK) restart_requested = true;
        else hub_grinder_end_maintenance();
        return err;
    }
    return ESP_ERR_INVALID_ARG;
}

static cJSON *parse_request(const char *line, bool overflow)
{
    if (overflow || strncmp(line, "@GBS ", 5) || strstr(line, "\\u0000")) return NULL;
    cJSON *j = cJSON_ParseWithOpts(line + 5, NULL, true);
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (!cJSON_IsObject(j) || !cJSON_IsNumber(id) || id->valuedouble < 1 || id->valuedouble > UINT32_MAX ||
        floor(id->valuedouble) != id->valuedouble || !string(j, "cmd")) { cJSON_Delete(j); return NULL; }
    return j;
}

void hub_onboarding_tick(void)
{
    if (!line) return;
    for (unsigned count = 0; count < 512; ++count) {
        int ch = getchar();
        if (ch == EOF) { clearerr(stdin); return; }
        if (ch == '\r') continue;
        if (ch != '\n') {
            if (used < 4095 && ch) line[used++] = (char)ch; else overflow = true;
            continue;
        }
        line[used] = 0;
        cJSON *j = parse_request(line, overflow);
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(j, "id");
        const char *cmd = string(j, "cmd");
        if (j) {
            cJSON *out = NULL, *reply = cJSON_CreateObject();
            esp_err_t err = reply ? dispatch(cmd, j, &out) : ESP_ERR_NO_MEM;
            // Successful interactive steps renew the window; background status reads never do.
            if (err == ESP_OK && strcmp(cmd, "status") && strcmp(cmd, "finish") && strcmp(cmd, "reset"))
                hub_onboarding_open();
            if (reply) {
                cJSON_AddNumberToObject(reply, "id", id->valuedouble); cJSON_AddBoolToObject(reply, "ok", err == ESP_OK);
                cJSON_AddStringToObject(reply, "error", err == ESP_OK ? "" : esp_err_to_name(err));
                cJSON_AddBoolToObject(reply, "restart", restart_requested);
                if (out) { cJSON_AddItemToObject(reply, "data", out); out = NULL; }
                char *encoded = cJSON_PrintUnformatted(reply);
                if (encoded) { printf("\n@GBS %s\n", encoded); fflush(stdout); cJSON_free(encoded); }
            }
            cJSON_Delete(out); cJSON_Delete(reply);
        }
        cJSON_Delete(j); memset(line, 0, 4096); used = 0; overflow = false;
        if (restart_requested) { vTaskDelay(pdMS_TO_TICKS(500)); esp_restart(); }
        return;
    }
}

esp_err_t hub_onboarding_start(void)
{
    nvs_handle_t nvs; uint8_t done = hub_config_has_cloud_credentials();
    esp_err_t err = nvs_open("lamabuddy", NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    err = nvs_get_u8(nvs, "setup_done", &done);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = nvs_set_u8(nvs, "setup_done", done);
        if (err == ESP_OK) err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    if (err != ESP_OK) return err;
#ifndef HUB_TOUCHSCREEN
    const gpio_config_t key = {
        .pin_bit_mask = 1ULL << GPIO_NUM_0, .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE, .intr_type = GPIO_INTR_DISABLE,
    };
    err = gpio_config(&key);
    if (err != ESP_OK) return err;
#endif
    if (!done) hub_onboarding_open();
    // Reuse the idle grinder owner and its internal stack; never reserve a second TLS task.
    line = calloc(1, 4096);
    return line ? ESP_OK : ESP_ERR_NO_MEM;
}
