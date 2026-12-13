#pragma once
#include <stddef.h>
typedef int nvs_handle_t;
#define ESP_ERR_NVS_NOT_FOUND 0x1102
int64_t esp_timer_get_time(void);
bool hub_command_idle_background_deferred(void);
#ifdef HUB_MOSAICO
#ifndef ESP_ERR_NOT_FINISHED
#define ESP_ERR_NOT_FINISHED 0x10c
#endif
bool hub_wifi_station_has_ip(void);
bool hub_wifi_modem_sleep(void);
void hub_wifi_follow_standby(bool standby);
bool hub_touchscreen_begin_sleep(void);
void hub_touchscreen_end_sleep(void);
#endif
esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *data, size_t size);
esp_err_t nvs_commit(nvs_handle_t handle);
void test_log(const char *tag, const char *format, ...);
#define ESP_LOGI test_log
#define ESP_LOGW test_log
#define ESP_LOGE test_log
