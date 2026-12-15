#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef HUB_MOSAICO
typedef enum {
    HUB_PROBE_INCONCLUSIVE,
    HUB_PROBE_NETWORK_DOWN,
    HUB_PROBE_UNREACHABLE,
    HUB_PROBE_REACHABLE,
} hub_grinder_probe_t;

bool hub_grinder_follow_enabled(void);
bool hub_grinder_follow_bound(void);
void hub_grinder_follow_enable(bool enabled);
/* The grinder worker owns binding, evidence and admission. The UI only changes the preference. */
void hub_grinder_follow_bind(bool configured);
bool hub_grinder_standby_observe(hub_grinder_probe_t result, int64_t now_ms);
void hub_grinder_standby_confirm(void);
bool hub_grinder_standby_active(void);
unsigned hub_grinder_standby_failures(void);
#else
static inline bool hub_grinder_standby_active(void) { return false; }
#endif
