// Generic WiFi recovery adapted from Skamba/gbs-anywhere, AGPL-3.0-or-later.
#include "pairing.h"
#include <math.h>
#include <string.h>

static void phase(gbs_pairing_t *p, gbs_pair_phase_t value, int64_t now, int wait)
{
    p->phase = value;
    p->phase_since_ms = now;
    p->due_ms = now + wait;
    p->inflight = GBS_PAIR_NONE;
}

static bool number(const cJSON *j, const char *key, uint32_t *value, bool zero)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, key);
    if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble) ||
        v->valuedouble < (zero ? 0 : 1) || v->valuedouble > UINT32_MAX ||
        floor(v->valuedouble) != v->valuedouble) return false;
    *value = (uint32_t)v->valuedouble;
    return true;
}

bool gbs_pair_record_valid(const gbs_pair_record_t *r)
{
    return r && r->version == 1 && (!r->open || r->application_id) &&
        (!r->has_code || r->open) && !(r->pairing_id && r->open) &&
        (!(r->protected_wait || r->confirmed) || r->open);
}

void gbs_pair_init(gbs_pairing_t *p, const gbs_pair_record_t *r, int64_t now)
{
    memset(p, 0, sizeof(*p));
    p->issue = "";
    p->saved.version = 1;
    if (r && !gbs_pair_record_valid(r)) { gbs_pair_storage_failed(p, now); return; }
    if (r) p->saved = *r;
    if (p->saved.pairing_id) phase(p, GBS_PAIR_PAIRED, now, 0);
    else if (p->saved.protected_wait) {
        p->issue = "device_restarted_during_pairing";
        phase(p, GBS_PAIR_QUIET, now, 180000);
    } else if (p->saved.open) phase(p, GBS_PAIR_ACCEPTING, now, 40000);
    else phase(p, GBS_PAIR_APPLYING, now, 0);
}

bool gbs_pair_confirm(gbs_pairing_t *p, uint32_t application_id, uint32_t code, int64_t now)
{
    if (p->phase != GBS_PAIR_ACCEPTING || !p->saved.open || !p->saved.has_code ||
        application_id != p->saved.application_id || code != p->saved.pairing_code ||
        p->inflight != GBS_PAIR_NONE) return false;
    p->saved.confirmed = p->saved.protected_wait = p->dirty = true;
    p->issue = "";
    phase(p, GBS_PAIR_HOLDING, now, 30000);
    return true;
}

bool gbs_pair_enter_id(gbs_pairing_t *p, uint32_t id, int64_t now)
{
    if (!id || (p->phase != GBS_PAIR_ASKING && p->phase != GBS_PAIR_RESTART)) return false;
    p->candidate_id = id;
    p->issue = "";
    phase(p, GBS_PAIR_VERIFYING, now, 0);
    return true;
}

bool gbs_pair_retry_after_restart(gbs_pairing_t *p, int64_t now)
{
    if (p->phase != GBS_PAIR_RESTART && p->phase != GBS_PAIR_ASKING) return false;
    p->saved = (gbs_pair_record_t){.version = 1};
    p->dirty = true;
    p->candidate_id = 0;
    p->unusable = 0;
    p->issue = "";
    phase(p, GBS_PAIR_APPLYING, now, 0);
    return true;
}

gbs_pair_operation_t gbs_pair_due(gbs_pairing_t *p, int64_t now)
{
    if (p->inflight != GBS_PAIR_NONE || now < p->due_ms) return GBS_PAIR_NONE;
    gbs_pair_operation_t op = GBS_PAIR_NONE;
    switch (p->phase) {
    case GBS_PAIR_APPLYING: op = GBS_PAIR_APPLY; break;
    case GBS_PAIR_VERIFYING: op = GBS_PAIR_VERIFY; break;
    case GBS_PAIR_ACCEPTING: case GBS_PAIR_HOLDING: case GBS_PAIR_QUIET:
        if (!p->saved.open) break;
        // A reboot after a check starts must not probe a possibly restarting grinder.
        p->saved.protected_wait = p->dirty = true;
        phase(p, GBS_PAIR_CHECKING, now, 0);
        op = GBS_PAIR_CHECK;
        break;
    default: break;
    }
    p->inflight = op;
    return op;
}

static void paired(gbs_pairing_t *p, uint32_t id, int64_t now)
{
    p->saved = (gbs_pair_record_t){.version = 1, .pairing_id = id};
    p->dirty = true;
    p->issue = "";
    p->candidate_id = 0;
    phase(p, GBS_PAIR_PAIRED, now, 0);
}

void gbs_pair_reply(gbs_pairing_t *p, bool received, int http, const cJSON *j, int64_t now)
{
    gbs_pair_operation_t op = p->inflight;
    if (op == GBS_PAIR_NONE) return;
    p->inflight = GBS_PAIR_NONE;
    if (!received) {
        p->issue = "grinder_not_responding";
        if (op == GBS_PAIR_CHECK) phase(p, GBS_PAIR_QUIET, now, 180000);
        else phase(p, op == GBS_PAIR_APPLY ? GBS_PAIR_APPLYING : GBS_PAIR_ASKING, now, 10000);
        return;
    }
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(j, "status");
    const char *status = cJSON_IsString(s) ? s->valuestring : "";
    bool ok = http >= 200 && http < 300 && !strcmp(status, "Ok");
    if (op == GBS_PAIR_APPLY) {
        if (!strcmp(status, "ClientErrorDevAlreadyPaired")) {
            p->issue = "pairing_id_needed";
            phase(p, GBS_PAIR_ASKING, now, 0);
        } else if (ok && number(j, "applicationId", &p->saved.application_id, false)) {
            p->saved.open = true;
            p->saved.has_code = number(j, "pairingCode", &p->saved.pairing_code, true);
            p->dirty = true;
            p->unusable = 0;
            p->issue = "";
            phase(p, GBS_PAIR_ACCEPTING, now, 40000);
        } else {
            p->issue = http >= 400 && http < 500 ? "enable_local_wifi" : "invalid_pairing_reply";
            phase(p, GBS_PAIR_APPLYING, now, 10000);
        }
    } else if (op == GBS_PAIR_VERIFY) {
        if (ok && cJSON_IsArray(cJSON_GetObjectItemCaseSensitive(j, "brewJobs"))) paired(p, p->candidate_id, now);
        else {
            p->issue = http == 403 || !strncmp(status, "ClientError", 11) ? "pairing_id_refused" : "invalid_pairing_reply";
            phase(p, GBS_PAIR_ASKING, now, 0);
        }
    } else if (!strcmp(status, "ClientErrorPairingAppIdNotFound")) {
        bool confirmed = p->saved.confirmed;
        p->saved = (gbs_pair_record_t){.version = 1};
        p->dirty = true;
        p->issue = confirmed ? "check_pairing_id_or_restart" : "pairing_request_expired";
        phase(p, confirmed ? GBS_PAIR_RESTART : GBS_PAIR_APPLYING, now, 0);
    } else if (!ok || !cJSON_IsBool(cJSON_GetObjectItemCaseSensitive(j, "accepted"))) {
        p->issue = "invalid_pairing_reply";
        if (++p->unusable >= 3) phase(p, GBS_PAIR_RESTART, now, 0);
        else phase(p, GBS_PAIR_ACCEPTING, now, 40000);
    } else {
        p->unusable = 0;
        p->saved.protected_wait = false;
        p->dirty = true;
        if (!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "accepted"))) {
            p->issue = p->saved.confirmed ? "not_accepted_yet" : "";
            p->saved.confirmed = false;
            phase(p, GBS_PAIR_ACCEPTING, now, 40000);
        } else {
            uint32_t id = 0;
            if (number(j, "pairingId", &id, false)) paired(p, id, now);
            else {
                p->saved = (gbs_pair_record_t){.version = 1};
                p->issue = "pairing_id_needed";
                phase(p, GBS_PAIR_ASKING, now, 0);
            }
        }
    }
}

void gbs_pair_storage_failed(gbs_pairing_t *p, int64_t now)
{
    p->issue = "pairing_storage_failed";
    phase(p, GBS_PAIR_STORAGE, now, 0);
}

bool gbs_pair_runtime_allowed(const gbs_pairing_t *p)
{
    return p->phase == GBS_PAIR_PAIRED && p->saved.pairing_id && !p->dirty;
}

const char *gbs_pair_phase_name(gbs_pair_phase_t phase)
{
    static const char *names[] = {"disabled", "applying", "accepting", "holding", "checking", "quiet",
        "asking", "verifying", "restart_required", "paired", "storage_failed"};
    return (unsigned)phase < sizeof(names) / sizeof(*names) ? names[phase] : "storage_failed";
}
