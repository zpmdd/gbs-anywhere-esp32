#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { SHOT_SUB_PENDING, SHOT_SUB_READY, SHOT_SUB_FAILED } gbs_shot_subscription_t;

// All times in the payload are machine seconds. received_ms is local monotonic time.
typedef enum { SHOT_RESET, SHOT_START, SHOT_UPDATE, SHOT_VALVE_OFF, SHOT_STOP } gbs_shot_kind_t;
typedef struct {
    gbs_shot_kind_t kind;
    uint32_t job; // Grinder job at notification time. Zero means no active job.
    int64_t received_ms;
    double seconds, grams, target_grams; // NAN if absent, zero grams is a real reading.
    unsigned dose;                     // DoseA = 1, DoseB = 2, otherwise unknown.
} gbs_shot_event_t;

typedef struct { float seconds, grams; bool gap_before; } gbs_shot_point_t;
typedef enum { SHOT_HIDDEN, SHOT_PENDING, SHOT_RUNNING, SHOT_SETTLING, SHOT_COMPLETE } gbs_shot_phase_t;
typedef struct {
    gbs_shot_phase_t phase;
    uint32_t last_job;
    int64_t last_ms;
    double seconds, grams, rate, peak, goal_g, goal_s;
    gbs_shot_point_t points[128];
    unsigned count;
    float max_g;
} gbs_shot_t;

void gbs_shot_accept(gbs_shot_t *shot, const gbs_shot_event_t *event, double goal_g, double goal_s);
double gbs_shot_clock(gbs_shot_t *shot, int64_t now_ms);
