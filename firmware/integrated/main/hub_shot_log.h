#pragma once
#include "gbs_shot.h"
#include <stdint.h>
#include <stdbool.h>

// Observation only. No observer result is used for machine or grinder decisions.
void hub_shot_bind(uint32_t generation);
void hub_shot_subscribe(uint16_t conn, uint32_t epoch, uint32_t selection);
void hub_shot_disconnect(uint16_t conn);
gbs_shot_subscription_t hub_shot_subscription(void);
struct os_mbuf;
void hub_shot_notify(uint16_t conn, uint16_t handle, struct os_mbuf *payload);
struct cJSON;
void hub_shot_recent(const struct cJSON *reply, int64_t source_ms, bool ok);
void hub_shot_job(void);
void hub_shot_result(uint32_t duration_ms, uint32_t mass_mg, bool recipe_mass);
void hub_shot_job_end(bool confirmed);
char *hub_shot_page(unsigned after);
// A single independent display cursor. The diagnostic ring is never consumed.
bool hub_shot_next(gbs_shot_event_t *event);
