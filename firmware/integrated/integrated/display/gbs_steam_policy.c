#include "gbs_steam_policy.h"

gbs_steam_schedule_t gbs_steam_default_schedule(void)
{
    return (gbs_steam_schedule_t){.version = 1, .utc_offset_minutes = 480,
        .windows = {{true, false, 420, 720}, {true, true, 840, 1200}}};
}

bool gbs_steam_schedule_valid(const gbs_steam_schedule_t *s)
{
    if (!s || s->version != 1 || s->utc_offset_minutes < -720 || s->utc_offset_minutes > 840 ||
        s->utc_offset_minutes % 15) return false;
    for (unsigned i = 0; i < 2; ++i) {
        const gbs_steam_window_t *w = &s->windows[i];
        if (w->start_minute >= 1440 || w->end_minute > 1440 || w->start_minute >= w->end_minute) return false;
    }
    return !s->windows[0].enabled || !s->windows[1].enabled ||
        s->windows[0].end_minute <= s->windows[1].start_minute ||
        s->windows[1].end_minute <= s->windows[0].start_minute;
}

uint32_t gbs_steam_schedule_window(int64_t unix_seconds, const gbs_steam_schedule_t *s)
{
    if (!gbs_steam_schedule_valid(s) || unix_seconds < 1735689600 || unix_seconds > 4102444800) return 0;
    int64_t local = unix_seconds + s->utc_offset_minutes * 60;
    unsigned minute = (unsigned)(local % 86400) / 60;
    for (unsigned i = 0; i < 2; ++i)
        if (s->windows[i].enabled && minute >= s->windows[i].start_minute && minute < s->windows[i].end_minute)
            return (uint32_t)(local / 86400) * 3 + i + 1;
    return 0;
}

uint32_t gbs_steam_window(int64_t unix_seconds)
{
    gbs_steam_schedule_t s = gbs_steam_default_schedule();
    return gbs_steam_schedule_window(unix_seconds, &s);
}

bool gbs_steam_policy_step(gbs_steam_policy_t *p, const gbs_steam_input_t *in)
{
    if (!p->status.enabled) { p->status.phase = GBS_STEAM_DISABLED; return false; }
    if (!in->clock_ready) { p->status.phase = GBS_STEAM_CLOCK; return false; }
    if (!in->fresh || !in->online) {
        p->status.phase = GBS_STEAM_WAIT_MACHINE;
        if (!in->network_ready) p->offline_since = 0;
        else if (!p->offline_since) p->offline_since = in->now_ms;
        else if (in->now_ms - p->offline_since >= GBS_STEAM_SESSION_GAP_MS) p->session = false;
        return false;
    }
    p->offline_since = 0;
    gbs_steam_schedule_t defaults = gbs_steam_default_schedule();
    const gbs_steam_schedule_t *schedule = in->schedule ? in->schedule : &defaults;
    uint32_t window = gbs_steam_schedule_window(in->unix_seconds, schedule);
    if (!p->session) { p->session = true; p->session_window = window; }
    if (!window || window != p->session_window) {
        p->status.phase = GBS_STEAM_OUTSIDE;
        return false;
    }
    p->status.target = schedule->windows[window % 3 - 1].target;
    // The journal survives sleep/reconnect; a manual choice owns the whole window.
    if (p->record.window == window) {
        // Late readback resolves the state without replaying the uncertain write.
        if (p->record.outcome == GBS_STEAM_UNKNOWN && in->steam_enabled == p->status.target)
            p->record.outcome = GBS_STEAM_READY;
        p->status.phase = (gbs_steam_phase_t)p->record.outcome;
        if (p->status.phase == GBS_STEAM_READY && in->steam_enabled != p->status.target)
            p->record.outcome = p->status.phase = GBS_STEAM_MANUAL;
        return false;
    }
    if (!in->idle) { p->status.phase = GBS_STEAM_WAIT_IDLE; return false; }
    if (in->steam_enabled == p->status.target) {
        p->record = (gbs_steam_record_t){window, GBS_STEAM_READY};
        p->status.phase = GBS_STEAM_READY;
        return false;
    }
    p->status.phase = GBS_STEAM_APPLYING;
    return true;
}
