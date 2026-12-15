#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"

// Timing follows upstream #57/#80; the adapter must persist before sending.
typedef enum {
    GBS_PAIR_DISABLED, GBS_PAIR_APPLYING, GBS_PAIR_ACCEPTING, GBS_PAIR_HOLDING,
    GBS_PAIR_CHECKING, GBS_PAIR_QUIET, GBS_PAIR_ASKING, GBS_PAIR_VERIFYING,
    GBS_PAIR_RESTART, GBS_PAIR_PAIRED, GBS_PAIR_STORAGE
} gbs_pair_phase_t;
typedef enum { GBS_PAIR_NONE, GBS_PAIR_APPLY, GBS_PAIR_CHECK, GBS_PAIR_VERIFY } gbs_pair_operation_t;
typedef struct {
    uint32_t version, application_id, pairing_code, pairing_id;
    bool open, has_code, protected_wait, confirmed;
} gbs_pair_record_t;
typedef struct {
    gbs_pair_record_t saved;
    gbs_pair_phase_t phase;
    gbs_pair_operation_t inflight;
    int64_t due_ms, phase_since_ms;
    uint32_t candidate_id;
    unsigned unusable;
    bool dirty;
    const char *issue;
} gbs_pairing_t;

bool gbs_pair_record_valid(const gbs_pair_record_t *record);
void gbs_pair_init(gbs_pairing_t *pair, const gbs_pair_record_t *record, int64_t now_ms);
bool gbs_pair_confirm(gbs_pairing_t *pair, uint32_t application_id, uint32_t code, int64_t now_ms);
bool gbs_pair_enter_id(gbs_pairing_t *pair, uint32_t id, int64_t now_ms);
bool gbs_pair_retry_after_restart(gbs_pairing_t *pair, int64_t now_ms);
gbs_pair_operation_t gbs_pair_due(gbs_pairing_t *pair, int64_t now_ms);
void gbs_pair_reply(gbs_pairing_t *pair, bool received, int http_status,
                    const cJSON *reply, int64_t now_ms);
void gbs_pair_storage_failed(gbs_pairing_t *pair, int64_t now_ms);
const char *gbs_pair_phase_name(gbs_pair_phase_t phase);
// Only the pairing owner may send while setup is active; logs/jobs stay silent.
bool gbs_pair_runtime_allowed(const gbs_pairing_t *pair);
