#include "pairing.h"
#include <assert.h>
#include <stdio.h>

static void reply(gbs_pairing_t *p, int http, const char *text, int64_t now)
{
    cJSON *j = cJSON_Parse(text);
    assert(j);
    gbs_pair_reply(p, true, http, j, now);
    cJSON_Delete(j);
}
static gbs_pairing_t start(void)
{
    gbs_pairing_t p;
    gbs_pair_init(&p, NULL, 1000);
    assert(gbs_pair_due(&p, 1000) == GBS_PAIR_APPLY);
    assert(gbs_pair_due(&p, 1000) == GBS_PAIR_NONE);
    reply(&p, 200, "{\"status\":\"Ok\",\"applicationId\":17,\"pairingCode\":52}", 1100);
    assert(p.saved.open && p.dirty && p.phase == GBS_PAIR_ACCEPTING);
    p.dirty = false;
    return p;
}
int main(void)
{
    gbs_pairing_t p = start();
    assert(!gbs_pair_runtime_allowed(&p));
    assert(gbs_pair_due(&p, 41099) == GBS_PAIR_NONE);
    assert(!gbs_pair_confirm(&p, 18, 52, 2000));
    assert(!gbs_pair_confirm(&p, 17, 51, 2000));
    assert(gbs_pair_confirm(&p, 17, 52, 2000));
    assert(!gbs_pair_confirm(&p, 17, 52, 2500));
    assert(gbs_pair_due(&p, 31999) == GBS_PAIR_NONE);
    assert(gbs_pair_due(&p, 32000) == GBS_PAIR_CHECK);
    gbs_pair_reply(&p, false, 0, NULL, 40000);
    assert(p.phase == GBS_PAIR_QUIET && p.due_ms == 220000);
    assert(!gbs_pair_confirm(&p, 17, 52, 41000));
    assert(!gbs_pair_enter_id(&p, 123, 41000));
    assert(!gbs_pair_retry_after_restart(&p, 41000));
    assert(gbs_pair_due(&p, 219999) == GBS_PAIR_NONE);
    gbs_pairing_t reboot;
    gbs_pair_init(&reboot, &p.saved, 0);
    assert(reboot.phase == GBS_PAIR_QUIET && reboot.due_ms == 180000);
    assert(gbs_pair_due(&reboot, 179999) == GBS_PAIR_NONE);
    assert(gbs_pair_due(&reboot, 180000) == GBS_PAIR_CHECK);
    reply(&reboot, 200, "{\"status\":\"Ok\",\"accepted\":true}", 181000);
    assert(reboot.phase == GBS_PAIR_ASKING && !reboot.saved.open);
    assert(!gbs_pair_enter_id(&reboot, 0, 182000));
    assert(gbs_pair_enter_id(&reboot, 123, 182000));
    assert(gbs_pair_due(&reboot, 182000) == GBS_PAIR_VERIFY);
    reply(&reboot, 403, "{\"status\":\"ClientErrorUnknownPairing\"}", 183000);
    assert(reboot.phase == GBS_PAIR_ASKING && !reboot.saved.pairing_id);
    assert(gbs_pair_enter_id(&reboot, 456, 184000));
    assert(gbs_pair_due(&reboot, 184000) == GBS_PAIR_VERIFY);
    reply(&reboot, 200, "{\"status\":\"Ok\",\"brewJobs\":[]}", 185000);
    assert(reboot.phase == GBS_PAIR_PAIRED && reboot.saved.pairing_id == 456);
    assert(!gbs_pair_runtime_allowed(&reboot));
    reboot.dirty = false;
    assert(gbs_pair_runtime_allowed(&reboot));
    gbs_pair_init(&p, &reboot.saved, 0);
    assert(gbs_pair_runtime_allowed(&p) && gbs_pair_due(&p, 200000) == GBS_PAIR_NONE);
    p = start();
    gbs_pair_init(&reboot, &p.saved, 0);
    assert(reboot.phase == GBS_PAIR_ACCEPTING && reboot.saved.pairing_code == 52);
    assert(gbs_pair_due(&reboot, 39999) == GBS_PAIR_NONE);
    assert(gbs_pair_due(&reboot, 40000) == GBS_PAIR_CHECK);
    reply(&reboot, 404, "{\"status\":\"ClientErrorPairingAppIdNotFound\"}", 41000);
    assert(reboot.phase == GBS_PAIR_APPLYING && !reboot.saved.has_code);
    p = start();
    assert(gbs_pair_confirm(&p, 17, 52, 2000));
    assert(gbs_pair_due(&p, 32000) == GBS_PAIR_CHECK);
    reply(&p, 404, "{\"status\":\"ClientErrorPairingAppIdNotFound\"}", 33000);
    assert(p.phase == GBS_PAIR_RESTART && !p.saved.open);
    assert(gbs_pair_due(&p, 1000000) == GBS_PAIR_NONE);
    assert(gbs_pair_retry_after_restart(&p, 1000001));
    assert(gbs_pair_due(&p, 1000001) == GBS_PAIR_APPLY);
    reply(&p, 409, "{\"status\":\"ClientErrorDevAlreadyPaired\"}", 1000002);
    assert(p.phase == GBS_PAIR_ASKING);
    assert(gbs_pair_due(&p, 2000000) == GBS_PAIR_NONE);
    gbs_pair_storage_failed(&p, 2000001);
    assert(!gbs_pair_runtime_allowed(&p) && gbs_pair_due(&p, 3000000) == GBS_PAIR_NONE);
    gbs_pair_record_t corrupt = {.version=1,.has_code=true};
    gbs_pair_init(&p, &corrupt, 0);
    assert(p.phase == GBS_PAIR_STORAGE);
    puts("Pairing: quiet deadlines, stale confirmation, one request across restart, ID recovery and persistence gate PASS");
}
