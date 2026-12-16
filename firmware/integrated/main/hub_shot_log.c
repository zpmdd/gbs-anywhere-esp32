// Integrated profiles. No second connection, scale client, cloud request or actuator.
#include "hub_shot_log.h"
#include "hub_shot_fields.h"
#include "hub_command_coordinator.h"
#include "hub_grinder.h"
#include "hub_grinder_standby.h"
#include "hub_config.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "os/os_mbuf.h"

#define LOG_CAPACITY 1024
#define SUBSCRIPTION_ATTEMPTS 3
#define PAGE_ROWS 24
typedef struct {
    uint32_t seq,epoch,job;
    int64_t ms;
    const char *kind;
    unsigned length,duration,mass;
    bool first,recipe;
    union { char payload[257]; shot_recent_t recent; };
} shot_row_t;
static EXT_RAM_BSS_ATTR shot_row_t rows[LOG_CAPACITY];
static portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
static unsigned total,dropped,job,job_serial,epoch,selection;
static uint16_t conn=BLE_HS_CONN_HANDLE_NONE,value,cccd;
static unsigned attempts,ticket;
static bool first;
static unsigned display_seq;
static bool display_reset;
static int last_rc;
enum phase { IDLE, FIND_VALUE, FIND_DESCRIPTOR, ENABLE, READY, FAILED };
static enum phase state;
static const char *const names[]={"offline","discovering","descriptor","subscribing","subscribed","unavailable"};
static const ble_uuid_t *counter_uuid=BLE_UUID128_DECLARE(
    0xab,0xab,0xa9,0x22,0x09,0x8e,0x4b,0xb0,0xa8,0x09,0x2b,0xe1,0x47,0x78,0x0b,0x0e);

static void select_locked(uint32_t generation)
{
    if (selection == generation) return;
    ++ticket;
    selection = generation;
    total = dropped = job = attempts = epoch = 0;
    display_reset = true;
    display_seq = 0;
    conn = BLE_HS_CONN_HANDLE_NONE;
    value = cccd = last_rc = 0;
    state = IDLE;
}

// The grinder Cloud baseline can arrive before BLE is in range.
void hub_shot_bind(uint32_t generation)
{
    if (!generation) return;
    portENTER_CRITICAL(&lock);
    select_locked(generation);
    portEXIT_CRITICAL(&lock);
}

// Lock spans at most one short copy. Both readers parse outside the lock.
static void append(shot_row_t *r)
{
    r->epoch=epoch;
    r->job=job;
    r->seq=++total;
    rows[(total-1)%LOG_CAPACITY]=*r;
}

void hub_shot_recent(const cJSON *reply, int64_t source_ms, bool ok)
{
    shot_row_t row = {.ms=esp_timer_get_time()/1000, .kind=ok ? "recent" : "recentError"};
    if (ok) row.recent = shot_recent_fields(reply, source_ms);
    portENTER_CRITICAL(&lock);
    if (selection) append(&row);
    portEXIT_CRITICAL(&lock);
}

static void marker(const char *kind,bool begin,bool end,uint32_t duration,uint32_t mass,bool recipe)
{
    shot_row_t r={.kind=kind,.ms=esp_timer_get_time()/1000,.duration=duration,.mass=mass,.recipe=recipe};
    portENTER_CRITICAL(&lock);
    if (begin) job=++job_serial;
    if (selection) append(&r);
    if (end) job=0;
    portEXIT_CRITICAL(&lock);
}

void hub_shot_job(void) { marker("job",true,false,0,0,false); }
void hub_shot_result(uint32_t ms,uint32_t mg,bool recipe) { marker("result",false,false,ms,mg,recipe); }
void hub_shot_job_end(bool ok) { marker(ok?"ack":"jobEnded",false,true,0,0,false); }

void hub_shot_disconnect(uint16_t handle)
{
    portENTER_CRITICAL(&lock);
    if (conn==handle) {
        state=IDLE;
        conn=BLE_HS_CONN_HANDLE_NONE;
        display_reset=true;
        display_seq=total;
        value=cccd=0;
        ++ticket;
    }
    portEXIT_CRITICAL(&lock);
}

void hub_shot_notify(uint16_t handle,uint16_t attr,struct os_mbuf *data)
{
    if (!data) return;
    shot_row_t r={.ms=esp_timer_get_time()/1000,.length=OS_MBUF_PKTLEN(data)};
    bool valid=r.length && r.length<sizeof(r.payload) && !os_mbuf_copydata(data,0,r.length,r.payload);
    portENTER_CRITICAL(&lock);
    if (conn==handle && value==attr && (state==ENABLE || state==READY)) {
        r.first=first;
        first=false;
        if (valid) append(&r);
        else dropped++;
    }
    portEXIT_CRITICAL(&lock);
}

// Callback context is a generation number. No reference to the caller's stack
// survives a timeout. A late response cannot complete the next operation.
static void fail_locked(int rc)
{
    state=FAILED;
    last_rc=rc;
    ++ticket;
}

static int found(uint16_t h,const struct ble_gatt_error *err,const struct ble_gatt_chr *chr,void *ctx)
{
    portENTER_CRITICAL(&lock);
    if ((uintptr_t)ctx==ticket && h==conn && state==FIND_VALUE) {
        if (!err->status && chr && (chr->properties & BLE_GATT_CHR_F_NOTIFY) &&
            !ble_uuid_cmp(&chr->uuid.u,counter_uuid)) value=chr->val_handle;
        else if (err->status==BLE_HS_EDONE && value && value<UINT16_MAX) state=FIND_DESCRIPTOR;
        else fail_locked(err->status ? err->status : BLE_HS_ENOTSUP);
    }
    portEXIT_CRITICAL(&lock);
    return 0;
}

static int descriptor(uint16_t h,const struct ble_gatt_error *err,uint16_t parent,
                      const struct ble_gatt_dsc *dsc,void *ctx)
{
    portENTER_CRITICAL(&lock);
    if ((uintptr_t)ctx==ticket && h==conn && state==FIND_DESCRIPTOR) {
        if (!err->status && dsc && parent==value && dsc->handle==value+1 &&
            ble_uuid_u16(&dsc->uuid.u)==0x2902) cccd=dsc->handle;
        else if (err->status==BLE_HS_EDONE && cccd) state=ENABLE;
        else fail_locked(err->status ? err->status : BLE_HS_ENOTSUP);
    }
    portEXIT_CRITICAL(&lock);
    return 0;
}

static int enabled(uint16_t h,const struct ble_gatt_error *err,struct ble_gatt_attr *attr,void *ctx)
{
    (void)attr;
    portENTER_CRITICAL(&lock);
    if ((uintptr_t)ctx==ticket && h==conn && state==ENABLE) {
        if (err->status) fail_locked(err->status);
        else state=READY;
    }
    portEXIT_CRITICAL(&lock);
    return 0;
}

static bool defer(void)
{
    return hub_command_interactive_pending() || hub_grinder_busy() || hub_grinder_standby_active();
}

// Called only by the routine BLE worker after a successful state read, with
// the normal operation mutex held. Failure never changes the read result.
void hub_shot_subscribe(uint16_t h,uint32_t generation,uint32_t machine)
{
    if (!generation || !machine || h==BLE_HS_CONN_HANDLE_NONE || defer()) return;
    portENTER_CRITICAL(&lock);
    select_locked(machine);
    if (epoch!=generation || conn!=h) {
        display_reset=true;
        display_seq=total;
        epoch=generation;
        conn=h;
        attempts=0;
        state=IDLE;
    }
    if (state==READY || attempts>=SUBSCRIPTION_ATTEMPTS) { portEXIT_CRITICAL(&lock); return; }
    bool narrow = ++attempts == 1;
    value=cccd=last_rc=0;
    first=true;
    state=FIND_VALUE;
    unsigned id=++ticket;
    portEXIT_CRITICAL(&lock);
    void *ctx=(void *)(uintptr_t)id;
    int64_t until=esp_timer_get_time()+5000000;
    enum phase sent=IDLE;
    int rc=0;
    while (true) {
        bool busy=defer();
        bool timeout=esp_timer_get_time()>=until;
        portENTER_CRITICAL(&lock);
        if (ticket!=id || state==READY) { portEXIT_CRITICAL(&lock); return; }
        if (rc || timeout || (busy && sent!=state)) {
            fail_locked(rc ? rc : (timeout ? BLE_HS_ETIMEOUT : BLE_HS_EBUSY));
            portEXIT_CRITICAL(&lock);
            return;
        }
        enum phase next=state;
        uint16_t v=value,d=cccd;
        portEXIT_CRITICAL(&lock);
        if (next==sent) { vTaskDelay(1); continue; }
        sent=next;
        if (next==FIND_VALUE)
            // Try the Mini R declaration observed at 33 first. Require a UUID
            // match and a verified CCCD on both the fast path and full retries.
            rc=ble_gattc_disc_chrs_by_uuid(h,narrow ? 33 : 1,narrow ? 34 : 0xffff,counter_uuid,found,ctx);
        else if (next==FIND_DESCRIPTOR)
            // Only the adjacent, verified descriptor from the Mini R profile.
            rc=ble_gattc_disc_all_dscs(h,v,v+1,descriptor,ctx);
        else if (next==ENABLE && d && d==v+1) {
            static const uint8_t on[]={1,0};
            rc=ble_gattc_write_flat(h,d,on,sizeof(on),enabled,ctx);
        } else rc=BLE_HS_EINVAL;
    }
}

gbs_shot_subscription_t hub_shot_subscription(void)
{
    portENTER_CRITICAL(&lock);
    enum phase phase = state;
    unsigned tries = attempts;
    portEXIT_CRITICAL(&lock);
    if (phase == READY) return SHOT_SUB_READY;
    if (phase == FAILED && tries >= SUBSCRIPTION_ATTEMPTS) return SHOT_SUB_FAILED;
    return SHOT_SUB_PENDING;
}

bool hub_shot_next(gbs_shot_event_t *event)
{
    // Bound work per paint even after a long panel sleep. Never replay a subscription baseline.
    for (int i = 0; i < 4; i++) {
        portENTER_CRITICAL(&lock);
        if (total - display_seq > LOG_CAPACITY) {
            display_reset = true;
            display_seq = total;
        }
        if (display_reset) {
            display_reset = false;
            portEXIT_CRITICAL(&lock);
            *event = (gbs_shot_event_t){.kind = SHOT_RESET};
            return true;
        }
        if (display_seq == total) { portEXIT_CRITICAL(&lock); return false; }
        shot_row_t row = rows[display_seq++ % LOG_CAPACITY];
        portEXIT_CRITICAL(&lock);
        if (!row.kind && !row.first && shot_display_event(event, row.payload, row.ms)) {
            event->job = row.job;
            return true;
        }
    }
    return false;
}

char *hub_shot_page(unsigned after)
{
    hub_machine_selection_identity_t current;
    if (hub_config_get_machine_selection_identity(&current)!=ESP_OK) return NULL;
    portENTER_CRITICAL(&lock);
    unsigned last=total,loss=dropped,link=epoch,tries=attempts,owner=selection;
    enum phase s=state;
    int rc=last_rc;
    portEXIT_CRITICAL(&lock);
    if (owner && current.generation!=owner) return NULL;
    unsigned oldest=last>LOG_CAPACITY ? last-LOG_CAPACITY+1 : 1;
    cJSON *root=cJSON_CreateObject();
    if (!root) return NULL;
    cJSON *list=cJSON_AddArrayToObject(root,"records");
    if (!list || !cJSON_AddNumberToObject(root,"nowMs",esp_timer_get_time()/1000) ||
        !cJSON_AddNumberToObject(root,"oldest",oldest) || !cJSON_AddNumberToObject(root,"last",last) ||
        !cJSON_AddNumberToObject(root,"dropped",loss) || !cJSON_AddNumberToObject(root,"link",link) ||
        !cJSON_AddStringToObject(root,"state",names[s]) || !cJSON_AddNumberToObject(root,"rc",rc) ||
        !cJSON_AddNumberToObject(root,"attempts",tries)) goto failed;
    unsigned seq=after<oldest ? oldest : after+1;
    for (unsigned i=0;seq<=last && i<PAGE_ROWS;seq++,i++) {
        portENTER_CRITICAL(&lock);
        shot_row_t row=rows[(seq-1)%LOG_CAPACITY];
        bool ok=selection==owner && row.seq==seq;
        portEXIT_CRITICAL(&lock);
        if (!ok) goto failed;
        cJSON *r=cJSON_CreateObject();
        if (!r || !cJSON_AddItemToArray(list,r)) { cJSON_Delete(r); goto failed; }
        const char *kind=row.kind;
        if (!kind) {
            cJSON *fields=cJSON_AddObjectToObject(r,"fields");
            if (!fields || !cJSON_AddNumberToObject(r,"bytes",row.length)) goto failed;
            kind=shot_fields(fields,row.payload,row.first);
        } else if (!strcmp(kind,"recent")) {
            const shot_recent_t *sample = &row.recent;
            if (!cJSON_AddNumberToObject(r, "sourceMs", sample->time_ms) ||
                (sample->valid >= 0 && !cJSON_AddBoolToObject(r, "valid", sample->valid)) ||
                (isfinite(sample->seconds) && !cJSON_AddNumberToObject(r, "extractionSeconds", sample->seconds)) ||
                (isfinite(sample->dose) && !cJSON_AddNumberToObject(r, "doseValue", sample->dose)) ||
                (isfinite(sample->numerator) && !cJSON_AddNumberToObject(r, "doseValueNumerator", sample->numerator)))
                goto failed;
        } else if (!strcmp(kind,"result")) {
            if (!cJSON_AddNumberToObject(r,"durationMs",row.duration) ||
                !cJSON_AddNumberToObject(r,row.recipe?"recipeMg":"finalMg",row.mass)) goto failed;
        }
        if (!cJSON_AddNumberToObject(r,"seq",row.seq) || !cJSON_AddNumberToObject(r,"ms",row.ms) ||
            !cJSON_AddNumberToObject(r,"link",row.epoch) || !cJSON_AddNumberToObject(r,"job",row.job) ||
            !cJSON_AddStringToObject(r,"kind",kind)) goto failed;
    }
    char *body=cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return body;
failed:
    cJSON_Delete(root);
    return NULL;
}
