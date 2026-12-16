// Run the real worker's job/coffee/delivery functions with in-memory services only.
#define GBS_WORKER_TEST
#include "../main/main.c"
#include <assert.h>

gbs_config_t gbs_config;
gbs_request_info_t gbs_grinder_request, gbs_cloud_request;
static int64_t clock_us;
static bool listed_job, ongoing, fail_poll, fail_accept_reply, fail_done_reply, fail_storage, local_busy;
static bool fail_commit, fail_commit_after_done, stored, staged;
static unsigned commits;
static gbs_ledger_t durable_ledger, staged_ledger;
static feedback_receipt_t durable_receipt, staged_receipt;
static bool receipt_staged, receipt_stored, fail_receipt;
static const char *reply_type, *reply_grind;
static int64_t done_latency_us;
static int64_t wall_epoch;
static int accept_calls, done_calls, http_refusal;
static uint32_t recipe_duration_ms, sent_duration_ms, sent_mass_mg;
static unsigned recipe_begins, recipe_cancels, recipe_ticks, coffee_reads, baseline_reads;
static bool idle_background_defer;
static hub_feedback_mode_t feedback_mode = HUB_FEEDBACK_MEASURED;
static double recipe_target;
hub_feedback_mode_t hub_features_feedback_mode(void) { return feedback_mode; }
bool gbs_recipe_follow_target(const char *uuid, double *grams) { (void)uuid; *grams = recipe_target; return recipe_target > 0; }
static unsigned idle_defer_queries;
bool hub_command_idle_background_deferred(void) { ++idle_defer_queries; return idle_background_defer; }
void gbs_recipe_follow_begin(const char *uuid, bool need_target) { (void)need_target; assert(uuid && uuid[0]); ++recipe_begins; baseline_reads = coffee_reads; }
void gbs_recipe_follow_cancel(void) { ++recipe_cancels; }
void gbs_recipe_follow_tick(bool allowed) {
    assert(allowed && accepted && have_job && !pending && coffee_reads == baseline_reads);
    ++recipe_ticks;
}
static gbs_coffee_t fake_coffee;
static const char *ID = "11111111-1111-4111-8111-111111111111";
static const char *NEW_ID = "33333333-3333-4333-8333-333333333333";
static char sent_event[37];

#ifdef HUB_GRINDER
static unsigned spacing_calls;
static esp_err_t spacing_error;
static int64_t spacing_delay_us;
esp_err_t gbs_grinder_spacing(const gbs_adjustment_cup_t *cup, int64_t expires_us,
                              gbs_spacing_t *out, gbs_export_info_t *info)
{
    assert(!have_job && !pending && durable_ledger.successes == 1 && done_calls == 1);
    assert(atomic_load(&admission) == 3 && !strcmp(cup->grind_uuid, last_job_uuid));
    assert(!strcmp(cup->brew_uuid, last_receipt.brew_uuid));
    assert(cup->duration_ms == 33052 && cup->mass_mg == 29800);
    assert(expires_us == adjustment.expires_us && clock_us < expires_us);
    ++spacing_calls;
    if (spacing_error == ESP_ERR_NOT_FINISHED) return spacing_error;
    *info = (gbs_export_info_t){.stage = spacing_error ? "download" : "complete",
                               .start_us = clock_us, .bytes = 282624, .login_ms = 850};
    clock_us += spacing_delay_us;
    *out = (gbs_spacing_t){1320,1336};
    return spacing_error;
}
#endif

void test_log(const char *tag, const char *format, ...) { (void)tag; (void)format; }
const char *esp_err_to_name(esp_err_t err) { return err == ESP_OK ? "ESP_OK" : "ESP_ERR_TIMEOUT"; }
int64_t esp_timer_get_time(void) { return clock_us; }
int64_t gbs_now_ms(void) { return wall_epoch + clock_us / 1000; }
void gbs_uuid(char out[37]) { strcpy(out, "22222222-2222-4222-8222-222222222222"); }
esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *d, size_t s)
{
    (void)h;
    if (fail_storage) return ESP_FAIL;
    if (!strcmp(k,"receipt_v1")) {
        assert(s==sizeof(staged_receipt));
        if (fail_receipt) return ESP_FAIL;
        memcpy(&staged_receipt,d,s); receipt_staged=true; return ESP_OK;
    }
    assert(!strcmp(k,"ledger") && s == sizeof(ledger));
    memcpy(&staged_ledger,d,s); staged=true; return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h)
{
    (void)h; ++commits; if (fail_commit) return ESP_FAIL;
    if (staged) { durable_ledger=staged_ledger; stored=true; staged=false; }
    if (receipt_staged) { durable_receipt=staged_receipt; receipt_stored=true; receipt_staged=false; }
    return ESP_OK;
}
esp_err_t gbs_cloud_coffee(gbs_coffee_t *coffee)
{
    ++coffee_reads;
    strcpy(gbs_cloud_request.operation, "coffee"); gbs_cloud_request.http_status = 200;
    *coffee = fake_coffee; return ESP_OK;
}
esp_err_t gbs_grinder(const char *endpoint, const cJSON *body, cJSON **reply, char status[80])
{
    strcpy(gbs_grinder_request.operation, endpoint); gbs_grinder_request.http_status = 200;
    strcpy(status, "Ok"); *reply = cJSON_CreateObject(); assert(*reply);
    if (local_busy) { strcpy(status, "LocalBusy"); return ESP_ERR_TIMEOUT; }
    if (!strcmp(endpoint, "brewJobs")) {
        if (fail_poll) { gbs_grinder_request.http_status = http_refusal; strcpy(status, "TransportError"); return ESP_ERR_TIMEOUT; }
        if (http_refusal) { gbs_grinder_request.http_status = http_refusal; strcpy(status, "ClientErrorPairingIdNotExisting"); return ESP_OK; }
        cJSON *jobs = cJSON_AddArrayToObject(*reply, "brewJobs");
        if (listed_job) {
            cJSON *job = cJSON_CreateObject(); cJSON_AddItemToArray(jobs, job);
            cJSON_AddStringToObject(job, "grindUuid", ID);
            cJSON_AddNumberToObject(job, "doseTypeExpected", 2);
            cJSON_AddNumberToObject(job, "durationExpectedMs", recipe_duration_ms);
        }
    } else if (!strcmp(endpoint, "brewAccept")) {
        assert(stored&&gbs_seen(&durable_ledger,ID)&&!strcmp(durable_ledger.inflight,ID));
        ++accept_calls;
        if (!listed_job) strcpy(status, "ClientErrorBrewJobNotExisting");
        else { listed_job = false; ongoing = true; }
        if (fail_accept_reply) { strcpy(status, "TransportError"); return ESP_ERR_TIMEOUT; }
    } else {
        assert(!strcmp(endpoint, "brewDone")); ++done_calls;
        clock_us+=done_latency_us;
        if (reply_type) cJSON_AddStringToObject(*reply,"msgType",reply_type);
        if (reply_grind) cJSON_AddStringToObject(*reply,"grindUuid",reply_grind);
        sent_duration_ms = (uint32_t)cJSON_GetObjectItem(body, "durationFinalMs")->valuedouble;
        sent_mass_mg = (uint32_t)cJSON_GetObjectItem(body, "massFinalMg")->valuedouble;
        assert(stored&&gbs_seen(&durable_ledger,ID)&&!strcmp(durable_ledger.inflight,ID));
        assert(!strcmp(durable_ledger.last_outcome,"pending_result")||!strcmp(durable_ledger.last_outcome,"pending_cancel"));
        assert(durable_ledger.watermark_ms>=answer.time_ms);
        assert(!strcmp(cJSON_GetObjectItem(body, "grindUuid")->valuestring, ID));
        const char *event = cJSON_GetObjectItem(body, "brewEventUuid")->valuestring;
        assert(gbs_uuid_valid(event) && event[14] == '4' && strchr("89ab", event[19]));
        assert(strcmp(event, ID) && !strcmp(event, event_uuid));
        strcpy(sent_event, event);
        if (!ongoing) strcpy(status, "ClientErrorOngoingJobNotExisting");
        else ongoing = false;
        if (fail_commit_after_done) fail_commit=true;
        if (fail_done_reply) { strcpy(status, "TransportError"); return ESP_ERR_TIMEOUT; }
    }
    return ESP_OK;
}

static void reset(void)
{
    recipe_duration_ms = 30000;
    sent_duration_ms = sent_mass_mg = 0;
    feedback_mode = HUB_FEEDBACK_MEASURED; recipe_target = 0;
    atomic_store(&admission,0);
    memset(&ledger, 0, sizeof(ledger)); ledger.version = 1;
    memset(&grinder_health, 0, sizeof(grinder_health)); memset(&cloud_health, 0, sizeof(cloud_health));
    memset(&latest, 0, sizeof(latest)); memset(&current, 0, sizeof(current));
    memset(&answer, 0, sizeof(answer)); event_uuid[0]=0;
#ifdef HUB_GRINDER
    memset(&adjustment,0,sizeof(adjustment));
    spacing_calls=0; spacing_error=ESP_OK; spacing_delay_us=0;
#endif
    memset(&last_receipt,0,sizeof(last_receipt)); job_accepts=0; job_last_accept_ms=result_observed_ms=0;
    receipt_staged=receipt_stored=fail_receipt=false; reply_type=reply_grind=NULL; done_latency_us=0;
    memset(&last_result, 0, sizeof(last_result)); last_job_uuid[0]=0;
    active = cloud_initialized = storage_ok = true;
    atomic_store(&desired_active, true); atomic_store(&wifi_online, true);
    baseline_jobs = have_job = pending = accepted = canceled = ongoing_missing = pairing_problem = invalid_coffee = local_busy = false;
    listed_job = ongoing = fail_poll = fail_accept_reply = fail_done_reply = fail_storage = false;
    fail_commit=fail_commit_after_done=stored=staged=false;
    commits=0;
    next_jobs = job_deadline_us = answer_deadline_us = 0;
    pairing_refused_since_us = -1;
    clock_us = 1000000; wall_epoch=1800000000000LL;
    accepts = 0; accept_calls = done_calls = http_refusal = 0;
    recipe_begins = recipe_cancels = recipe_ticks = coffee_reads = baseline_reads = 0;
    idle_background_defer = false; idle_defer_queries = 0;
    gbs_config.pairing_id = 42;
    issue[0] = storage_issue[0] = 0;
    fake_coffee = (gbs_coffee_t){.time_ms = 1799999990000LL, .duration_ms = 30000, .mass_mg = 30000, .usable = true};
}
static void cold_boot(void)
{
    gbs_ledger_t persisted=durable_ledger;
    feedback_receipt_t persisted_receipt=durable_receipt;
    bool had_receipt=receipt_stored;
    bool had_record=stored, remote_listed=listed_job, remote_ongoing=ongoing;
    gbs_coffee_t remote_coffee=fake_coffee;
    int64_t wall_now=gbs_now_ms()+3000;
    reset();
    wall_epoch=wall_now-clock_us/1000;
    listed_job=remote_listed; ongoing=remote_ongoing; fake_coffee=remote_coffee;
    durable_ledger=persisted; stored=had_record;
    if (had_record) ledger=persisted;
    baseline_jobs=true; cloud_initialized=false;
    restore_ledger(had_record?ESP_OK:ESP_ERR_NVS_NOT_FOUND,sizeof(ledger));
    if (had_receipt) { last_receipt=durable_receipt=persisted_receipt; receipt_stored=true; }
    restore_feedback_receipt(had_receipt?ESP_OK:ESP_ERR_NVS_NOT_FOUND,sizeof(last_receipt));
    assert(!have_job&&!pending&&!accepted&&!answer.usable&&!current.uuid[0]);
    assert(!cloud_health.ok&&!grinder_health.ok&&!latest.time_ms);
    assert(!accept_calls&&!done_calls&&!recipe_begins&&!recipe_ticks);
    cJSON *display=cJSON_CreateObject(); add_display_state(display);
    assert(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(display,"baseline_pending")));
    assert(cJSON_GetObjectItemCaseSensitive(display,"job_deadline_ms")->valuedouble==0);
    assert(cJSON_GetObjectItemCaseSensitive(display,"answer_deadline_ms")->valuedouble==0);
    assert(!cJSON_GetObjectItemCaseSensitive(display,"unconfirmed_grams"));
    assert(!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(display,"flow_result_valid")));
    assert(!cJSON_GetObjectItemCaseSensitive(display,"flow_job_uuid")->valuestring[0]);
    cJSON_Delete(display);
}
static void measured(void);
static void boot_recovery(void)
{
    for(unsigned checkpoint=0;checkpoint<5;++checkpoint) {
        reset(); listed_job=true;
        if(checkpoint) jobs_tick(); // The accept is preceded by a committed seen/inflight record.
        if(checkpoint==2) {
            clock_us+=45000000;
            gbs_coffee_t result={.time_ms=gbs_now_ms(),.duration_ms=31000,.mass_mg=30000,.usable=true};
            prepare_answer(&result,false); assert(pending&&done_calls==0);
        } else if(checkpoint==3) {
            fail_commit_after_done=true; measured();
            assert(done_calls==1&&!storage_ok&&!strcmp(durable_ledger.last_outcome,"pending_result"));
        } else if(checkpoint==4) {
            fail_done_reply=true; measured();
            assert(done_calls==1&&!strcmp(durable_ledger.last_outcome,"delivery_unknown"));
        }
        cold_boot();
        assert(storage_ok);
        if(checkpoint&&checkpoint<4) assert(!strcmp(ledger.last_outcome,"interrupted_by_restart"));
        if(checkpoint==4) assert(!strcmp(ledger.last_outcome,"delivery_unknown"));
        listed_job=true; jobs_tick(); // Even a relisted pre-boot job is only a baseline.
        assert(!baseline_jobs&&gbs_seen(&ledger,ID)&&!have_job);
        coffee_tick(); jobs_tick();
        assert(!accept_calls&&!done_calls&&!recipe_begins&&!recipe_ticks);
        cloud_initialized=true;
        jobs_tick(); assert(!have_job&&!accept_calls&&!done_calls);
        const char *old_id=ID; ID=NEW_ID; listed_job=true; jobs_tick();
        assert(have_job&&accepted&&accept_calls==1&&recipe_begins==1&&recipe_ticks==1);
        coffee_tick(); assert(!done_calls); // The old Cloud coffee is below the fresh acceptance watermark.
        measured(); assert(done_calls==1&&ledger.successes==1&&!have_job);
        ID=old_id;
    }
    reset(); listed_job=true; jobs_tick(); measured();
    assert(ledger.successes==1&&!strcmp(ledger.last_outcome,"success"));
    cJSON *display=cJSON_CreateObject(); add_display_state(display);
    assert(!strcmp(cJSON_GetObjectItemCaseSensitive(display,"flow_job_uuid")->valuestring,ID));
    assert(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(display,"flow_result_valid")));
    assert(cJSON_GetObjectItemCaseSensitive(display,"flow_result_grams")->valuedouble==29.8);
    cJSON_Delete(display);
    const char *completed_id=ID; ID=NEW_ID; listed_job=true; jobs_tick();
    assert(have_job);
    display=cJSON_CreateObject(); add_display_state(display);
    assert(!strcmp(cJSON_GetObjectItemCaseSensitive(display,"flow_job_uuid")->valuestring,NEW_ID));
    assert(!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(display,"flow_result_valid")));
    cJSON_Delete(display);
    ID=completed_id;
    reset(); listed_job=true; jobs_tick(); measured();
    cold_boot();
    assert(ledger.successes==1&&ledger.last_duration_ms==33052&&ledger.last_mass_mg==29800);
    assert(!ledger.last_outcome[0]&&gbs_seen(&ledger,ID)); // History survives without a current-cup success.
    assert(commits==0); // Clearing the current-cup display state does not add a Flash write.
    reset(); ledger.version=99;
    restore_ledger(ESP_OK,sizeof(ledger)); listed_job=true; jobs_tick();
    assert(!storage_ok&&!accept_calls&&!done_calls&&!recipe_begins);
    reset(); listed_job=true; jobs_tick();
    ledger=durable_ledger; fail_commit=true;
    restore_ledger(ESP_OK,sizeof(ledger));
    assert(!storage_ok&&!strcmp(ledger.last_outcome,"interrupted_by_restart"));
    int old_accepts=accept_calls; listed_job=true; jobs_tick();
    assert(accept_calls==old_accepts&&!done_calls);
}
static void measured(void)
{
    clock_us += 45000000;
    fake_coffee.time_ms = gbs_now_ms(); fake_coffee.duration_ms = 33052; fake_coffee.mass_mg = 29800;
    coffee_tick();
}
static void event_identity(void)
{
    // Identical clocks, results and stuck RNG, including after a simulated restart.
    const char *original = ID;
    char first[37];
    for (unsigned i = 0; i < 3; ++i) {
        reset();
        ID = i == 1 ? NEW_ID : original;
        listed_job = true;
        jobs_tick();
        measured();
        assert(accept_calls == 1 && done_calls == 1 && !have_job && ledger.successes == 1);
        assert(sent_duration_ms == 33052 && sent_mass_mg == 29800);
        assert(receipt_stored && !strcmp(sent_event, durable_receipt.brew_uuid));
        if (!i) strcpy(first, sent_event);
        else if (i == 1) assert(strcmp(first, sent_event));
        else assert(!strcmp(first, sent_event));
    }
    // A non-v4 job still uses the legacy v4 generator.
    reset();
    ID = "11111111-1111-7111-8111-111111111111";
    listed_job = true;
    jobs_tick();
    measured();
    assert(done_calls == 1 && !strcmp(sent_event, "22222222-2222-4222-8222-222222222222"));
    ID = original;
    puts("Brew event identity: distinct grinds, stable event and unchanged feedback passed");
}
static void idle_coffee_scheduling(void)
{
    reset(); idle_background_defer=true;
    int64_t due=clock_us-123, original_due=due;
    gbs_health_t before=cloud_health;
    scheduled_coffee_tick(&due); clock_us+=1000000; scheduled_coffee_tick(&due);
    assert(due==original_due&&coffee_reads==0&&idle_defer_queries==2);
    assert(!memcmp(&before,&cloud_health,sizeof(before))&&!recipe_ticks&&!commits);
    idle_background_defer=false; scheduled_coffee_tick(&due);
    assert(coffee_reads==1&&due==clock_us+60000000&&cloud_health.ok);
    unsigned queries=idle_defer_queries;
    scheduled_coffee_tick(&due); assert(coffee_reads==1&&idle_defer_queries==queries);

    reset(); idle_background_defer=true; have_job=true; accepted=false;
    ledger.watermark_ms=gbs_now_ms(); due=clock_us+60000000;
    scheduled_coffee_tick(&due);
    assert(coffee_reads==1&&idle_defer_queries==0&&due==clock_us+3000000);
    clock_us+=2999999; scheduled_coffee_tick(&due); assert(coffee_reads==1);
    accepted=true;
    ++clock_us; scheduled_coffee_tick(&due);
    assert(coffee_reads==2&&idle_defer_queries==0&&due==clock_us+3000000);
    pending=true; due=clock_us; scheduled_coffee_tick(&due);
    assert(coffee_reads==3&&idle_defer_queries==0&&due==clock_us+60000000);

    reset(); idle_background_defer=true; cloud_initialized=false; due=0;
    scheduled_coffee_tick(&due);
    assert(coffee_reads==0&&idle_defer_queries==0&&due==0);
    assert(read_coffee(&latest)==ESP_OK&&coffee_reads==1&&idle_defer_queries==0);
    // Job admission takes its own fresh baseline and starts recipe following immediately.
    cloud_initialized=true; listed_job=true; jobs_tick();
    assert(have_job&&accepted&&coffee_reads==2&&idle_defer_queries==0&&recipe_ticks==1);
}
static void corrected_wake_clock(void)
{
    const int64_t offsets[] = {1, 60000, 87670, 120000, 120001, 1606000};
    for (unsigned i=0;i<sizeof(offsets)/sizeof(offsets[0]);++i) {
        reset();
        gbs_remember(&ledger, NEW_ID);
        ledger.watermark_ms = gbs_now_ms() + offsets[i];
        listed_job = true;
        jobs_tick();
        assert(have_job && accepted && ledger.watermark_ms == gbs_now_ms());
        assert(gbs_seen(&ledger, NEW_ID));
        coffee_tick(); assert(done_calls == 0); // The fresh baseline cup is never replayed.
        measured(); assert(done_calls == 1 && ledger.successes == 1 && !have_job);
        listed_job = true; jobs_tick(); assert(accept_calls == 1 && done_calls == 1);
    }

    reset();
    ledger.watermark_ms = gbs_now_ms() + 120000;
    fake_coffee.time_ms = ledger.watermark_ms;
    listed_job = true; jobs_tick();
    assert(have_job && ledger.watermark_ms == gbs_now_ms() + 120000);
    measured(); assert(have_job && done_calls == 0); // Retain a future cup confirmed by the fresh Cloud baseline.

    reset(); ledger.watermark_ms = gbs_now_ms() + 1606000;
    fake_coffee.time_ms = ledger.watermark_ms;
    listed_job = true; jobs_tick();
    assert(!have_job && !accept_calls && !done_calls); // A bad Cloud clock cannot authorize rebasing.

    reset(); cloud_initialized = false;
    ledger.watermark_ms = gbs_now_ms() + 1606000;
    listed_job = true; jobs_tick();
    assert(!have_job && !accept_calls && ledger.watermark_ms == gbs_now_ms() + 1606000);
}
static void long_cup_feedback(void)
{
    reset();
    recipe_duration_ms = 45000;
    listed_job = true;
    jobs_tick();
    assert(have_job && accepted);
    clock_us += 83000000;
    fake_coffee = (gbs_coffee_t){.time_ms=gbs_now_ms(), .duration_ms=82315, .mass_mg=29400, .usable=true};
    coffee_tick();
    assert(done_calls == 1 && !have_job && ledger.successes == 1);
    assert(sent_duration_ms == 65535 && sent_mass_mg == 29400);
    assert(durable_ledger.last_duration_ms == 82315 && durable_ledger.last_mass_mg == 29400);
    cJSON *display = cJSON_CreateObject();
    add_display_state(display);
    assert(cJSON_GetObjectItem(display, "flow_result_seconds")->valuedouble == 82.315);
    assert(cJSON_GetObjectItem(display, "flow_protocol_seconds")->valuedouble == 65.535);
    cJSON_Delete(display);
    cold_boot();
    assert(ledger.last_duration_ms == 82315 && ledger.successes == 1 && gbs_seen(&ledger, ID));
}

#ifdef HUB_GRINDER
static bool modem_sleep, command_busy, session_ready;
bool hub_wifi_station_has_ip(void) { return atomic_load(&wifi_online); }
bool hub_wifi_modem_sleep(void) { return modem_sleep; }
void hub_wifi_follow_standby(bool value) { modem_sleep = value; }
bool hub_touchscreen_begin_sleep(void) { return !command_busy && hub_grinder_begin_maintenance(); }
void hub_touchscreen_end_sleep(void) { hub_grinder_end_maintenance(); }
esp_err_t gbs_cloud_connect(void) { return session_ready ? ESP_OK : ESP_FAIL; }

static void power_follow(void)
{
    reset();
    hub_grinder_follow_enable(true);
    hub_grinder_follow_bind(true);
    for (unsigned cycle=0; cycle<10; ++cycle) {
        gbs_grinder_request.endpoint_unreachable=true;
        fail_poll=true;
        jobs_tick();
        clock_us+=20000000;
        local_busy=true; jobs_tick(); local_busy=false;
        assert(hub_grinder_standby_failures()==1 && !modem_sleep);
        jobs_tick();
        clock_us+=10000000;
        command_busy=true; jobs_tick(); command_busy=false;
        assert(!modem_sleep);
        jobs_tick();
        assert(modem_sleep && hub_grinder_standby_active() && !hub_grinder_busy());
        atomic_store(&wifi_online,false); jobs_tick(); atomic_store(&wifi_online,true);
        assert(modem_sleep && hub_grinder_standby_failures()==0);
        fail_poll=false;
        jobs_tick();
        assert(!modem_sleep && !hub_grinder_standby_active() && !commits);
    }
    fail_poll=true;
    jobs_tick(); clock_us+=20000000; jobs_tick();
    atomic_store(&wifi_online,false); jobs_tick(); atomic_store(&wifi_online,true);
    clock_us+=30000000; jobs_tick();
    assert(!modem_sleep && hub_grinder_standby_failures()==1);
    clock_us+=15000000; jobs_tick(); clock_us+=15000000; jobs_tick();
    assert(modem_sleep);
    fail_poll=false; http_refusal=403; jobs_tick(); http_refusal=0;
    assert(!modem_sleep && !accept_calls);

    hub_grinder_standby_confirm();
    cloud_initialized=false; listed_job=true; session_ready=false;
    jobs_tick();
    assert(!modem_sleep && !accept_calls && !gbs_seen(&ledger,ID));
    session_ready=true; jobs_tick();
    assert(have_job && accepted && accept_calls==1 && recipe_ticks==1 && coffee_reads==1);
    measured();
    assert(ledger.successes==1 && done_calls==1);
    hub_grinder_standby_confirm();
    listed_job=true; jobs_tick();
    assert(!have_job && accept_calls==1 && done_calls==1);
    const char *previous_id=ID;
    ID=NEW_ID; listed_job=true; cloud_initialized=false;
    hub_grinder_standby_confirm(); jobs_tick();
    assert(!modem_sleep && have_job && accepted && accept_calls==2 && recipe_ticks==2);
    measured(); assert(done_calls==2 && ledger.successes==2);
    ID=previous_id;
    hub_grinder_standby_confirm();
    hub_grinder_follow_enable(false);
    assert(!hub_grinder_standby_active());
    hub_grinder_follow_enable(true); hub_grinder_follow_bind(false);
    assert(!hub_grinder_follow_bound());
    puts("S31 standby: ten cycles, local contention, Wi-Fi loss, refusal, command guard and first-cup delivery passed");
}
#endif

static void feedback_receipts(void)
{
    const char *types[]={"brewDoneRes",NULL,"brewJobsRes","brewDoneRes",NULL};
    const char *ids[]={ID,NULL,ID,NEW_ID,ID};
    for(unsigned i=0;i<sizeof(types)/sizeof(types[0]);++i) {
        reset(); listed_job=true; jobs_tick();
        clock_us+=51000000; listed_job=true; jobs_tick(); /* The grinder relists a long-running cup. */
        assert(job_accepts==2 && accepted);
        clock_us+=41000000; reply_type=types[i]; reply_grind=ids[i]; done_latency_us=120000;
        int64_t observed=gbs_now_ms();
        fake_coffee=(gbs_coffee_t){.time_ms=observed-300,.duration_ms=34955,.mass_mg=19800,.usable=true};
        coffee_tick(); jobs_tick(); coffee_tick();
        bool mismatch=i==2 || i==3;
        assert(!have_job && done_calls==1 && ledger.successes==(mismatch?0u:1u));
        assert(!strcmp(ledger.last_outcome,mismatch?"delivery_unknown":"success"));
        assert(receipt_stored && durable_receipt.http_status==200 && !strcmp(durable_receipt.status,"Ok"));
        assert(durable_receipt.coffee_ms==observed-300 && durable_receipt.observed_ms==observed);
        assert(durable_receipt.request_ms==observed && durable_receipt.response_ms==observed+120);
        assert(durable_receipt.accepts==2 && durable_receipt.last_accept_ms==observed-41000);
        assert(durable_receipt.duration_ms==34955 && durable_receipt.mass_mg==19800);
        assert(durable_receipt.type_echo==(i==2?ECHO_MISMATCH:types[i]?ECHO_MATCH:ECHO_ABSENT));
        assert(durable_receipt.grind_echo==(i==3?ECHO_MISMATCH:ids[i]?ECHO_MATCH:ECHO_ABSENT));
        cold_boot();
        cJSON *j=cJSON_CreateObject(); add_display_state(j);
        cJSON *r=cJSON_GetObjectItem(j,"last_feedback_receipt");
        assert(r && !strcmp(cJSON_GetObjectItem(r,"grind_uuid")->valuestring,ID));
        assert(!strcmp(cJSON_GetObjectItem(r,"brew_event_uuid")->valuestring,sent_event));
        assert(cJSON_GetObjectItem(r,"response_ms")->valuedouble==observed+120);
        assert(!have_job && !last_job_uuid[0] && !done_calls);
        cJSON_Delete(j);
    }
    last_receipt.grind_echo=255; restore_feedback_receipt(ESP_OK,sizeof(last_receipt));
    assert(!last_receipt.grind_uuid[0]);
    reset(); listed_job=true; jobs_tick(); fail_receipt=true; measured();
    assert(storage_ok && durable_ledger.successes==1 && !receipt_stored);
    puts("Grinder receipts: relist, measured timing, optional echoes, mismatches, no replay and restart passed");
}

#ifdef HUB_GRINDER
static void spacing_readback(void)
{
    for (unsigned scenario=0; scenario<6; ++scenario) {
        reset(); listed_job=true; jobs_tick();
        if (scenario==2) fail_done_reply=true;
        if (scenario==3) reply_grind=NEW_ID;
        if (scenario==4) fail_commit_after_done=true;
        measured();
        unsigned saved=commits;
        adjustment_observe(); adjustment_tick(true);
        assert(!spacing_calls && done_calls==1);
        clock_us+=2000000;
        if (scenario>=2 && scenario<=4) {
            adjustment_observe(); adjustment_tick(true);
            assert(!spacing_calls && !adjustment.checking && done_calls==1);
            continue;
        }
        assert(adjustment.checking && ledger.successes==1);
        local_busy=true; jobs_tick(); adjustment_tick(true);
        assert(!spacing_calls);
        local_busy=false; jobs_tick();
        adjustment_tick(false);
        idle_background_defer=true; adjustment_tick(true); idle_background_defer=false;
        assert(hub_grinder_begin_maintenance()); adjustment_tick(true); hub_grinder_end_maintenance();
        assert(!spacing_calls && adjustment.checking);
        if (scenario==5) {
            clock_us+=19000000; adjustment_observe(); adjustment_tick(true);
            assert(!spacing_calls && !adjustment.checking && !adjustment.spacing.grind_um10);
            continue;
        }
        spacing_error=ESP_ERR_NOT_FINISHED; adjustment_tick(true);
        assert(spacing_calls==1 && adjustment.checking && !hub_grinder_busy());
        spacing_error=scenario==1 ? ESP_ERR_INVALID_RESPONSE : ESP_OK;
        spacing_delay_us=7800000;
        adjustment_tick(true); adjustment_observe(); adjustment_tick(true);
        assert(spacing_calls==2 && !adjustment.checking && !hub_grinder_busy());
        assert(done_calls==1 && ledger.successes==1 && !strcmp(ledger.last_outcome,"success"));
        assert(saved==commits && !memcmp(&durable_ledger,&ledger,sizeof(ledger)));
        cJSON *j=cJSON_CreateObject(); add_display_state(j);
        cJSON *a=cJSON_GetObjectItem(j,"adjustment");
        assert(a && !strcmp(cJSON_GetObjectItem(a,"state")->valuestring,scenario?"unknown":"confirmed"));
        assert(!strcmp(cJSON_GetObjectItem(a,"grind_uuid")->valuestring,ID));
        assert(cJSON_GetObjectItem(a,"attempts")->valueint==1);
        assert(cJSON_GetObjectItem(a,"download_bytes")->valueint==282624);
        assert(cJSON_GetObjectItem(a,"login_ms")->valueint==850);
        assert(cJSON_GetObjectItem(a,"elapsed_ms")->valueint==7800);
        if (scenario) assert(!cJSON_GetObjectItem(a,"grind_um10") &&
                             !cJSON_GetObjectItem(a,"delta_um10") && !cJSON_GetObjectItem(a,"direction"));
        else assert(cJSON_GetObjectItem(a,"grind_um10")->valueint==1320 &&
                    cJSON_GetObjectItem(a,"recipe_um10")->valueint==1336 &&
                    cJSON_GetObjectItem(a,"delta_um10")->valueint==16 &&
                    !strcmp(cJSON_GetObjectItem(a,"direction")->valuestring,"coarser"));
        cJSON_Delete(j);
        if (!scenario) {
            const char *first=ID;
            ID=NEW_ID; listed_job=true; jobs_tick();
            assert(have_job);
            adjustment_observe(); adjustment_tick(true);
            assert(!adjustment.grind[0] && !adjustment.spacing.grind_um10 && done_calls==1);
            ID=first;
        }
        cold_boot(); adjustment_observe(); adjustment_tick(true);
        assert(!adjustment.checking && !spacing_calls && !done_calls);
    }
    puts("S31 readback: committed success, failure isolation, expiry, new cup and restart passed");
}

static void spacing_timeout(void)
{
    enum { RECOVERED, TWO_TIMEOUTS, TOO_LATE, NEW_JOB, LATE_SUCCESS };
    for (int scenario=RECOVERED; scenario<=LATE_SUCCESS; ++scenario) {
        reset(); listed_job=true; jobs_tick(); measured(); adjustment_observe();
        unsigned saved=commits;
        int64_t deadline=adjustment.expires_us;
        clock_us+=2000000; jobs_tick();
        spacing_error=ESP_ERR_TIMEOUT;
        spacing_delay_us=scenario==TOO_LATE ? 11000000 : 6149000;
        adjustment_tick(true);
        assert(!hub_grinder_busy() && spacing_calls==1 && adjustment.attempts==1);
        assert(!adjustment.spacing.grind_um10 && adjustment.expires_us==deadline);
        if (scenario==TOO_LATE) {
            assert(!adjustment.checking && adjustment.error==ESP_ERR_TIMEOUT);
        } else {
            assert(adjustment.checking);
            adjustment_tick(true); // No immediate retry in the same turn.
            clock_us+=2000000; adjustment_tick(false);
            assert(spacing_calls==1);
            const char *previous=ID;
            if (scenario==NEW_JOB) { ID=NEW_ID; listed_job=true; }
            jobs_tick(); adjustment_observe();
            if (scenario==NEW_JOB) {
                adjustment_tick(true);
                assert(have_job && !adjustment.checking && spacing_calls==1 && done_calls==1);
                ID=previous;
                continue;
            }
            idle_background_defer=true; adjustment_tick(true); idle_background_defer=false;
            assert(spacing_calls==1 && adjustment.checking);
            spacing_error=scenario==TWO_TIMEOUTS ? ESP_ERR_TIMEOUT : ESP_OK;
            spacing_delay_us=scenario==LATE_SUCCESS ? deadline-clock_us : 1000000;
            adjustment_tick(true);
            assert(spacing_calls==2 && adjustment.attempts==2 && !hub_grinder_busy());
            assert((adjustment.error==ESP_OK)==(scenario==RECOVERED));
            assert(adjustment.spacing.grind_um10==(scenario==RECOVERED ? 1320 : 0));
        }
        unsigned calls=spacing_calls;
        clock_us+=1000000; jobs_tick(); adjustment_observe(); adjustment_tick(true);
        assert(!adjustment.checking && spacing_calls==calls && adjustment.expires_us==deadline);
        assert(saved==commits && done_calls==1 && ledger.successes==1 && !strcmp(ledger.last_outcome,"success"));
        assert(!memcmp(&durable_ledger,&ledger,sizeof(ledger)));
    }
    puts("S31 read-only timeout: recovery, retry bound, hard deadline, new job and no replay passed");
}
#endif

int main(void)
{
    event_identity();
    feedback_receipts();
#ifdef HUB_GRINDER
    power_follow();
    spacing_readback();
    spacing_timeout();
#endif
    long_cup_feedback();
    idle_coffee_scheduling();
    boot_recovery();
    corrected_wake_clock();
    // Background battery acquisition observes admission without reserving it or changing worker state.
    for(int state=0;state<=3;++state) {
        atomic_store(&admission,state);
        assert(hub_grinder_busy()==(state!=0));
        assert(atomic_load(&admission)==state);
        assert(hub_grinder_busy()==(state!=0));
        assert(atomic_load(&admission)==state);
    }
    atomic_store(&admission,0);
    assert(hub_grinder_begin_maintenance());
    assert(!hub_grinder_begin_maintenance());
    hub_grinder_end_maintenance();
    assert(hub_grinder_begin_recipe_probe());
    assert(!hub_grinder_begin_maintenance());
    hub_grinder_end_recipe_probe();
    atomic_store(&admission,1);
    assert(!hub_grinder_begin_maintenance());
    atomic_store(&admission,0);
    reset(); listed_job = true;
    assert(hub_grinder_begin_maintenance());
    jobs_tick();
    assert(!have_job && accept_calls == 0 && !gbs_seen(&ledger, ID) && ledger.watermark_ms == 0);
    hub_grinder_end_maintenance();
    jobs_tick();
    assert(have_job && accept_calls == 1 && !hub_grinder_begin_maintenance());
    assert(recipe_begins == 1 && recipe_ticks == 1 && baseline_reads > 0);
    measured();
    assert(recipe_begins == 1 && recipe_cancels > 0);
    assert(hub_grinder_begin_maintenance());
    hub_grinder_end_maintenance();
    reset(); listed_job = true; jobs_tick();
    cJSON *display = cJSON_CreateObject();
    add_display_state(display);
    assert(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(display, "have_job")));
    assert(cJSON_GetObjectItemCaseSensitive(display, "job_deadline_ms")->valuedouble == job_deadline_us / 1000);
    assert(!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(display, "pending")));
    assert(!strcmp(cJSON_GetObjectItemCaseSensitive(display,"flow_job_uuid")->valuestring,ID));
    assert(!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(display,"flow_result_valid")));
    cJSON_Delete(display);
    gbs_coffee_t empty = {0}; prepare_answer(&empty, true);
    display = cJSON_CreateObject(); add_display_state(display);
    assert(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(display, "canceling")));
    assert(cJSON_GetObjectItemCaseSensitive(display, "answer_deadline_ms")->valuedouble == answer_deadline_us / 1000);
    assert(cJSON_GetObjectItemCaseSensitive(display, "job_deadline_ms")->valuedouble == 0);
    assert(!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(display,"flow_result_valid")));
    cJSON_Delete(display);
    reset();
    fail_poll = true; for (int i = 0; i < 100; ++i) jobs_tick();
    assert(!grinder_health.ok && grinder_health.failures == 100 && !have_job);
    fail_poll = false; listed_job = true; jobs_tick();
    assert(have_job && accepted && accept_calls == 1 && !grinder_health.error[0]);
    assert(grinder_health.recoveries == 1 && grinder_health.last_error[0]);
    measured(); assert(done_calls == 1 && ledger.successes == 1 && !have_job);
    assert(ledger.last_duration_ms == 33052 && ledger.last_mass_mg == 29800);
    listed_job = true; jobs_tick(); assert(!have_job && accept_calls == 1 && recipe_ticks == 1); // No replay.

    reset(); baseline_jobs = true; listed_job = true; jobs_tick();
    assert(!have_job && accept_calls == 0 && recipe_ticks == 0 && gbs_seen(&ledger, ID)); // Restart skips stale jobs.

    reset(); listed_job = true; local_busy = true; jobs_tick();
    assert(!have_job && accept_calls == 0 && grinder_health.failures == 0);
    local_busy = false; jobs_tick(); local_busy = true; measured();
    assert(pending && accepted && done_calls == 0 && grinder_health.failures == 0);
    latest.mass_mg = 61200; latest.duration_ms = 40500;
    display = cJSON_CreateObject(); add_display_state(display);
    assert(cJSON_GetObjectItemCaseSensitive(display, "unconfirmed_grams")->valuedouble == 29.8);
    assert(cJSON_GetObjectItemCaseSensitive(display, "unconfirmed_seconds")->valuedouble == 33.052);
    assert(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(display,"flow_result_valid")));
    assert(cJSON_GetObjectItemCaseSensitive(display,"flow_result_grams")->valuedouble==29.8);
    cJSON_Delete(display);
    canceled = true;
    display = cJSON_CreateObject(); add_display_state(display);
    assert(!cJSON_GetObjectItemCaseSensitive(display, "unconfirmed_grams"));
    assert(!cJSON_GetObjectItemCaseSensitive(display, "unconfirmed_seconds"));
    assert(!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(display,"flow_result_valid")));
    cJSON_Delete(display); canceled = false;
    local_busy = false; jobs_tick();
    assert(!have_job && done_calls == 1 && ledger.successes == 1);
    display = cJSON_CreateObject(); add_display_state(display);
    assert(!cJSON_GetObjectItemCaseSensitive(display, "unconfirmed_grams"));
    assert(!strcmp(cJSON_GetObjectItemCaseSensitive(display,"flow_job_uuid")->valuestring,ID));
    assert(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(display,"flow_result_valid")));
    assert(cJSON_GetObjectItemCaseSensitive(display,"flow_result_grams")->valuedouble==29.8);
    assert(cJSON_GetObjectItemCaseSensitive(display,"flow_result_seconds")->valuedouble==33.052);
    cJSON_Delete(display);

    reset(); listed_job = true; jobs_tick();
    int64_t baseline = ledger.watermark_ms;
    clock_us += 45000000; fake_coffee.time_ms = gbs_now_ms(); fake_coffee.usable = false;
    coffee_tick();
    assert(invalid_coffee && have_job && !pending && done_calls == 0 && ledger.watermark_ms == baseline);
    fake_coffee.usable = true; coffee_tick(); // Cloud corrected the same record.
    assert(!invalid_coffee && !have_job && done_calls == 1 && ledger.successes == 1);
    coffee_tick(); assert(done_calls == 1);

    reset(); listed_job = true; jobs_tick();
    clock_us += 45000000; fake_coffee.time_ms = gbs_now_ms(); fake_coffee.usable = false;
    coffee_tick(); prepare_answer(&empty, true); send_answer();
    assert(!have_job && done_calls == 1 && ledger.successes == 0 && !strcmp(ledger.last_outcome, "invalid_coffee"));

    reset(); listed_job = true; jobs_tick();
    listed_job = true; jobs_tick(); // The grinder handed a waiting job back out.
    assert(accept_calls == 2 && done_calls == 0);
    measured(); assert(done_calls == 1 && ledger.successes == 1);

    reset(); listed_job = true; fail_accept_reply = true; jobs_tick();
    assert(have_job && !accepted && accept_calls == 1 && recipe_ticks == 0);
    fail_accept_reply = false; jobs_tick(); assert(accepted);
    measured(); assert(accept_calls == 1 && done_calls == 1 && ledger.successes == 1);

    reset(); listed_job = true; fail_accept_reply = true; jobs_tick();
    fail_poll = true; jobs_tick(); fail_poll = false;
    measured(); // The result arrives before a successful job-list reconciliation.
    assert(pending && !accepted && ongoing && done_calls == 0);
    fail_accept_reply = false; jobs_tick();
    assert(!have_job && !ongoing && done_calls == 1 && ledger.successes == 1);

    reset(); listed_job = true; fail_accept_reply = true; jobs_tick();
    measured(); assert(pending && !accepted);
    ongoing = false; fail_accept_reply = false; jobs_tick();
    assert(pending && ongoing_missing && done_calls == 1);
    jobs_tick(); assert(!have_job && !strcmp(ledger.last_outcome, "delivery_expired"));

    reset(); listed_job = true; jobs_tick(); fail_done_reply = true; measured();
    assert(!have_job && !strcmp(ledger.last_outcome, "delivery_unknown"));
    display = cJSON_CreateObject(); add_display_state(display);
    assert(cJSON_GetObjectItemCaseSensitive(display, "unconfirmed_grams")->valuedouble == answer.mass_mg / 1000.0);
    cJSON_Delete(display);
    jobs_tick(); coffee_tick(); assert(done_calls == 1 && ledger.successes == 0);

    reset(); listed_job = true; jobs_tick(); ongoing = false; measured();
    assert(pending && !accepted); jobs_tick();
    assert(!have_job && !strcmp(ledger.last_outcome, "delivery_expired") && done_calls == 1);

    reset(); listed_job = true; jobs_tick(); ongoing = false; measured();
    assert(pending && ongoing_missing);
    char retry_event[37];
    strcpy(retry_event, sent_event);
    listed_job = true; fail_accept_reply = true; jobs_tick();
    assert(pending && ongoing && !ongoing_missing);
    fail_accept_reply = false; jobs_tick();
    assert(!have_job && ledger.successes == 1 && done_calls == 2);
    assert(!strcmp(sent_event, retry_event) && !strcmp(durable_receipt.brew_uuid, retry_event));

    reset(); listed_job = true; fail_accept_reply = true; jobs_tick(); measured();
    clock_us = answer_deadline_us + 1; fail_accept_reply = false; jobs_tick();
    assert(!have_job && done_calls == 0 && !strcmp(ledger.last_outcome, "delivery_expired"));

    reset(); http_refusal = 403; jobs_tick();
    clock_us += 2000000; jobs_tick(); clock_us += 2000000; jobs_tick();
    assert(!pairing_problem && gbs_config.pairing_id == 42);
    clock_us += 56000000; jobs_tick();
    assert(pairing_problem && gbs_config.pairing_id == 42);
    fail_poll = true; jobs_tick();
    assert(!pairing_problem && pairing_refused_since_us == -1);
    fail_poll = false; jobs_tick(); clock_us += 59000000; jobs_tick();
    assert(!pairing_problem);
    clock_us += 1000000; jobs_tick(); assert(pairing_problem);
    http_refusal = 0; jobs_tick();
    assert(!pairing_problem && pairing_refused_since_us == -1 && grinder_health.ok);

    reset(); listed_job = true; fail_storage = true; jobs_tick();
    assert(!storage_ok && !have_job && accept_calls == 0 && done_calls == 0);
    reset(); feedback_mode = HUB_FEEDBACK_TIME; listed_job = true; jobs_tick();
    fake_coffee = (gbs_coffee_t){.time_ms = ledger.watermark_ms + 1000, .duration_ms = 28000, .time_usable = true};
    coffee_tick(); assert(!done_calls && have_job && invalid_coffee);
    recipe_target = 36; coffee_tick();
    assert(done_calls == 1 && ledger.successes == 1 && ledger.last_duration_ms == 28000 && !ledger.last_mass_mg);
    assert(last_result.recipe_mass && last_result.mass_mg == 36000 && !latest.mass_mg);
    cJSON *time_state = cJSON_CreateObject(); add_display_state(time_state);
    assert(cJSON_IsNull(cJSON_GetObjectItem(time_state, "flow_result_grams")));
    assert(!strcmp(cJSON_GetObjectItem(time_state, "flow_weight_source")->valuestring, "recipe_target"));
    cJSON_Delete(time_state);
    reset(); feedback_mode = HUB_FEEDBACK_OFF; listed_job = true; jobs_tick(); measured(); assert(!done_calls);
    puts("PASS: idle-read defer, wake-clock correction, cold-boot dedup/no replay, fresh next cup, worker recovery, ambiguous delivery and NVS failure");
}
