#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

typedef enum { HUB_FEEDBACK_OFF, HUB_FEEDBACK_TIME, HUB_FEEDBACK_MEASURED } hub_feedback_mode_t;
typedef struct {
    uint32_t version;
    uint8_t has_scale, grinder_enabled, feedback_mode;
} hub_features_t;

esp_err_t hub_features_init(void);
hub_features_t hub_features_get(void);
bool hub_features_valid(const hub_features_t *features);
esp_err_t hub_features_save(const hub_features_t *features);
bool hub_features_scale_enabled(void);
bool hub_features_grinder_enabled(void);
hub_feedback_mode_t hub_features_feedback_mode(void);
bool hub_features_json(char *buffer, size_t size);
