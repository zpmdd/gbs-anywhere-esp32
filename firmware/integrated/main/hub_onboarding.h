#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "cJSON.h"

esp_err_t hub_onboarding_start(void);
void hub_onboarding_tick(void);
void hub_onboarding_open(void);
bool hub_onboarding_active(void);
esp_err_t hub_onboarding_steam_apply(const cJSON *request);
