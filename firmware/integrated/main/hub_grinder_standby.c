#include "hub_grinder_standby.h"
#include <stdatomic.h>
#include <limits.h>

static atomic_bool enabled = true;
static atomic_bool bound, offline;
static unsigned failures;
static int64_t first_failure_ms;

bool hub_grinder_follow_enabled(void) { return atomic_load(&enabled); }
bool hub_grinder_follow_bound(void) { return atomic_load(&bound) && hub_grinder_follow_enabled(); }
bool hub_grinder_standby_active(void) { return atomic_load(&offline) && hub_grinder_follow_bound(); }
unsigned hub_grinder_standby_failures(void) { return failures; }

void hub_grinder_follow_enable(bool value)
{
    if (atomic_exchange(&enabled, value) != value) atomic_store(&offline, false);
}

void hub_grinder_follow_bind(bool configured)
{
    if (!configured) {
        failures = 0;
        atomic_store(&offline, false);
    }
    atomic_store(&bound, configured);
}

bool hub_grinder_standby_observe(hub_grinder_probe_t result, int64_t now_ms)
{
    if (result == HUB_PROBE_INCONCLUSIVE) return false;
    if (result != HUB_PROBE_UNREACHABLE) {
        failures = 0;
        if (result == HUB_PROBE_REACHABLE) atomic_store(&offline, false);
        return false;
    }
    if (!failures) first_failure_ms = now_ms;
    if (failures < UINT_MAX) ++failures;
    return hub_grinder_follow_bound() && !atomic_load(&offline)
        && failures >= 3 && now_ms - first_failure_ms >= 30000;
}

void hub_grinder_standby_confirm(void) { atomic_store(&offline, true); }
