#include "../main/recipe_follow.c"
#include <assert.h>

gbs_config_t gbs_config;
static int64_t now_us;
static bool has_scale = true;
bool hub_features_scale_enabled(void) { return has_scale; }
static bool brewing, interactive, download_fail, download_busy, cancel_during_download, completed;
static unsigned downloads, commands;
static unsigned recipe_grams = 30;
static uint8_t saved_follow=1;
static hub_cloud_snapshot_status_t snapshot;
static hub_command_request_t captured;
static esp_err_t completion_error;
static hub_control_result_t completion_result;
static const char *ID = "11111111-1111-4111-8111-111111111111";
static const char *NEXT_ID = "33333333-3333-4333-8333-333333333333";
int64_t esp_timer_get_time(void) { return now_us; }
const char *esp_err_to_name(esp_err_t err) { return err ? "error" : "ESP_OK"; }
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (void *)1; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t m, TickType_t t) { (void)m; (void)t; return pdTRUE; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t m) { (void)m; return pdTRUE; }
esp_err_t nvs_open(const char *name, int mode, nvs_handle_t *out) { (void)name; (void)mode; *out = 1; return ESP_OK; }
void nvs_close(nvs_handle_t n) { (void)n; }
esp_err_t nvs_get_u8(nvs_handle_t n, const char *key, uint8_t *value) { (void)n; assert(!strcmp(key,"recipe_follow")); *value = saved_follow; return ESP_OK; }
esp_err_t nvs_set_u8(nvs_handle_t n, const char *key, uint8_t value) { (void)n; (void)key; (void)value; return ESP_OK; }
esp_err_t nvs_get_str(nvs_handle_t n, const char *key, char *out, size_t *size) { (void)n; (void)key; (void)out; *size = 5; return ESP_OK; }
esp_err_t nvs_set_str(nvs_handle_t n, const char *key, const char *value) { (void)n; (void)key; (void)value; return ESP_OK; }
esp_err_t nvs_commit(nvs_handle_t n) { (void)n; return ESP_OK; }
bool hub_grinder_begin_maintenance(void) { return true; }
void hub_grinder_end_maintenance(void) {}
bool hub_grinder_begin_recipe_probe(void) { return true; }
void hub_grinder_end_recipe_probe(void) {}
esp_err_t hub_config_get_machine_selection_identity(hub_machine_selection_identity_t *out) {
    strcpy(out->serial_number, gbs_config.serial); out->generation=7; return ESP_OK;
}
bool hub_brew_timer_is_brewing(void) { return brewing; }
bool hub_command_interactive_pending(void) { return interactive; }
void hub_cloud_get_snapshot_status(hub_cloud_snapshot_status_t *out) { *out = snapshot; }
void gbs_uuid(char out[37]) { strcpy(out, "22222222-2222-4222-8222-222222222222"); }
esp_err_t gbs_grinder_recipe(const char *uuid, gbs_recipe_match_t *out, unsigned *length, unsigned *time)
{
    assert(!strcmp(uuid, ID) || !strcmp(uuid, NEXT_ID));
    if (download_busy) return ESP_ERR_NOT_FINISHED;
    ++downloads; *length = 37000; *time = 1000;
    if (cancel_during_download) gbs_recipe_follow_cancel();
    if (download_fail) return ESP_FAIL;
    out->grams = recipe_grams; return ESP_OK;
}
hub_command_submit_status_t hub_command_submit(const hub_command_request_t *r, hub_command_completion_fn f, void *ctx, hub_command_submission_t *out)
{
    (void)f; (void)ctx; (void)out;
    assert(gbs_recipe_follow_can_write()); ++commands; captured = *r; return HUB_COMMAND_ACCEPTED;
}
hub_command_lookup_status_t hub_command_lookup(const char *id, esp_err_t *err, hub_control_result_t *out)
{
    (void)id; *err = completion_error; *out = completion_result;
    return completed ? HUB_COMMAND_LOOKUP_COMPLETE : HUB_COMMAND_LOOKUP_INFLIGHT;
}
static void reset(void)
{
    saved_follow=1; has_scale=true;
    now_us = 1000000; brewing = interactive = download_fail = download_busy = cancel_during_download = completed = false;
    downloads = commands = 0; completion_error = ESP_OK; completion_result = (hub_control_result_t){.ok = true};
    snapshot = (hub_cloud_snapshot_status_t){.has_cached_snapshot = true, .has_complete_bbw = true,
        .is_ready = true, .dose1 = 20, .dose2 = 30, .last_refresh_ms = 1000};
    strcpy(gbs_config.serial, "selected-machine");
    assert(gbs_recipe_follow_init() == ESP_OK); gbs_recipe_follow_begin(ID, false);
}
static void cold_boot(void)
{
    // A cold boot zeroes RAM; only the enable preference is read from NVS.
    atomic_store(&enabled,false); atomic_store(&permit_until_ms,0); atomic_store(&job_generation,0);
    probe_mutex=NULL; probe_requested[0]=job_uuid[0]=command_id[0]=0;
    attempted=probe=false; memset(&match,0,sizeof(match)); phase="disabled";
    bytes=elapsed_ms=0; last_error=ESP_OK; probe_requested_us=0;
    snapshot=(hub_cloud_snapshot_status_t){0};
    now_us=1000000; downloads=commands=0;
    assert(gbs_recipe_follow_init()==ESP_OK);
    assert(!gbs_recipe_follow_can_write()&&!gbs_recipe_follow_generation_can_write(1));
    assert(!strcmp(phase,saved_follow?"ready":"disabled"));
    gbs_recipe_follow_tick(true); gbs_recipe_follow_tick(false);
    assert(!downloads&&!commands&&!job_uuid[0]&&!command_id[0]);
}
int main(void)
{
    cold_boot(); // Restoring an enabled preference alone cannot submit a weight.
    reset(); gbs_recipe_follow_tick(false); assert(!downloads && !commands);
    gbs_recipe_follow_tick(true); assert(downloads == 1 && commands == 1);
    assert(captured.grinder_recipe_generation && captured.deadline.enforced && captured.kind == HUB_COMMAND_QUICK_WEIGHT);
    assert(captured.deadline.client_ttl_present && captured.deadline.client_ttl_ms == 12000);
    assert(captured.value.quick_weight.grams == 30 && !captured.value.quick_weight.require_no_stored_match);
    assert(!strcmp(captured.expected_serial_number, gbs_config.serial));
    gbs_recipe_follow_tick(true); assert(downloads == 1 && commands == 1);
    completed = true; gbs_recipe_follow_tick(true); assert(!strcmp(phase, "applied"));
    gbs_recipe_follow_tick(true); assert(downloads == 1 && commands == 1);
    uint32_t first_generation = captured.grinder_recipe_generation;
    gbs_recipe_follow_begin(NEXT_ID, false); recipe_grams = 43; gbs_recipe_follow_tick(true);
    assert(commands == 2 && downloads == 2 && captured.value.quick_weight.grams == 43);
    assert(!gbs_recipe_follow_generation_can_write(first_generation));
    recipe_grams = 30;
    reset(); snapshot.dose2 = 40; gbs_recipe_follow_tick(true);
    assert(captured.kind == HUB_COMMAND_QUICK_WEIGHT && !captured.value.quick_weight.require_no_stored_match && captured.value.quick_weight.grams == 30);
    assert(captured.deadline.client_ttl_ms == 12000);
    cold_boot(); // A pre-cut pending quick-weight and its permit are not persisted or replayed.
    gbs_recipe_follow_begin(ID, false); gbs_recipe_follow_tick(true);
    assert(!commands&&downloads==1&&!strcmp(phase,"machine_unavailable"));
    snapshot=(hub_cloud_snapshot_status_t){.has_cached_snapshot=true,.has_complete_bbw=true,.dose1=20,.dose2=40};
    gbs_recipe_follow_begin(ID, false); gbs_recipe_follow_tick(true);
    assert(commands==1&&downloads==2); // A new job and a new source snapshot are both required.
    saved_follow=0; cold_boot();
    gbs_recipe_follow_begin(ID, false); gbs_recipe_follow_tick(true); assert(!downloads&&!commands);
    reset(); brewing = true; gbs_recipe_follow_tick(true); assert(!commands && !downloads);
    reset(); interactive = true; gbs_recipe_follow_tick(true); assert(!commands && !downloads);
    interactive = false; now_us += 46000000; gbs_recipe_follow_tick(true); assert(!commands && !downloads);
    reset(); download_busy = true; gbs_recipe_follow_tick(true); assert(!commands && !downloads);
    download_busy = false; now_us += 36000000; gbs_recipe_follow_tick(true);
    assert(downloads == 1 && commands == 1 && captured.deadline.client_ttl_ms == 9000);
    reset(); gbs_recipe_follow_cancel(); gbs_recipe_follow_tick(true); assert(!commands && !downloads);
    reset(); cancel_during_download = true; gbs_recipe_follow_tick(true); assert(downloads == 1 && !commands);
    reset(); download_fail = true; gbs_recipe_follow_tick(true); gbs_recipe_follow_tick(true); assert(downloads == 1 && !commands);
    reset(); snapshot.is_ready = snapshot.has_cached_snapshot = false; gbs_recipe_follow_tick(true); assert(downloads == 1 && !commands);
    reset(); snapshot.is_ready = snapshot.has_complete_bbw = false; gbs_recipe_follow_tick(true); assert(downloads == 1 && commands == 1);
    // Idle display snapshots may be old; the guarded command must read current presets before writing.
    reset(); now_us = 600000000; snapshot.is_ready = false;
    gbs_recipe_follow_begin(ID, false); gbs_recipe_follow_tick(true);
    assert(downloads == 1 && commands == 1 && captured.grinder_recipe_generation &&
           captured.kind == HUB_COMMAND_QUICK_WEIGHT && captured.value.quick_weight.grams == 30);
    // Re-evaluate the same target at 4 s and 8 s without blocking or downloading the grinder log again.
    reset();gbs_recipe_follow_tick(true);
    completion_error=ESP_ERR_INVALID_RESPONSE;completion_result=(hub_control_result_t){.recipe_retryable=true};
    completed=true;gbs_recipe_follow_tick(true);
    now_us+=3999000;gbs_recipe_follow_tick(true);assert(commands==1&&downloads==1);
    now_us+=1000;gbs_recipe_follow_tick(true);assert(commands==2&&captured.value.quick_weight.grams==30);
    assert(captured.target.generation==7);
    gbs_recipe_follow_tick(true);now_us+=7999000;gbs_recipe_follow_tick(true);assert(commands==2);
    now_us+=1000;gbs_recipe_follow_tick(true);assert(commands==3&&downloads==1);
    gbs_recipe_follow_tick(true);now_us+=9000000;gbs_recipe_follow_tick(true);
    assert(commands==3&&!strcmp(phase,"failed"));
    for(unsigned stop=0;stop<5;++stop) {
        reset();gbs_recipe_follow_tick(true);completed=true;completion_error=ESP_ERR_INVALID_RESPONSE;
        completion_result=(hub_control_result_t){.recipe_retryable=true,.late_side_effect_risk=stop==4};
        gbs_recipe_follow_tick(true);
        if(stop==0)gbs_recipe_follow_cancel();
        if(stop==1)brewing=true;
        if(stop==2)now_us+=46000000;
        now_us+=4000000;gbs_recipe_follow_tick(stop!=3);
        brewing=false;gbs_recipe_follow_tick(true);assert(commands==1&&downloads==1);
    }
    reset();gbs_recipe_follow_tick(true);completed=true;completion_error=ESP_ERR_INVALID_RESPONSE;
    completion_result=(hub_control_result_t){.recipe_retryable=true};gbs_recipe_follow_tick(true);
    now_us+=4000000;gbs_recipe_follow_tick(true);completion_error=ESP_OK;
    completion_result=(hub_control_result_t){.ok=true};gbs_recipe_follow_tick(true);
    assert(commands==2&&downloads==1&&!strcmp(phase,"applied"));
    reset(); assert(hub_grinder_probe_recipe(ID)); gbs_recipe_follow_tick(false);
    assert(downloads == 1 && !commands && !strcmp(phase, "probe_matched"));
    reset(); gbs_recipe_follow_tick(true); completed = true; completion_error = ESP_FAIL;
    strcpy(completion_result.error_code, "unknownOutcome"); gbs_recipe_follow_tick(true);
    assert(!strcmp(phase, "unconfirmed")); gbs_recipe_follow_tick(true); assert(commands == 1);
    reset(); gbs_recipe_follow_tick(true); assert(gbs_recipe_follow_can_write());
    brewing = true; assert(!gbs_recipe_follow_can_write());
    brewing = false; gbs_recipe_follow_cancel(); assert(!gbs_recipe_follow_can_write());
    reset(); gbs_recipe_follow_tick(true); uint32_t old = captured.grinder_recipe_generation;
    assert(gbs_recipe_follow_generation_can_write(old));
    gbs_recipe_follow_begin(ID, false); assert(!gbs_recipe_follow_generation_can_write(old));
    reset(); assert(hub_grinder_probe_recipe(ID)); now_us += 16000000;
    cJSON *diagnostic = cJSON_CreateObject(); gbs_recipe_follow_diagnostics(diagnostic); cJSON_Delete(diagnostic);
    gbs_recipe_follow_tick(false); assert(!downloads && !commands && !strcmp(phase, "probe_failed"));
    reset(); has_scale = false; atomic_store(&enabled, false);
    gbs_recipe_follow_begin(ID, true); gbs_recipe_follow_tick(true);
    assert(downloads == 1 && !commands && !strcmp(phase, "target_ready"));
    double target = 0; assert(gbs_recipe_follow_target(ID, &target) && target == 30);
    assert(!gbs_recipe_follow_target("33333333-3333-4333-8333-333333333333", &target));
    gbs_recipe_follow_tick(true); assert(downloads == 1 && !commands);
    gbs_recipe_follow_begin(ID, true); assert(!gbs_recipe_follow_target(ID, &target));
    download_fail = true; gbs_recipe_follow_tick(true); assert(!gbs_recipe_follow_target(ID, &target));
    puts("recipe follow: exact job, preset reuse, one-shot, probe, cancellation, deadline, busy, offline and ambiguous outcomes passed");
    return 0;
}
