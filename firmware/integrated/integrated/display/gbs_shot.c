// Display-only Mini R telemetry. No machine control or grinder feedback.
#include "gbs_shot.h"
#include <math.h>

static bool mass(double grams) { return grams >= 0 && grams <= 5000; }

static void sample(gbs_shot_t *s)
{
    s->rate = NAN;
    if (!mass(s->grams)) return;
    // Wait for tare. If the zero notification was lost, resume at the first
    // plausible net reading after startup, without inventing a zero point.
    bool early = s->seconds < 3.5;
    bool at_target = s->goal_g > 0 && s->grams >= s->goal_g;
    bool waiting_for_zero = !s->count && s->grams > 0;
    if ((waiting_for_zero && (early || at_target)) || (early && at_target)) {
        s->grams = NAN;
        return;
    }
    if (early && s->grams == 0 && s->max_g > 0) {
        s->count = 0;
        s->max_g = 0;
        s->peak = NAN;
    }
    s->max_g = fmaxf(s->max_g, s->grams);
    // Keep the whole shape on long shots, retaining the last two readings at full resolution.
    if (s->count == sizeof(s->points) / sizeof(*s->points)) {
        unsigned n = 1;
        for (unsigned i = 2; i <= s->count - 2; i += 2) {
            gbs_shot_point_t kept = s->points[i];
            kept.gap_before |= s->points[i-1].gap_before;
            s->points[n++] = kept;
        }
        s->points[n++] = s->points[s->count - 1];
        s->count = n;
    }
    gbs_shot_point_t point = {.seconds=s->seconds, .grams=s->grams};
    if (s->count) {
        const gbs_shot_point_t *last = &s->points[s->count - 1];
        point.gap_before = s->seconds - last->seconds > 2.6;
        const gbs_shot_point_t *base = last;
        if (s->count >= 2 && s->seconds - last[-1].seconds <= 2.6) base--;
        double dt = s->seconds - base->seconds;
        // Never infer a rate over a telemetry gap, a tare or a duplicate timestamp.
        if (dt >= 0.25 && dt <= 2.6 && s->grams >= last->grams && last->grams >= base->grams) {
            s->rate = (s->grams - base->grams) / dt;
            s->peak = fmax(s->peak, s->rate);
        }
    }
    s->points[s->count++] = point;
}

double gbs_shot_clock(gbs_shot_t *s, int64_t now_ms)
{
    int64_t age = now_ms > s->last_ms ? now_ms - s->last_ms : 0;
    int limit = s->phase == SHOT_SETTLING ? 10000 : s->phase == SHOT_COMPLETE ? 5000 : 3500;
    if (age >= limit) s->phase = SHOT_HIDDEN;
    // Only the running clock advances between notifications. Stop on the reported machine time.
    return s->seconds + (s->phase == SHOT_RUNNING ? fmin(age / 1000., 1.1) : 0);
}

void gbs_shot_accept(gbs_shot_t *s, const gbs_shot_event_t *e, double goal_g, double goal_s)
{
    if (e->kind == SHOT_RESET) { s->phase = SHOT_HIDDEN; return; }
    if (e->kind == SHOT_START) {
        // A short flush has the very same start and valve flags as brewing.
        // Grant immediate entry once per new grind, even if the previous receipt is still pending.
        bool fresh = e->job && e->job != s->last_job;
        *s = (gbs_shot_t){.phase = fresh ? SHOT_RUNNING : SHOT_PENDING,
            .last_job = fresh ? e->job : s->last_job, .last_ms = e->received_ms,
            .grams = NAN, .rate = NAN, .peak = NAN,
            .goal_g = goal_g > 0 && goal_g <= 200 ? goal_g : 0,
            .goal_s = goal_s > 0 && goal_s <= 600 ? goal_s : 0};
        return;
    }
    gbs_shot_clock(s, e->received_ms);
    if (s->phase == SHOT_HIDDEN || s->phase == SHOT_COMPLETE || e->received_ms < s->last_ms) return;
    if (s->phase == SHOT_PENDING && e->kind != SHOT_UPDATE) {
        s->phase = SHOT_HIDDEN;
        return;
    }
    if (!isfinite(e->seconds) || e->seconds < 0 || e->seconds > 600) return;
    if (e->kind == SHOT_STOP) {
        if (e->seconds <= 0 || e->seconds + 0.1 < s->seconds || e->seconds > s->seconds + 3.5 ||
            (s->phase == SHOT_SETTLING && fabs(e->seconds - s->seconds) > 0.1)) return;
        s->phase = SHOT_COMPLETE;
        if (e->target_grams > 0 && e->target_grams <= 200) s->goal_g = e->target_grams;
        // The settled reading is a separate marker, never a zero-time spike in the live series.
    } else {
        if (s->phase == SHOT_SETTLING || e->seconds < s->seconds) return;
        // Only a continuing machine update can reveal an unpaired manual shot.
        if (s->phase == SHOT_PENDING && e->seconds >= 5.0) s->phase = SHOT_RUNNING;
        if (e->kind == SHOT_VALVE_OFF) s->phase = SHOT_SETTLING;
        if (s->count && e->seconds == s->seconds) {
            if (s->phase == SHOT_SETTLING) s->last_ms = e->received_ms;
            return;
        }
    }
    s->last_ms = e->received_ms;
    s->seconds = e->seconds;
    s->grams = mass(e->grams) ? e->grams : NAN;
    if (s->phase != SHOT_COMPLETE) sample(s);
}
