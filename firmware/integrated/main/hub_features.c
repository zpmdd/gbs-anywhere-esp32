#include "hub_features.h"
#include "hub_config.h"
#include "nvs.h"
#include <stdatomic.h>
#include <stdio.h>

static atomic_uint flags;

bool hub_features_valid(const hub_features_t *f)
{
    return f && f->version == 1 && f->has_scale <= 1 && f->grinder_enabled <= 1 &&
        f->feedback_mode <= HUB_FEEDBACK_MEASURED &&
        (f->has_scale || f->feedback_mode != HUB_FEEDBACK_MEASURED);
}

static void apply(const hub_features_t *f)
{
    atomic_store(&flags, f->has_scale | (f->grinder_enabled << 1) | (f->feedback_mode << 2));
}

esp_err_t hub_features_init(void)
{
    atomic_store(&flags, 0);
    // Existing installations keep the S31 workflow; new devices start with optional work off.
    bool legacy = hub_config_has_cloud_credentials();
    hub_features_t f = {.version = 1, .has_scale = legacy, .grinder_enabled = legacy,
        .feedback_mode = legacy ? HUB_FEEDBACK_MEASURED : HUB_FEEDBACK_OFF};
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("lamabuddy", NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    size_t length = sizeof(f);
    err = nvs_get_blob(nvs, "features_v1", &f, &length);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = nvs_set_blob(nvs, "features_v1", &f, sizeof(f));
        if (err == ESP_OK) err = nvs_commit(nvs);
    } else if (err == ESP_OK && (length != sizeof(f) || !hub_features_valid(&f))) err = ESP_ERR_INVALID_STATE;
    nvs_close(nvs);
    if (err == ESP_OK) apply(&f);
    return err;
}

hub_features_t hub_features_get(void)
{
    unsigned bits = atomic_load(&flags);
    return (hub_features_t){.version = 1, .has_scale = bits & 1, .grinder_enabled = (bits >> 1) & 1,
        .feedback_mode = (bits >> 2) & 3};
}

esp_err_t hub_features_save(const hub_features_t *f)
{
    if (!hub_features_valid(f)) return ESP_ERR_INVALID_ARG;
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("lamabuddy", NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(nvs, "features_v1", f, sizeof(*f));
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    if (err == ESP_OK) apply(f);
    else atomic_store(&flags, 0);
    return err;
}

bool hub_features_scale_enabled(void) { return atomic_load(&flags) & 1; }
bool hub_features_grinder_enabled(void) { return atomic_load(&flags) & 2; }
hub_feedback_mode_t hub_features_feedback_mode(void) { return (hub_feedback_mode_t)((atomic_load(&flags) >> 2) & 3); }

bool hub_features_json(char *out, size_t size)
{
    static const char *modes[] = {"off", "time", "measured"};
    hub_features_t f = hub_features_get();
    int n = snprintf(out, size, "{\"hasScale\":%s,\"grinderEnabled\":%s,\"feedbackMode\":\"%s\"}",
        f.has_scale ? "true" : "false", f.grinder_enabled ? "true" : "false", modes[f.feedback_mode]);
    return n >= 0 && (size_t)n < size;
}
