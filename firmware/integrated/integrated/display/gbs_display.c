#include "gbs_display.h"
#ifdef HUB_AMOLED_175
#include "gbs_round.h"
#endif
#include "gbs_ui.h"
#include "hub_shot_log.h"
#include "gbs_hub_client.h"
#include "gbs_smart_steam.h"
#include "hub_onboarding.h"
#include "hub_grinder_standby.h"
#ifdef HUB_EQUIPMENT_SCENE
#include "gbs_scene.h"
#include "hub_touchscreen.h"
#include "hub_wifi.h"
#ifdef HUB_MOSAICO
#include "esp_sleep.h"
#endif
#endif
#include "driver/gpio.h"
#ifdef HUB_AMOLED_216
#include "gbs_board_amoled216.h"
#include "gbs_device_policy.h"
#else
#include "driver/i2c.h"
#endif
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_touch_cst816s.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include <string.h>
#include <stdatomic.h>
#include <stdio.h>
#include <inttypes.h>
#include <limits.h>

#ifdef HUB_AMOLED_216
// One larger tile reduces repeated drawing within the same 7680-byte DMA budget.
enum { WIDTH=GBS_DISPLAY_WIDTH, HEIGHT=GBS_DISPLAY_HEIGHT, ROWS=8 };
#else
enum { WIDTH=GBS_DISPLAY_WIDTH, HEIGHT=GBS_DISPLAY_HEIGHT, ROWS=12 };
#endif
static const char *TAG="gbs_display";
static gbs_display_state_fn read_state;
static gbs_display_mode_fn request_mode;
static esp_lcd_panel_handle_t panel;
#ifndef HUB_AMOLED_216
static esp_lcd_panel_io_handle_t lcd_io, touch_io;
#endif
static esp_lcd_touch_handle_t touch;
static lv_disp_drv_t display;
// Reserve DMA buffers before networking fragments internal RAM.
#ifdef HUB_AMOLED_175
_Static_assert(WIDTH==(int)GBS_ROUND_SIZE && HEIGHT==WIDTH && sizeof(lv_color_t)==2,"round RGB565 tiles");
static DMA_ATTR uint16_t rotated[WIDTH*ROWS];
#endif
static DMA_ATTR lv_color_t buffer1[WIDTH*ROWS];
#if !defined(HUB_AMOLED_216) || defined(HUB_MOSAICO)
static DMA_ATTR lv_color_t buffer2[WIDTH*ROWS];
#endif
static char *snapshot;
static unsigned backlight;
#ifdef HUB_MOSAICO
static atomic_uint actual_brightness;
static atomic_bool automatic_rotation;
static atomic_uint physical_orientation, panel_wake_restores;
#endif
static atomic_uint variable_weight=40;
static int64_t last_input;
static bool manual_sleep;
static lv_indev_t *pointer_input;
#ifdef HUB_AMOLED_216
static bool touch_down;
static gbs_touch_policy_t touch_policy;

static atomic_int touch_last_error;
static atomic_bool physical_touch_down;
static atomic_uint touch_idle_reports;
#else
static bool wake_gesture;
#endif
static atomic_uint touch_presses, current_page, stack_free, rendered_at;
static atomic_uint touch_raw, touch_position, touch_errors;
static atomic_uint loop_max_gap, touch_max_gap;
static atomic_int startup_error=ESP_ERR_INVALID_STATE;
static uint16_t *frame;
static SemaphoreHandle_t frame_mutex;
static StackType_t display_stack[8192 / sizeof(StackType_t)];
static StaticTask_t display_task_storage;

enum { PERF_LVGL, PERF_FLUSH, PERF_TOUCH, PERF_SNAPSHOT, PERF_MODEL, PERF_COUNT };
typedef struct { unsigned last_us, max_us; } display_timing_t;
typedef struct {
    display_timing_t timing[PERF_COUNT];
    uint64_t flush_total_us;
    unsigned flush_count;
#ifdef HUB_EQUIPMENT_SCENE
    unsigned frames,intervals,longest_us,over_45ms,draw_max_us,transfer_errors;
    uint64_t motion_us;
#endif
} display_performance_t;
static display_performance_t performance;
static portMUX_TYPE performance_lock=portMUX_INITIALIZER_UNLOCKED;

#ifdef HUB_EQUIPMENT_SCENE
/* Timestamp the last DMA completion, not the first tile submission.
 * Skip programmed holds and transitions between independent animations. */
static atomic_uint pending_motion,completed_motion_us;
static bool drawing_motion,segment_start;
static esp_timer_handle_t frame_timer;
static StaticSemaphore_t frame_signal_storage;
static SemaphoreHandle_t frame_signal;
static void frame_due(void *arg) { xSemaphoreGive((SemaphoreHandle_t)arg); }

/* A 10 ms RTOS tick otherwise adds a full tick when a frame finishes just
 * before the 33.3 ms deadline. Keep the normal input cadence between frames.
 * Do not consume the task notifications used by the physical wake button. */
static void pace_motion(int64_t loop_ms)
{
    int64_t wait=(loop_ms+gbs_scene_wait_ms())*1000-esp_timer_get_time();
    if(wait<=0 && drawing_motion) { taskYIELD(); return; }
    if(frame_timer && wait>0 && wait<=11000) {
        xSemaphoreTake(frame_signal,0);
        if(esp_timer_start_once(frame_timer,(uint64_t)wait)==ESP_OK) {
            xSemaphoreTake(frame_signal,pdMS_TO_TICKS(20));
            return;
        }
    }
    vTaskDelay(1);
}

static void motion_stats(void)
{
    static uint32_t last;
    unsigned done=atomic_exchange(&completed_motion_us,0);
    if(!done) return;
    portENTER_CRITICAL(&performance_lock);
    ++performance.frames;
    if(last && !segment_start) {
        unsigned delta=done-last;
        ++performance.intervals;
        performance.motion_us+=delta;
        if(delta>performance.longest_us) performance.longest_us=delta;
        if(delta>45000) ++performance.over_45ms;
    }
    portEXIT_CRITICAL(&performance_lock);
    last=done;
}
#endif

static void record_performance(unsigned kind,int64_t elapsed_us)
{
    unsigned elapsed=elapsed_us>UINT_MAX?UINT_MAX:(unsigned)elapsed_us;
    portENTER_CRITICAL(&performance_lock);
    performance.timing[kind].last_us=elapsed;
    if(elapsed>performance.timing[kind].max_us) performance.timing[kind].max_us=elapsed;
    if(kind==PERF_FLUSH) {
        ++performance.flush_count;
        performance.flush_total_us+=(uint64_t)elapsed_us;
    }
    portEXIT_CRITICAL(&performance_lock);
}

bool gbs_display_copy_frame(void *buffer,size_t size)
{
    if(!buffer||size!=GBS_DISPLAY_FRAME_BYTES||!frame||!atomic_load(&rendered_at)||
       xSemaphoreTake(frame_mutex,pdMS_TO_TICKS(30))!=pdTRUE) return false;
    memcpy(buffer,frame,size);
    xSemaphoreGive(frame_mutex);
    return true;
}

bool gbs_display_diagnostics_json(char *buffer,size_t size)
{
    unsigned raw=atomic_load(&touch_raw),position=atomic_load(&touch_position);
    display_performance_t perf;
    portENTER_CRITICAL(&performance_lock); perf=performance; portEXIT_CRITICAL(&performance_lock);
#ifdef HUB_AMOLED_216
    char board[1280]="";
    gbs_audio_diagnostics_t audio=gbs_board_amoled216_audio_diagnostics();
    float xyz[3]={0};
    bool imu_valid=gbs_board_amoled216_acceleration(xyz);
    gbs_pmu_diagnostics_t pmu={0};
    (void)gbs_board_amoled216_pmu_diagnostics(&pmu);
    int board_count=snprintf(board,sizeof(board),",\"lastTouchError\":\"%s\",\"touchIrqLevel\":%d,\"touchPhysicalDown\":%s,\"touchIdleReports\":%u,\"imuValid\":%s,\"imuXMilliG\":%d,\"imuYMilliG\":%d,\"imuZMilliG\":%d,"
        "\"pmuRaw00\":%u,\"pmuRaw01\":%u,\"pmuValid\":%s,\"pmuChargingKnown\":%s,\"pmuCharging\":%s,\"pmuPercentKnown\":%s,\"pmuPercent\":%u,\"pmuObservedMs\":%" PRId64 ",\"audioSuccessPlayed\":%u,\"audioFailurePlayed\":%u,\"audioNoticePlayed\":%u,\"audioOutputErrors\":%u,\"audioVolumePercent\":%u,\"variableWeightGrams\":%u",
        esp_err_to_name(atomic_load(&touch_last_error)),!gbs_board_amoled216_touch_active(),
        atomic_load(&physical_touch_down)?"true":"false",atomic_load(&touch_idle_reports),imu_valid?"true":"false",
        (int)(xyz[0]*1000),(int)(xyz[1]*1000),(int)(xyz[2]*1000),
        (unsigned)pmu.raw00,(unsigned)pmu.raw01,pmu.decoded.valid?"true":"false",
        pmu.decoded.charging_known?"true":"false",pmu.decoded.charging?"true":"false",
        pmu.decoded.battery_percent_known?"true":"false",pmu.decoded.battery_percent,pmu.decoded.observed_ms,
        audio.success,audio.failure,audio.notice,audio.errors,audio.volume_percent,atomic_load(&variable_weight));
    if (board_count<0 || (size_t)board_count>=sizeof(board)) return false;
#ifdef HUB_MOSAICO
    static const char *const usb_sides[]={"right","bottom","left","top"};
    int extra=snprintf(board+board_count,sizeof(board)-(size_t)board_count,
        ",\"gaugeValid\":%s,\"batteryVoltageMv\":%u,\"batteryCurrentMa\":%d,"
        "\"batteryAverageCurrentMa\":%d,\"batteryRemainingMah\":%u,\"batteryFullMah\":%u,"
        "\"batteryDesignMah\":%u,\"gaugeOperation\":%u,\"batteryProfileReady\":%s,"
        "\"batteryProfileAttempts\":%u,\"wakeCauses\":%lu,\"followGrinder\":%s,\"grinderStandby\":%s,"
        "\"panelOff\":%s,\"brightnessPercent\":%u,\"wifiModemSleep\":%s,"
        "\"rotationAuto\":%s,\"rotationUsbSide\":\"%s\",\"panelWakeRestores\":%u,"
        "\"motion\":{\"frames\":%u,\"intervals\":%u,\"us\":%" PRIu64 ",\"maxUs\":%u,\"over45ms\":%u,\"drawMaxUs\":%u,\"errors\":%u}",
        pmu.gauge_valid?"true":"false",pmu.voltage_mv,pmu.current_ma,pmu.average_current_ma,
        pmu.remaining_mah,pmu.full_mah,pmu.design_mah,pmu.operation,
        pmu.profile_ready?"true":"false",pmu.profile_attempts,
        (unsigned long)esp_sleep_get_wakeup_causes(),hub_grinder_follow_enabled()?"true":"false",
        hub_grinder_standby_active()?"true":"false",gbs_board_mosaico_panel_is_off()?"true":"false",
        atomic_load(&actual_brightness),hub_wifi_modem_sleep()?"true":"false",
        atomic_load(&automatic_rotation)?"true":"false",usb_sides[atomic_load(&physical_orientation)],
        atomic_load(&panel_wake_restores),
        perf.frames,perf.intervals,perf.motion_us,perf.longest_us,perf.over_45ms,perf.draw_max_us,perf.transfer_errors);
    if(extra<0 || (size_t)extra>=sizeof(board)-(size_t)board_count) return false;
#endif
#else
    char board[416]="";
    int board_count=0;
#endif
#if defined(HUB_EQUIPMENT_SCENE) && !defined(HUB_MOSAICO)
    int extra=snprintf(board+board_count,sizeof(board)-(size_t)board_count,
        ",\"followGrinder\":%s,\"grinderStandby\":%s,\"wifiModemSleep\":%s,"
        "\"motion\":{\"frames\":%u,\"intervals\":%u,\"us\":%" PRIu64 ",\"maxUs\":%u,\"over45ms\":%u,\"drawMaxUs\":%u,\"errors\":%u}",
        hub_grinder_follow_enabled()?"true":"false",hub_grinder_standby_active()?"true":"false",
        hub_wifi_modem_sleep()?"true":"false",perf.frames,perf.intervals,perf.motion_us,
        perf.longest_us,perf.over_45ms,perf.draw_max_us,perf.transfer_errors);
    if(extra<0 || (size_t)extra>=sizeof(board)-(size_t)board_count) return false;
#endif
    int count=snprintf(buffer,size,"{\"ready\":%s,\"width\":%u,\"height\":%u,\"page\":%u,\"touchPresses\":%u,\"stackFreeBytes\":%u,\"renderedAtMs\":%u,\"dataTaskReady\":%s,\"startupError\":\"%s\",\"touchRawX\":%u,\"touchRawY\":%u,\"touchX\":%u,\"touchY\":%u,\"touchReadErrors\":%u,\"loopMaxGapMs\":%u,\"touchMaxGapMs\":%u,"
        "\"lvglLastUs\":%u,\"lvglMaxUs\":%u,\"flushLastUs\":%u,\"flushMaxUs\":%u,\"flushCount\":%u,\"flushTotalUs\":%" PRIu64 ","
        "\"touchReadLastUs\":%u,\"touchReadMaxUs\":%u,\"snapshotReadLastUs\":%u,\"snapshotReadMaxUs\":%u,\"uiModelLastUs\":%u,\"uiModelMaxUs\":%u%s}",
        atomic_load(&rendered_at)?"true":"false",(unsigned)WIDTH,(unsigned)HEIGHT,atomic_load(&current_page),atomic_load(&touch_presses),
        atomic_load(&stack_free),atomic_load(&rendered_at),gbs_hub_running()?"true":"false",
        esp_err_to_name(atomic_load(&startup_error)),raw>>16,raw&65535,position>>16,position&65535,atomic_load(&touch_errors),
        atomic_load(&loop_max_gap),atomic_load(&touch_max_gap),
        perf.timing[PERF_LVGL].last_us,perf.timing[PERF_LVGL].max_us,
        perf.timing[PERF_FLUSH].last_us,perf.timing[PERF_FLUSH].max_us,perf.flush_count,perf.flush_total_us,
        perf.timing[PERF_TOUCH].last_us,perf.timing[PERF_TOUCH].max_us,
        perf.timing[PERF_SNAPSHOT].last_us,perf.timing[PERF_SNAPSHOT].max_us,
        perf.timing[PERF_MODEL].last_us,perf.timing[PERF_MODEL].max_us,board);
    return count>=0&&(size_t)count<size;
}

static bool flushed(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *event, void *context)
{
    (void)io; (void)event; (void)context;
#ifdef HUB_EQUIPMENT_SCENE
    if(atomic_load(&pending_motion)) {
        atomic_store(&completed_motion_us,(unsigned)esp_timer_get_time());
        atomic_store(&pending_motion,0);
    }
#endif
    lv_disp_flush_ready(&display); return false;
}

static void flush(lv_disp_drv_t *driver, const lv_area_t *area, lv_color_t *colors)
{
    int64_t started=esp_timer_get_time();
    xSemaphoreTake(frame_mutex,portMAX_DELAY);
    for(int y=area->y1;y<=area->y2;++y)
        memcpy(frame+y*WIDTH+area->x1,colors+(y-area->y1)*(area->x2-area->x1+1),(area->x2-area->x1+1)*sizeof(lv_color_t));
    xSemaphoreGive(frame_mutex);
#ifndef HUB_LCD4B
    size_t count=(area->x2-area->x1+1)*(area->y2-area->y1+1);
    for(size_t i=0;i<count;++i) colors[i].full=(colors[i].full>>8)|(colors[i].full<<8);
#endif
#ifdef HUB_EQUIPMENT_SCENE
    if(drawing_motion && lv_disp_flush_is_last(driver)) atomic_store(&pending_motion,1);
#endif
#ifdef HUB_AMOLED_175
    gbs_orientation_t orientation=gbs_board_amoled216_orientation();
    gbs_round_tile_t tile={area->x1,area->y1,area->x2-area->x1+1,area->y2-area->y1+1};
    tile=gbs_round_rotate(tile,orientation,(const uint16_t *)colors,rotated);
    const void *pixels=orientation==GBS_ORIENTATION_USB_RIGHT?(void *)colors:(void *)rotated;
    esp_err_t err=esp_lcd_panel_draw_bitmap(panel,tile.x,tile.y,tile.x+tile.w,tile.y+tile.h,pixels);
#else
    esp_err_t err=esp_lcd_panel_draw_bitmap(panel,area->x1,area->y1,area->x2+1,area->y2+1,colors);
#endif
    if(err!=ESP_OK) {
#ifdef HUB_EQUIPMENT_SCENE
        atomic_store(&pending_motion,0);
        portENTER_CRITICAL(&performance_lock);
        ++performance.transfer_errors;
        portEXIT_CRITICAL(&performance_lock);
#endif
        ESP_LOGW(TAG,"LCD transfer failed: %s",esp_err_to_name(err));
        lv_disp_flush_ready(driver);
    }
#ifdef HUB_LCD4B
    // RGB draw_bitmap copies this tile into the PSRAM framebuffer synchronously.
    else lv_disp_flush_ready(driver);
#endif
    record_performance(PERF_FLUSH,esp_timer_get_time()-started);
}

static bool map_touch(uint16_t x,uint16_t y,lv_point_t *point)
{
    if(x>=WIDTH||y>=HEIGHT) return false;
#ifdef HUB_AMOLED_216
    uint16_t sx,sy;
    if(!gbs_device_map_touch(gbs_board_amoled216_orientation(),x,y,&sx,&sy)) return false;
    point->x=sx; point->y=sy;
#else
    // USB-C on the right: the touch sensor must follow the panel's 180-degree orientation.
    point->x=WIDTH-1-x; point->y=HEIGHT-1-y;
#endif
    return true;
}

static void read_touch(lv_indev_drv_t *driver, lv_indev_data_t *data)
{
    int64_t started=esp_timer_get_time();
    static unsigned last_poll;
    unsigned now_ms = (unsigned)(esp_timer_get_time() / 1000);
    if (last_poll && now_ms - last_poll > atomic_load(&touch_max_gap)) atomic_store(&touch_max_gap, now_ms - last_poll);
    last_poll = now_ms;
    (void)driver;
    esp_lcd_touch_point_data_t point={0}; uint8_t count=0;
    static lv_point_t position;
    esp_err_t err=esp_lcd_touch_read_data(touch);
    bool no_new_report=false;
#ifdef HUB_MOSAICO
    /* A CST9220 ACK-only frame leaves the driver's previous contacts cached. */
    no_new_report=err==ESP_ERR_NOT_FINISHED;
#endif
#ifdef HUB_AMOLED_216
    bool idle=gbs_device_touch_idle(&touch_policy,no_new_report || err==ESP_ERR_INVALID_RESPONSE,
                                    !gbs_board_amoled216_touch_active());
    if(idle) {
        /* CST9220 may have no report before its first touch. Do not consume
         * cached coordinates or manufacture release of a held gesture. */
        atomic_fetch_add(&touch_idle_reports,1);
        err=ESP_OK;
    } else
#endif
    if(err==ESP_OK) err=esp_lcd_touch_get_data(touch,&point,&count,1);
    if(err!=ESP_OK && !no_new_report) atomic_fetch_add(&touch_errors,1);
    bool down=err==ESP_OK&&count&&map_touch(point.x,point.y,&position);
#ifdef HUB_AMOLED_216
    bool trusted=err==ESP_OK && (!count || down);
    esp_err_t sample_error=no_new_report?ESP_OK:err;
    if(err==ESP_OK && !trusted) {
        sample_error=ESP_ERR_INVALID_RESPONSE;
        atomic_fetch_add(&touch_errors,1);
    }
    atomic_store(&touch_last_error,sample_error);
    bool may_wake=!touch_policy.wake_gesture && !touch_policy.inhibited;
    gbs_device_touch_update(&touch_policy,trusted,down,position.x,position.y,manual_sleep || backlight<gbs_ui_brightness());
    down=touch_policy.physical_down;
    atomic_store(&physical_touch_down,down);
    touch_down=down || !trusted;
    position.x=touch_policy.x; position.y=touch_policy.y;
#endif
    if(down && err==ESP_OK) {
        atomic_store(&touch_raw,((unsigned)point.x<<16)|point.y);
        atomic_store(&touch_position,((unsigned)position.x<<16)|position.y);
    }
    static bool previous_down;
    if(down&&!previous_down) {
        atomic_fetch_add(&touch_presses,1);
#ifdef HUB_AMOLED_216
        if(may_wake) manual_sleep=false;
#endif
    }
    previous_down=down;
#ifdef HUB_AMOLED_216
    bool visible=touch_policy.visible_down;
#else
    bool visible=gbs_ui_touch(down,backlight<gbs_ui_brightness(),&wake_gesture);
#endif
    if(down) last_input=esp_timer_get_time()/1000;
    data->point=position;
    data->state=visible?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;
    record_performance(PERF_TOUCH,esp_timer_get_time()-started);
}

static bool submit(gbs_ui_action_t action,double value,uint32_t request_id,const gbs_ui_machine_t *expected,void *context)
{
    (void)context;
    if(action==GBS_ACTION_MODE) return request_mode(value!=0);
    if(action==GBS_ACTION_SETUP) { hub_onboarding_open(); return true; }
    if(action==GBS_ACTION_SMART_STEAM) return (value==0||value==1)&&gbs_smart_steam_enable(value!=0)==ESP_OK;
    const char *key=NULL;
    if(action==GBS_ACTION_BRIGHTNESS) key="brightness";
    else if(action==GBS_ACTION_DIM) key="dim";
#ifdef HUB_EQUIPMENT_SCENE
    else if(action==GBS_ACTION_GRINDER_FOLLOW && (value==0 || value==1)) key="follow_grinder";
#endif
#ifdef HUB_AMOLED_216
    else if(action==GBS_ACTION_ROTATION_AUTO) key="rotate_auto";
    else if(action==GBS_ACTION_SOUND) {
        if(!(value>=0 && value<=100) || value!=(unsigned)value) return false;
        key="volume";
    }
#endif
    else if(action==GBS_ACTION_WEIGHT_PRESET) {
        if(!gbs_ui_variable_weight_valid(value)) return false;
        key="weight_preset";
    }
    if(!key) return gbs_hub_submit(action,value,request_id,expected);
    nvs_handle_t nvs;
    esp_err_t err=nvs_open("gbs_display",NVS_READWRITE,&nvs);
    if(err!=ESP_OK) return false;
    uint8_t stored;
    if(nvs_get_u8(nvs,key,&stored)==ESP_OK && stored==(uint8_t)value) {
#ifdef HUB_EQUIPMENT_SCENE
        if(action==GBS_ACTION_GRINDER_FOLLOW) hub_grinder_follow_enable(value!=0);
#endif
        if(action==GBS_ACTION_WEIGHT_PRESET) atomic_store(&variable_weight,(unsigned)value);
        nvs_close(nvs); return true;
    }
    err=nvs_set_u8(nvs,key,(uint8_t)value);
    if(err==ESP_OK) err=nvs_commit(nvs);
#ifdef HUB_EQUIPMENT_SCENE
    if(err==ESP_OK && action==GBS_ACTION_GRINDER_FOLLOW) hub_grinder_follow_enable(value!=0);
#endif
    if(err==ESP_OK && action==GBS_ACTION_WEIGHT_PRESET) atomic_store(&variable_weight,(unsigned)value);
    nvs_close(nvs); return err==ESP_OK;
}

static bool read_data(gbs_ui_data_kind_t kind,void *context)
{
    (void)context; return gbs_hub_request_data(kind);
}

static bool refresh_scale(void *context)
{
    (void)context; return gbs_hub_request_scale_refresh();
}

#ifdef HUB_AMOLED_216
static void load_device_preferences(void)
{
    uint8_t auto_rotate=0,volume=0,weight=40;
    nvs_handle_t nvs;
    if(nvs_open("gbs_display",NVS_READONLY,&nvs)==ESP_OK) {
        nvs_get_u8(nvs,"rotate_auto",&auto_rotate);
        nvs_get_u8(nvs,"weight_preset",&weight);
        if(nvs_get_u8(nvs,"volume",&volume)!=ESP_OK || volume>100) {
            uint8_t sound=0;
            nvs_get_u8(nvs,"sound",&sound);
            volume=sound==1?80:0;
        }
        nvs_close(nvs);
    }
    gbs_ui_set_device_preferences(auto_rotate==1,volume);
#ifdef HUB_MOSAICO
    atomic_store(&automatic_rotation,gbs_ui_rotation_auto());
#endif
    gbs_ui_set_variable_weight(weight);
    atomic_store(&variable_weight,gbs_ui_variable_weight());
}
#endif

static bool submit_schedule(const gbs_ui_schedule_t *expected,const gbs_ui_schedule_t *requested,uint32_t request_id,void *context)
{
    (void)context; return gbs_hub_submit_schedule(expected,requested,request_id);
}

#ifdef HUB_AMOLED_216
static void round_area(lv_disp_drv_t *driver,lv_area_t *area)
{
    (void)driver;
    area->x1&=~1; area->y1&=~1;
    area->x2|=1; area->y2|=1;
}
#endif

static void task(void *unused)
{
    (void)unused;
    lv_init();
    static lv_disp_draw_buf_t draw;
#if defined(HUB_AMOLED_216) && !defined(HUB_MOSAICO)
    lv_disp_draw_buf_init(&draw,buffer1,NULL,WIDTH*ROWS);
#else
    lv_disp_draw_buf_init(&draw,buffer1,buffer2,WIDTH*ROWS);
#endif
    lv_disp_drv_init(&display); display.hor_res=WIDTH; display.ver_res=HEIGHT;
    display.flush_cb=flush; display.draw_buf=&draw;
#ifdef HUB_AMOLED_216
    display.rounder_cb=round_area;
#endif
    lv_disp_drv_register(&display);
    static lv_indev_drv_t input;
    lv_indev_drv_init(&input); input.type=LV_INDEV_TYPE_POINTER; input.read_cb=read_touch;
    bool showing_shot=false;
    pointer_input=lv_indev_drv_register(&input);
    gbs_ui_init(submit,NULL);
    gbs_ui_set_reader(read_data);
    gbs_ui_set_schedule_submit(submit_schedule);
    gbs_ui_data_t *data=heap_caps_calloc(GBS_DATA_COUNT,sizeof(*data),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    ESP_ERROR_CHECK(data?ESP_OK:ESP_ERR_NO_MEM);
    nvs_handle_t nvs;
#ifdef HUB_AMOLED_216
    uint8_t brightness=60,dim=0;
#else
    uint8_t brightness=75,dim=1;
#endif
    if(nvs_open("gbs_display",NVS_READONLY,&nvs)==ESP_OK) {
        nvs_get_u8(nvs,"brightness",&brightness); nvs_get_u8(nvs,"dim",&dim); nvs_close(nvs);
    }
    gbs_ui_set_preferences(brightness,dim!=0);
    gbs_ui_set_scale_refresh(refresh_scale);
#ifndef HUB_AMOLED_216
    uint8_t preset=40;
    if(nvs_open("gbs_display",NVS_READONLY,&nvs)==ESP_OK) {
        nvs_get_u8(nvs,"weight_preset",&preset);
        nvs_close(nvs);
    }
    gbs_ui_set_variable_weight(preset);
    atomic_store(&variable_weight,gbs_ui_variable_weight());
#endif
#ifdef HUB_EQUIPMENT_SCENE
    frame_signal=xSemaphoreCreateBinaryStatic(&frame_signal_storage);
    const esp_timer_create_args_t args={.callback=frame_due,.arg=frame_signal,.name="scene"};
    if(esp_timer_create(&args,&frame_timer)!=ESP_OK) frame_timer=NULL;
    gbs_ui_set_grinder_follow(hub_grinder_follow_enabled());
#ifdef HUB_MOSAICO
    bool ai_interrupt=gbs_board_mosaico_enable_ai_wake();
    bool offline_settings=false;
#else
    bool was_standby=false;
    int64_t standby_access_ms=0;
#endif
#endif
#ifdef HUB_AMOLED_216
    load_device_preferences();
    gbs_board_amoled216_start_services();
    gbs_device_status_t previous_device={0};
    bool have_device=false;
#endif
    // Large status buffers and LVGL allocations stay out of the networking heap.
    int64_t previous=esp_timer_get_time()/1000,next_poll=0,next_render=0;
    last_input=previous;
    for(;;) {
        int64_t now=esp_timer_get_time()/1000;
#ifdef HUB_EQUIPMENT_SCENE
        motion_stats();
#endif
#ifdef HUB_MOSAICO
        bool standby=hub_grinder_standby_active();
        if (!standby || gbs_ui_page()==GBS_PAGE_HOME || now-last_input>=120000) offline_settings=false;
        if (standby && !offline_settings) {
            if (!gbs_board_mosaico_panel_is_off()) {
                if (draw.flushing) { vTaskDelay(1); continue; }
                if (gbs_board_mosaico_panel_power(false)!=ESP_OK) { vTaskDelay(pdMS_TO_TICKS(250)); continue; }
                atomic_store(&actual_brightness,0);
                backlight=0;
                (void)ulTaskNotifyTake(pdTRUE,0);
            }
            if (!gbs_board_mosaico_wait_ai(ai_interrupt)) continue;
            offline_settings=true;
            last_input=esp_timer_get_time()/1000;
            gbs_ui_show(GBS_PAGE_DISPLAY);
        }
        if (gbs_board_mosaico_panel_is_off()) {
            if (gbs_board_mosaico_panel_power(true)!=ESP_OK) { vTaskDelay(pdMS_TO_TICKS(250)); continue; }
            atomic_fetch_add(&panel_wake_restores,1);
            manual_sleep=false;
            previous=last_input=now=esp_timer_get_time()/1000;
            next_poll=next_render=0;
            lv_indev_wait_release(pointer_input);
            lv_obj_invalidate(lv_scr_act());
        }
#endif
#if defined(HUB_EQUIPMENT_SCENE) && !defined(HUB_MOSAICO)
        int64_t previous_input=last_input;
#endif
        int64_t model_us=0;
        bool model_updated=false;
        if ((unsigned)(now-previous) > atomic_load(&loop_max_gap)) atomic_store(&loop_max_gap, (unsigned)(now-previous));
        lv_tick_inc((uint32_t)(now-previous)); previous=now;
        if(now>=next_poll) {
            gbs_ui_bridge_t state;
            int64_t started=esp_timer_get_time();
            bool valid=read_state(snapshot,6144)&&gbs_ui_parse_bridge(snapshot,&state);
            record_performance(PERF_SNAPSHOT,esp_timer_get_time()-started);
            if(valid) {
                started=esp_timer_get_time();
                gbs_ui_set_bridge(&state);
                model_us+=esp_timer_get_time()-started; model_updated=true;
            }
            next_poll=now+500;
        }
        if(now>=next_render) {
            int64_t started=esp_timer_get_time();
            gbs_ui_machine_t machine; uint32_t request_id; gbs_ui_control_t result;
            if(gbs_hub_read(&machine,&request_id,&result)) {
                machine.ble.subscription=hub_shot_subscription();
                gbs_ui_set_machine(&machine);
                if(request_id) gbs_ui_control_result(request_id,result);
            }
            for(unsigned i=0;i<GBS_DATA_COUNT;++i)
                if(gbs_hub_read_data(i,&data[i])) gbs_ui_set_data(&data[i]);
            next_render=now+250;
            model_us+=esp_timer_get_time()-started; model_updated=true;
        }
        gbs_shot_event_t notification;
        bool visible=gbs_ui_shot_step(hub_shot_next(&notification)?&notification:NULL,now);
        if(visible!=showing_shot) {
            lv_indev_reset(pointer_input,NULL);
            lv_indev_wait_release(pointer_input);
            showing_shot=visible;
        }
#ifdef HUB_AMOLED_216
        gbs_button_event_t user_key,boot_key;
        bool keys_down=gbs_board_amoled216_buttons(now,manual_sleep || backlight==0,&user_key,&boot_key);
        if(keys_down && !touch_policy.inhibited) lv_indev_wait_release(pointer_input);
        gbs_device_touch_inhibit(&touch_policy,keys_down);
        if(user_key==GBS_BUTTON_WAKE || boot_key==GBS_BUTTON_WAKE) {
            manual_sleep=false; last_input=now;
        }
        if(user_key==GBS_BUTTON_SHORT) {
            last_input=now;
            if(manual_sleep || backlight==0) manual_sleep=false;
            else gbs_ui_home_safe();
        } else if(user_key==GBS_BUTTON_LONG) {
#ifdef HUB_MOSAICO
            gbs_ui_home_safe();
            if(!gbs_ui_keep_awake() && hub_touchscreen_begin_sleep()) {
                esp_err_t sleep_error=gbs_board_mosaico_sleep();
                hub_touchscreen_end_sleep();
                backlight=0; /* Restore brightness if preparation failed after blanking. */
                ESP_LOGW(TAG,"Sleep not entered: %s",esp_err_to_name(sleep_error));
            }
#else
            manual_sleep=true;
#endif
        }
        if(boot_key==GBS_BUTTON_SHORT) {
            last_input=now;
            if(manual_sleep || backlight==0) manual_sleep=false;
            else gbs_ui_toggle_rotation();
        }
        gbs_device_status_t device;
        bool auto_rotate=gbs_ui_rotation_auto();
        if(gbs_board_amoled216_tick(now,touch_down || keys_down,auto_rotate,gbs_ui_sound_volume(),gbs_ui_take_tone(),&device))
            lv_obj_invalidate(lv_scr_act());
#ifdef HUB_MOSAICO
        atomic_store(&automatic_rotation,auto_rotate);
        atomic_store(&physical_orientation,device.orientation);
#endif
        if(!have_device || memcmp(&device,&previous_device,sizeof(device))) {
            int64_t started=esp_timer_get_time();
            gbs_ui_set_device(&device); previous_device=device; have_device=true;
            model_us+=esp_timer_get_time()-started; model_updated=true;
        }
#endif
        if(model_updated) {
            int64_t started=esp_timer_get_time();
            // Fresh snapshots can be newer than the previous UI tick or this loop's entry time.
            gbs_ui_tick(started/1000);
            model_us+=esp_timer_get_time()-started;
            record_performance(PERF_MODEL,model_us);
        }
#ifdef HUB_EQUIPMENT_SCENE
        drawing_motion=false;
        if(!showing_shot && gbs_scene_active() && backlight && !manual_sleep && !atomic_load(&pending_motion)) {
            motion_stats();
            int64_t before=esp_timer_get_time();
            if(gbs_scene_step(lv_tick_get())) {
                unsigned cost=(unsigned)(esp_timer_get_time()-before);
                portENTER_CRITICAL(&performance_lock);
                if(cost>performance.draw_max_us) performance.draw_max_us=cost;
                portEXIT_CRITICAL(&performance_lock);
                segment_start=gbs_scene_segment_start();
                drawing_motion=true;
                lv_timer_ready(_lv_disp_get_refr_timer(NULL));
            }
        }
#endif
        int64_t lvgl_started=esp_timer_get_time();
        lv_timer_handler();
        record_performance(PERF_LVGL,esp_timer_get_time()-lvgl_started);
        atomic_store(&current_page,gbs_ui_page());
        atomic_store(&stack_free,uxTaskGetStackHighWaterMark(NULL));
        atomic_store(&rendered_at,(unsigned)now);
        if(gbs_ui_keep_awake() && !hub_grinder_standby_active()) last_input=now;
        unsigned level=gbs_ui_backlight(gbs_ui_brightness(),gbs_ui_dim_enabled(),now-last_input,gbs_ui_keep_awake());
#ifdef HUB_EQUIPMENT_SCENE
        if(hub_grinder_follow_bound()) level=gbs_ui_brightness();
#ifndef HUB_MOSAICO
        // S3 keeps touch and the board keys available in standby. A local wake
        // opens a two-minute opportunity to change settings even while offline.
        bool standby=hub_grinder_standby_active();
        if(standby!=was_standby) {
            was_standby=standby;
            standby_access_ms=0;
            if(!standby) { manual_sleep=false; last_input=now; next_poll=next_render=0; }
        } else if(standby && last_input>previous_input) standby_access_ms=now+120000;
        if(standby && now>=standby_access_ms) level=0;
#endif
#endif
#ifdef HUB_AMOLED_216
        if(manual_sleep) level=0;
#endif
        if(level!=backlight) {
#ifdef HUB_AMOLED_216
            if(gbs_board_amoled216_brightness(level)==ESP_OK) {
                backlight=level;
#ifdef HUB_MOSAICO
                atomic_store(&actual_brightness,level);
#endif
            }
#else
            ledc_set_duty(LEDC_LOW_SPEED_MODE,LEDC_CHANNEL_0,level*1023/100);
            ledc_update_duty(LEDC_LOW_SPEED_MODE,LEDC_CHANNEL_0); backlight=level;
#endif
        }
#ifdef HUB_EQUIPMENT_SCENE
        if(!showing_shot && gbs_scene_active() && backlight && !manual_sleep) { pace_motion(previous); continue; }
#endif
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

esp_err_t gbs_display_start(gbs_display_state_fn state,gbs_display_mode_fn mode)
{
    esp_err_t ret=ESP_OK;
#ifndef HUB_AMOLED_216
    bool spi_ready=false,i2c_ready=false;
#endif
    read_state=state; request_mode=mode;
    size_t required_psram=256*1024;
#ifdef HUB_AMOLED_216
    required_psram+=GBS_DISPLAY_FRAME_BYTES;
#endif
    if(!state||!mode||heap_caps_get_free_size(MALLOC_CAP_SPIRAM)<required_psram) {
        atomic_store(&startup_error,ESP_ERR_NO_MEM); return ESP_ERR_NO_MEM;
    }
#ifdef HUB_AMOLED_216
    ESP_GOTO_ON_ERROR(gbs_board_amoled216_init(WIDTH*ROWS*sizeof(lv_color_t),flushed,&panel,&touch),failed,TAG,"AMOLED board");
#else
    const i2c_config_t i2c={.mode=I2C_MODE_MASTER,.sda_io_num=11,.scl_io_num=10,
        .sda_pullup_en=GPIO_PULLUP_ENABLE,.scl_pullup_en=GPIO_PULLUP_ENABLE,.master.clk_speed=100000};
    ESP_GOTO_ON_ERROR(i2c_param_config(I2C_NUM_0,&i2c),failed,TAG,"I2C config");
    ESP_GOTO_ON_ERROR(i2c_driver_install(I2C_NUM_0,I2C_MODE_MASTER,0,0,0),failed,TAG,"I2C"); i2c_ready=true;
    const esp_lcd_panel_io_i2c_config_t touch_cfg=ESP_LCD_TOUCH_IO_I2C_CST816S_CONFIG();
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_io_i2c((esp_lcd_i2c_bus_handle_t)I2C_NUM_0,&touch_cfg,&touch_io),failed,TAG,"touch IO");
    const esp_lcd_touch_config_t touch_config={.x_max=WIDTH,.y_max=HEIGHT,.rst_gpio_num=13,.int_gpio_num=14};
    ESP_GOTO_ON_ERROR(esp_lcd_touch_new_i2c_cst816s(touch_io,&touch_config,&touch),failed,TAG,"CST816");
    const spi_bus_config_t spi={.sclk_io_num=6,.mosi_io_num=7,.miso_io_num=-1,.quadwp_io_num=-1,.quadhd_io_num=-1,
        .max_transfer_sz=WIDTH*ROWS*sizeof(lv_color_t)};
    ESP_GOTO_ON_ERROR(spi_bus_initialize(SPI2_HOST,&spi,SPI_DMA_CH_AUTO),failed,TAG,"SPI"); spi_ready=true;
    const esp_lcd_panel_io_spi_config_t io={.dc_gpio_num=4,.cs_gpio_num=5,.pclk_hz=40000000,.lcd_cmd_bits=8,
        .lcd_param_bits=8,.trans_queue_depth=2,.on_color_trans_done=flushed};
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST,&io,&lcd_io),failed,TAG,"LCD IO");
    const esp_lcd_panel_dev_config_t lcd={.reset_gpio_num=8,.rgb_ele_order=LCD_RGB_ELEMENT_ORDER_RGB,.bits_per_pixel=16};
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_st7789(lcd_io,&lcd,&panel),failed,TAG,"ST7789");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_reset(panel),failed,TAG,"reset");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_init(panel),failed,TAG,"init");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_mirror(panel,true,true),failed,TAG,"mirror");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_set_gap(panel,0,20),failed,TAG,"gap");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_invert_color(panel,true),failed,TAG,"invert");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_disp_on_off(panel,true),failed,TAG,"enable");
    const ledc_timer_config_t timer={.speed_mode=LEDC_LOW_SPEED_MODE,.duty_resolution=LEDC_TIMER_10_BIT,
        .timer_num=LEDC_TIMER_0,.freq_hz=5000,.clk_cfg=LEDC_AUTO_CLK};
    ESP_GOTO_ON_ERROR(ledc_timer_config(&timer),failed,TAG,"backlight timer");
    const ledc_channel_config_t channel={.gpio_num=15,.speed_mode=LEDC_LOW_SPEED_MODE,.channel=LEDC_CHANNEL_0,
        .timer_sel=LEDC_TIMER_0,.duty=0};
    ESP_GOTO_ON_ERROR(ledc_channel_config(&channel),failed,TAG,"backlight");
#endif
    snapshot=heap_caps_malloc(6144,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    frame=heap_caps_calloc(1,GBS_DISPLAY_FRAME_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    frame_mutex=xSemaphoreCreateMutex();
    if(!snapshot||!frame||!frame_mutex) { ESP_LOGE(TAG,"Display buffers unavailable"); ret=ESP_ERR_NO_MEM; goto failed; }
#ifdef HUB_MOSAICO
    // Keep time-sensitive rendering away from the Wi-Fi/Bluetooth core.
    TaskHandle_t display_task=xTaskCreateStaticPinnedToCore(task,"gbs_display",sizeof(display_stack),
        NULL,3,display_stack,&display_task_storage,1);
#else
    TaskHandle_t display_task=xTaskCreateStatic(task,"gbs_display",sizeof(display_stack),NULL,2,display_stack,&display_task_storage);
#endif
    if(!display_task) {
        ESP_LOGE(TAG,"Display task stack unavailable; internal largest=%u",(unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
        ret=ESP_ERR_NO_MEM; goto failed;
    }
#ifdef HUB_AMOLED_216
#ifdef HUB_AMOLED_175
    ESP_LOGI(TAG,"Round CO5300 466x466 and CST9217 ready");
#else
    ESP_LOGI(TAG,"CO5300 480x480 and CST9220 ready; display task started");
#endif
#else
    ESP_LOGI(TAG,"ST7789 240x280 and CST816 ready; display task started");
#endif
    atomic_store(&startup_error,ESP_OK);
    return ESP_OK;
failed:
    atomic_store(&startup_error,ret);
    free(snapshot); snapshot=NULL;
    free(frame); frame=NULL;
    if(frame_mutex) { vSemaphoreDelete(frame_mutex); frame_mutex=NULL; }
#ifdef HUB_AMOLED_216
    gbs_board_amoled216_deinit();
#else
    if(touch) esp_lcd_touch_del(touch);
    if(touch_io) esp_lcd_panel_io_del(touch_io);
    if(i2c_ready) i2c_driver_delete(I2C_NUM_0);
    if(panel) esp_lcd_panel_del(panel);
    if(lcd_io) esp_lcd_panel_io_del(lcd_io);
    if(spi_ready) spi_bus_free(SPI2_HOST);
#endif
    return ret;
}
