#include "../main/pairing_client.c"
#include <assert.h>

gbs_config_t gbs_config;
static int64_t clock_ms;
static bool online=true, maintenance, fail_commit, stored, timeout_reply, missing_id;
static unsigned requests;
static unsigned char durable[sizeof(saved)], staged[sizeof(saved)];
static bool legacy;
bool hub_config_has_cloud_credentials(void) { return legacy; }
int64_t esp_timer_get_time(void) { return clock_ms*1000; }
bool hub_wifi_station_has_ip(void) { return online; }
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (void*)1; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t m, TickType_t t) { (void)m;(void)t; return pdTRUE; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t m) { (void)m; return pdTRUE; }
static hub_features_t feature_blob; static bool have_features;
esp_err_t nvs_open(const char *name,nvs_open_mode_t mode,nvs_handle_t *out) { (void)mode; *out=!strcmp(name,"gbs_cfg")?1:2; return ESP_OK; }
void nvs_close(nvs_handle_t n) { (void)n; }
esp_err_t nvs_get_blob(nvs_handle_t n,const char *key,void *out,size_t *size) {
    if(n==1) { assert(!strcmp(key,"pair_v1")); if(!stored)return ESP_ERR_NVS_NOT_FOUND;assert(*size==sizeof(durable));memcpy(out,durable,*size); }
    else { assert(!strcmp(key,"features_v1"));if(!have_features)return ESP_ERR_NVS_NOT_FOUND;assert(*size==sizeof(feature_blob));memcpy(out,&feature_blob,*size); }
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t n,const char *key,const void *data,size_t size) {
    if(n==1){assert(!strcmp(key,"pair_v1")&&size==sizeof(staged));memcpy(staged,data,size);}
    else { assert(!strcmp(key,"features_v1")&&size==sizeof(feature_blob));memcpy(&feature_blob,data,size);have_features=true; }
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t n) { if(fail_commit)return ESP_FAIL;if(n==1){memcpy(durable,staged,sizeof(durable));stored=true;}return ESP_OK; }
bool hub_grinder_begin_pairing_configuration(void) { if(maintenance)return false; maintenance=true; return true; }
void hub_grinder_end_maintenance(void) { assert(maintenance);maintenance=false; }
esp_err_t hub_config_get_machine_selection(hub_machine_selection_t *out) { strcpy(out->serial_number,"SYNTHETIC");return ESP_OK; }
esp_err_t hub_config_get_machine_selection_identity(hub_machine_selection_identity_t *out) { strcpy(out->serial_number,"SYNTHETIC");out->generation=1;return ESP_OK; }
void gbs_uuid(char out[37]) { strcpy(out,"11111111-1111-4111-8111-111111111111"); }
esp_err_t gbs_save_config(const gbs_config_t *config) { (void)config;return ESP_OK; }
esp_err_t gbs_grinder_enroll_certificate(const char *host,char *pem,size_t size) { assert(!strcmp(host,"192.0.2.1"));snprintf(pem,size,"synthetic certificate");return ESP_OK; }
esp_err_t gbs_grinder_check_certificate(const char *host,const char *pem) { (void)host;(void)pem;return ESP_OK; }
esp_err_t gbs_grinder_pair_request(gbs_pair_operation_t op,uint32_t application_id,uint32_t pairing_id,int *http,cJSON **reply) {
    ++requests;assert(!gbs_pair_client_ready());
    if(op==GBS_PAIR_CHECK)assert(stored&&((const typeof(saved)*)durable)->record.protected_wait);
    if(timeout_reply){*http=0;*reply=NULL;return ESP_ERR_TIMEOUT;}
    *http=200;
    if(op==GBS_PAIR_APPLY)*reply=cJSON_Parse("{\"status\":\"Ok\",\"applicationId\":7,\"pairingCode\":1234}");
    else if(op==GBS_PAIR_CHECK){assert(application_id==7);*reply=cJSON_Parse(missing_id?"{\"status\":\"Ok\",\"accepted\":true}":"{\"status\":\"Ok\",\"accepted\":true,\"pairingId\":42}");}
    else {assert(op==GBS_PAIR_VERIFY&&pairing_id==42);*reply=cJSON_Parse("{\"status\":\"Ok\",\"brewJobs\":[]}");}
    return ESP_OK;
}
static esp_err_t action(const char *json) { cJSON *j=cJSON_Parse(json);esp_err_t err=gbs_pair_client_action(j);cJSON_Delete(j);return err; }
int main(void) {
    assert(hub_features_init()==ESP_OK&&!hub_features_scale_enabled()&&!hub_features_grinder_enabled());
    hub_features_t f={.version=1,.grinder_enabled=1,.feedback_mode=HUB_FEEDBACK_TIME};
    assert(hub_features_save(&f)==ESP_OK&&hub_features_grinder_enabled());
    f.feedback_mode=HUB_FEEDBACK_MEASURED;assert(hub_features_save(&f)==ESP_ERR_INVALID_ARG);
    assert(hub_features_feedback_mode()==HUB_FEEDBACK_TIME);
    assert(gbs_pair_client_init(false)==ESP_OK);gbs_pair_client_tick();assert(!requests);
    assert(gbs_pair_client_setup("127.0.0.1")==ESP_ERR_INVALID_ARG);
    assert(gbs_pair_client_setup("192.0.2.1")==ESP_OK);
    gbs_pair_client_tick();assert(requests==1&&stored&&!gbs_pair_client_ready());
    assert(action("{\"action\":\"accepted\",\"applicationId\":8,\"pairingCode\":1234}")!=ESP_OK);
    assert(action("{\"action\":\"accepted\",\"applicationId\":7,\"pairingCode\":1234}")==ESP_OK);
    clock_ms=29999;gbs_pair_client_tick();assert(requests==1);
    assert(gbs_pair_client_setup("192.0.2.2")==ESP_ERR_INVALID_STATE);
    // Reboot during the protected wait preserves identity and restarts the conservative quiet interval.
    clock_ms=0;assert(gbs_pair_client_init(true)==ESP_OK);clock_ms=179999;gbs_pair_client_tick();assert(requests==1);
    timeout_reply=true;clock_ms=180000;gbs_pair_client_tick();assert(requests==2&&!gbs_pair_client_ready());
    clock_ms=359999;gbs_pair_client_tick();assert(requests==2);
    timeout_reply=false;missing_id=true;clock_ms=360000;gbs_pair_client_tick();assert(requests==3);
    assert(action("{\"action\":\"pairing_id\",\"pairingId\":42}")==ESP_OK);
    gbs_pair_client_tick();assert(requests==4&&gbs_pair_client_ready()&&gbs_config.pairing_id==42);
    assert(gbs_pair_client_init(true)==ESP_OK&&gbs_pair_client_ready());gbs_pair_client_tick();assert(requests==4);
    gbs_pair_client_refused();assert(!gbs_pair_client_ready()&&gbs_config.pairing_id==42);
    assert(action("{\"action\":\"restarted\",\"noPairingId\":true}")==ESP_OK);
    gbs_pair_client_tick();assert(requests==5);
    fail_commit=true;assert(action("{\"action\":\"accepted\",\"applicationId\":7,\"pairingCode\":1234}")!=ESP_OK);
    clock_ms+=1000000;gbs_pair_client_tick();assert(requests==5&&!gbs_pair_client_ready());
    fail_commit=false;have_features=false;legacy=true;
    assert(hub_features_init()==ESP_OK&&hub_features_scale_enabled()&&hub_features_feedback_mode()==HUB_FEEDBACK_MEASURED);
    feature_blob.version=99;assert(hub_features_init()==ESP_ERR_INVALID_STATE&&!hub_features_grinder_enabled());
    puts("Pairing adapter: persisted waits, one request, restart, timeout silence, missing ID recovery, failed save and feature migration passed");
}
