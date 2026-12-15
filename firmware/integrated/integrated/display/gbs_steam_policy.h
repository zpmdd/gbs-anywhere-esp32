#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { GBS_STEAM_SESSION_GAP_MS = 60000 };

typedef enum {
    GBS_STEAM_DISABLED, GBS_STEAM_CLOCK, GBS_STEAM_WAIT_MACHINE,
    GBS_STEAM_OUTSIDE, GBS_STEAM_WAIT_IDLE, GBS_STEAM_APPLYING,
    GBS_STEAM_READY, GBS_STEAM_MANUAL, GBS_STEAM_FAILED,
    GBS_STEAM_UNKNOWN, GBS_STEAM_STORAGE
} gbs_steam_phase_t;

typedef struct { uint32_t window, outcome; } gbs_steam_record_t;
typedef struct {
    bool enabled, target;
    uint16_t start_minute, end_minute;
} gbs_steam_window_t;
typedef struct {
    uint32_t version;
    int16_t utc_offset_minutes;
    gbs_steam_window_t windows[2];
} gbs_steam_schedule_t;
typedef struct {
    bool enabled, target;
    gbs_steam_phase_t phase;
    gbs_steam_schedule_t schedule;
} gbs_steam_status_t;
typedef struct {
    gbs_steam_status_t status;
    gbs_steam_record_t record;
    uint32_t session_window;
    bool session;
    int64_t offline_since;
} gbs_steam_policy_t;
typedef struct {
    int64_t now_ms, unix_seconds;
    bool clock_ready, network_ready, fresh, online, idle, steam_enabled;
    const gbs_steam_schedule_t *schedule;
} gbs_steam_input_t;

// Beijing windows: [07:00, 12:00), [14:00, 20:00); zero means manual hours.
uint32_t gbs_steam_window(int64_t unix_seconds);
gbs_steam_schedule_t gbs_steam_default_schedule(void);
bool gbs_steam_schedule_valid(const gbs_steam_schedule_t *schedule);
uint32_t gbs_steam_schedule_window(int64_t unix_seconds, const gbs_steam_schedule_t *schedule);
bool gbs_steam_policy_step(gbs_steam_policy_t *policy, const gbs_steam_input_t *input);
