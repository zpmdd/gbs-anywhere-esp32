#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "cJSON.h"

esp_err_t gbs_pair_client_init(bool configured);
void gbs_pair_client_tick(void);
bool gbs_pair_client_ready(void);
bool gbs_pair_client_busy(void);
uint32_t gbs_pair_client_generation(void);
void gbs_pair_client_refused(void);
esp_err_t gbs_pair_client_setup(const char *host);
esp_err_t gbs_pair_client_action(const cJSON *request);
bool gbs_pair_client_json(char *buffer, size_t size);
