#define SDL_MAIN_HANDLED
#include <SDL.h>
#include "gbs_ui.h"
#ifdef HUB_EQUIPMENT_SCENE
#include "gbs_scene.h"
#endif
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef HUB_AMOLED_175
#include "gbs_round.h"
enum { WIDTH=GBS_ROUND_SIZE, HEIGHT=GBS_ROUND_SIZE, SCALE=2 };
#elif defined(HUB_AMOLED_216)
enum { WIDTH = 480, HEIGHT = 480, SCALE = 2 };
#else
enum { WIDTH = 240, HEIGHT = 280, SCALE = 3 };
#endif
static SDL_Renderer *renderer;
static SDL_Texture *texture;
static uint32_t pixels[WIDTH * HEIGHT];
static bool pressed;
static lv_point_t pointer;
static lv_indev_drv_t input;
static lv_indev_t *pointer_device;
static gbs_ui_bridge_t bridge;
static gbs_ui_machine_t machine;
static gbs_ui_action_t command;
static double requested;
static unsigned requests, sequence;
static unsigned sound_requests, requested_volume;
static unsigned saved_weight=40, weight_saves;
static bool reject_weight_save;
static uint32_t submitted_at;
static uint32_t command_id;
static bool pending;
static bool reject_submit;
static unsigned scenario = 1;
static unsigned flush_count;

static void flush(lv_disp_drv_t *driver, const lv_area_t *area, lv_color_t *colors)
{
    ++flush_count;
    for (int y = area->y1; y <= area->y2; ++y)
        for (int x = area->x1; x <= area->x2; ++x) {
            pixels[y * WIDTH + x] = lv_color_to32(*colors++);
#ifdef HUB_AMOLED_175
            if (!gbs_round_inside(x,y)) pixels[y * WIDTH + x]=0xff000000;
#endif
        }
    if (lv_disp_flush_is_last(driver)) {
        SDL_UpdateTexture(texture, NULL, pixels, WIDTH * sizeof(uint32_t));
        SDL_RenderCopy(renderer, texture, NULL, NULL); SDL_RenderPresent(renderer);
    }
    lv_disp_flush_ready(driver);
}

static void read_pointer(lv_indev_drv_t *driver, lv_indev_data_t *data)
{
    (void)driver; data->point = pointer;
    data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void pointer_event(int x, int y, bool down)
{
#ifdef HUB_AMOLED_175
    if(!gbs_round_inside(x,y)) {
        if(!pressed) return;
        down=false; x=pointer.x; y=pointer.y;
    }
#endif
    if(!down&&pressed&&(pointer.x!=x||pointer.y!=y)) {
        pointer.x=x; pointer.y=y;
        lv_indev_read_timer_cb(input.read_timer);
    }
    pointer.x=x; pointer.y=y; pressed=down;
    lv_obj_update_layout(lv_scr_act());
    // SDL can deliver down and up in one poll; preserve both for LVGL.
    lv_indev_read_timer_cb(input.read_timer);
}

static void window_pointer(int x,int y,bool down)
{
    pointer_event(x/SCALE,y/SCALE,down);
}

static void mouse_event(const SDL_Event *e)
{
    if(e->type==SDL_MOUSEMOTION&&pressed) window_pointer(e->motion.x,e->motion.y,true);
    if((e->type==SDL_MOUSEBUTTONDOWN||e->type==SDL_MOUSEBUTTONUP)&&e->button.button==SDL_BUTTON_LEFT)
        window_pointer(e->button.x,e->button.y,e->type==SDL_MOUSEBUTTONDOWN);
}

static bool data_pending[GBS_DATA_COUNT];
static uint32_t data_started[GBS_DATA_COUNT];
static unsigned data_requests;
static bool schedule_pending;
static gbs_ui_schedule_t saved_plan, requested_plan;
static bool read_data(gbs_ui_data_kind_t kind,void *context)
{
    (void)context; data_pending[kind]=true; data_started[kind]=SDL_GetTicks(); ++data_requests; return true;
}
static gbs_ui_data_t sample_data(gbs_ui_data_kind_t kind)
{
    gbs_ui_data_t data={.kind=kind,.state=GBS_DATA_READY,.valid=true,.count=kind==GBS_DATA_SCHEDULE?4:5};
    data.total=data.count; data.editable=kind==GBS_DATA_SCHEDULE;
    if(kind==GBS_DATA_SCHEDULE) {
        data.items.schedules[0]=(gbs_ui_schedule_t){.on_minutes=420,.off_minutes=570,.days=31,.enabled=true,.steam=true};
        data.items.schedules[1]=(gbs_ui_schedule_t){.on_minutes=510,.off_minutes=660,.days=96,.enabled=true};
        data.items.schedules[2]=(gbs_ui_schedule_t){.on_minutes=1080,.off_minutes=1170,.days=16};
        data.items.schedules[3]=(gbs_ui_schedule_t){.on_minutes=1380,.off_minutes=60,.days=32,.enabled=true,.steam=true};
        for(unsigned i=0;i<data.count;++i) snprintf(data.items.schedules[i].id,sizeof(data.items.schedules[i].id),"synthetic-plan-%u",i);
        if(saved_plan.id[0]) data.items.schedules[0]=saved_plan;
    } else {
        const char *times[]={"2026-10-18T01:18:20Z","2026-10-18T01:02:00Z","2026-10-17T01:10:00Z","2026-10-16T09:20:00Z","2026-10-16T01:10:00Z"};
        for(unsigned i=0;i<data.count;++i) {
            gbs_ui_coffee_t *coffee=&data.items.coffees[i];
            snprintf(coffee->time,sizeof(coffee->time),"%s",times[i]);
            coffee->seconds=31.2-i*0.7; coffee->temperature=93; coffee->dose=30; coffee->mode=1;
        }
        data.items.coffees[3].seconds=data.items.coffees[3].dose=data.items.coffees[3].temperature=NAN;
    }
    return data;
}
static void finish_data(gbs_ui_data_kind_t kind)
{
    gbs_ui_data_t data=sample_data(kind); data_pending[kind]=false; gbs_ui_set_data(&data);
}

static bool submit_schedule(const gbs_ui_schedule_t *expected,const gbs_ui_schedule_t *plan,uint32_t id,void *context)
{
    (void)context;
    if(pending||!expected||!plan||!id||reject_submit) return false;
    requested_plan=*plan; command_id=id; pending=schedule_pending=true; submitted_at=SDL_GetTicks(); ++requests; return true;
}
static void finish_schedule(void)
{
    saved_plan=requested_plan; pending=schedule_pending=false;
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_CONFIRMED);
}

static bool submit(gbs_ui_action_t action, double value, uint32_t request_id, const gbs_ui_machine_t *expected, void *context)
{
    (void)context;
    if(action==GBS_ACTION_SOUND) {
        assert(value>=0&&value<=100&&floor(value)==value&&!request_id&&!expected);
        ++sound_requests;requested_volume=(unsigned)value;return !reject_submit;
    }
    if(action==GBS_ACTION_WEIGHT_PRESET) {
        assert(gbs_ui_variable_weight_valid(value)&&!request_id&&!expected);
        if(reject_weight_save) return false;
        saved_weight=(unsigned)value; ++weight_saves; return true;
    }
    if (reject_submit) return false;
    if (action == GBS_ACTION_GRINDER_FOLLOW) {
        assert(!request_id && !expected && (value == 0 || value == 1));
        return true;
    }
    if(action==GBS_ACTION_SMART_STEAM) {
        assert(!request_id&&!expected&&(value==0||value==1));
        machine.smart_steam.enabled=value!=0;
        return true;
    }
    if (action == GBS_ACTION_BRIGHTNESS || action == GBS_ACTION_DIM || action==GBS_ACTION_ROTATION_AUTO) return true;
    if(gbs_ui_machine_action(action)&&(!expected||!gbs_ui_action_unchanged(action,expected,&machine))) return false;
    ++requests; command = action; requested = value; command_id=request_id; pending = true; submitted_at = SDL_GetTicks();
    return true;
}

static void finish_requested(void)
{
    switch(command) {
    case GBS_ACTION_WEIGHT:
        machine.dose_mode=machine.dose1==requested?1:machine.dose2==requested?2:1;
        if(machine.dose1!=requested&&machine.dose2!=requested) machine.dose1=requested;
        break;
    case GBS_ACTION_COFFEE: machine.coffee_target=requested; break;
    case GBS_ACTION_STEAM: machine.steam_target=requested; break;
    case GBS_ACTION_STEAM_ENABLED: machine.steam_enabled=requested!=0; break;
    case GBS_ACTION_DOSE1: machine.dose1=requested; break;
    case GBS_ACTION_DOSE2: machine.dose2=requested; break;
    case GBS_ACTION_BBW_MODE: machine.dose_mode=(unsigned)requested; break;
    case GBS_ACTION_PREBREW_MODE: machine.prebrew_mode=(unsigned)requested; break;
    case GBS_ACTION_PREBREW_ON: machine.prebrew_on=requested; break;
    case GBS_ACTION_PREBREW_OFF: machine.prebrew_off=requested; break;
    case GBS_ACTION_POWER: machine.machine_mode=(unsigned)requested; break;
    case GBS_ACTION_STANDBY_ENABLED: machine.standby_enabled=requested!=0; break;
    case GBS_ACTION_STANDBY_MINUTES: machine.standby_minutes=requested; break;
    case GBS_ACTION_STANDBY_MODE: machine.standby_mode=(unsigned)requested; break;
    case GBS_ACTION_MODE: bridge.active=requested!=0; break;
    default: assert(false);
    }
    machine.weight=machine.dose_mode==1?machine.dose1:machine.dose_mode==2?machine.dose2:NAN;
    pending=false; ++machine.revision; gbs_ui_set_machine(&machine); gbs_ui_set_bridge(&bridge);
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_CONFIRMED);
}

static void scene(unsigned n)
{
    scenario = n;
    bridge = (gbs_ui_bridge_t){.valid=true, .wifi=true, .cloud=true, .grinder=true, .storage=true,
        .active=true, .free_internal=80000, .largest_internal=32000, .observed_ms=10000};
    strcpy(bridge.phase, "ready");
    machine = (gbs_ui_machine_t){.coffee=93, .coffee_target=93, .steam=128, .steam_target=128,
        .weight=30, .dose1=30, .dose2=40, .dose_mode=1, .available=true, .writable=GBS_UI_MACHINE_ACTIONS,
        .steam_enabled=true, .steam_enabled_known=true, .revision=++sequence,
        .prebrew_mode=1,.prebrew_on=2.5,.prebrew_off=3.5,.machine_mode=1,
        .standby_enabled=true,.standby_enabled_known=true,.standby_minutes=30,.standby_mode=0};
    if (n == 0) machine = (gbs_ui_machine_t){.coffee=NAN, .coffee_target=NAN, .steam=NAN, .steam_target=NAN, .weight=NAN};
    if (n == 2 || n == 3 || n == 7 || n == 8) {
        bridge.job = true; bridge.target_grams = 30; bridge.target_seconds = 35;
        bridge.job_deadline_ms = 10000 + (n == 3 ? 24000 : 156000);
        strcpy(bridge.phase, "waiting_for_coffee");
    }
    if (n == 4) { strcpy(bridge.outcome, "delivery_unknown"); bridge.unconfirmed_grams=30; bridge.unconfirmed_seconds=37; }
    if (n == 5) { bridge.grinder=false; bridge.retry_at_ms=15000; strcpy(bridge.phase, "grinder_waiting"); }
    if (n == 6) { strcpy(bridge.outcome, "success"); bridge.successes=12; bridge.result_grams=30; bridge.result_seconds=37; }
    if (n == 7 || n == 8) { bridge.pending=true; bridge.canceling=n==8; bridge.answer_deadline_ms=10000+(n==8?15000:90000); }
    if(n==7) {bridge.unconfirmed_grams=30;bridge.unconfirmed_seconds=37;}
    if(bridge.job||bridge.outcome[0]) {
        strcpy(bridge.flow_job_id,"synthetic-scene-cup");
        if(bridge.job) {strcpy(bridge.job_id,bridge.flow_job_id);bridge.recipe_current=true;}
        strcpy(bridge.recipe_job_id,bridge.flow_job_id);
        if(n==4||n==6||n==7) {
            bridge.flow_result_valid=true;
            bridge.flow_result_grams=n==6?bridge.result_grams:bridge.unconfirmed_grams;
            bridge.flow_result_seconds=n==6?bridge.result_seconds:bridge.unconfirmed_seconds;
        }
    }
    if(n!=0)machine.ble=(gbs_ui_ble_t){.valid=true,.configured=true,.connected=true,.control_ready=true,.subscription=SHOT_SUB_READY,.observed_ms=10000};
    machine.scale_connected_known=machine.scale_connected=machine.scale_battery_known=true;
    machine.scale_battery_percent=78; machine.scale_observed_ms=10000;
#ifdef HUB_AMOLED_216
    gbs_device_status_t device={.valid=true,.battery_present_known=true,.battery_present=true,
        .battery_percent_known=true,.battery_percent=84,.charging_known=true,.observed_ms=10000};
    gbs_ui_set_device(&device);
#endif
    gbs_ui_set_bridge(&bridge); gbs_ui_set_machine(&machine); gbs_ui_tick(10000);
}

static lv_obj_t *find_text(lv_obj_t *root, const char *text)
{
    if (lv_obj_check_type(root, &lv_label_class) && !strcmp(lv_label_get_text(root), text)) return root;
    for (unsigned i=0; i<lv_obj_get_child_cnt(root); ++i) {
        lv_obj_t *found=find_text(lv_obj_get_child(root, i), text); if (found) return found;
    }
    return NULL;
}

#ifdef HUB_AMOLED_216
static lv_obj_t *find_text_containing(lv_obj_t *root,const char *text)
{
    if(lv_obj_check_type(root,&lv_label_class)&&strstr(lv_label_get_text(root),text)) return root;
    for(unsigned i=0;i<lv_obj_get_child_cnt(root);++i) {
        lv_obj_t *found=find_text_containing(lv_obj_get_child(root,i),text); if(found) return found;
    }
    return NULL;
}
#endif

static void click(const char *text)
{
#ifdef HUB_AMOLED_216
    if(gbs_ui_page()==GBS_PAGE_HOME){char variable[8];snprintf(variable,sizeof(variable),"%ug",gbs_ui_variable_weight());const char *presets[]={"20g","30g","36g",variable};for(int i=0;i<4;++i)if(!strcmp(text,presets[i])){pointer_event(75+110*i,345,true);pointer_event(75+110*i,345,false);return;}}
#else
    if(gbs_ui_page()==GBS_PAGE_HOME) {
        char variable[8];snprintf(variable,sizeof(variable),"%ug",gbs_ui_variable_weight());
        const char *presets[]={"20g","30g","36g",variable};
        for(int i=0;i<4;++i) if(!strcmp(text,presets[i])) {
            pointer_event(35+56*i,205,true);pointer_event(35+56*i,205,false);return;
        }
    }
#endif
    lv_obj_t *l = find_text(lv_scr_act(), text); assert(l);
    while (l && !lv_obj_has_flag(l, LV_OBJ_FLAG_CLICKABLE)) l = lv_obj_get_parent(l);
    assert(l); lv_event_send(l, LV_EVENT_CLICKED, NULL);
}

static void tap(int x, int y)
{
    pointer_event(x,y,true); pointer_event(x,y,false);
    lv_tick_inc(100); lv_timer_handler();
}

static bool self_testing;
static void check_glyphs(lv_obj_t *root)
{
    if(lv_obj_check_type(root,&lv_label_class)) {
        const char *text=lv_label_get_text(root); const lv_font_t *font=lv_obj_get_style_text_font(root,0);
        uint32_t offset=0,letter;
        while((letter=_lv_txt_encoded_next(text,&offset))) {
            if(letter<32) continue;
            lv_font_glyph_dsc_t glyph;
            if(!lv_font_get_glyph_dsc(font,&glyph,letter,0)||glyph.is_placeholder) {
                fprintf(stderr,"Missing glyph U+%04x in %s\n",letter,text); assert(false);
            }
        }
    }
    for(unsigned i=0;i<lv_obj_get_child_cnt(root);++i) check_glyphs(lv_obj_get_child(root,i));
}
static void paint(void)
{
    lv_obj_update_layout(lv_scr_act()); lv_refr_now(NULL);
    if(self_testing) check_glyphs(lv_scr_act());
}

static lv_obj_t *find_switch(lv_obj_t *root)
{
    if (lv_obj_check_type(root, &lv_switch_class)) return root;
    for (unsigned i=0; i<lv_obj_get_child_cnt(root); ++i) {
        lv_obj_t *found=find_switch(lv_obj_get_child(root,i)); if (found) return found;
    }
    return NULL;
}

static void save_screen(const char *directory, const char *name);

static void control_regressions(const char *directory)
{
    gbs_ui_init(submit,NULL); scene(1);
    click("36g"); unsigned submitted=requests;
    gbs_ui_tick(45000);
    assert(!gbs_ui_keep_awake() && find_text(lv_scr_act(),"设定结果未确认"));
    assert(requests==submitted); // An expired confirmation never resends a command.
    if(directory) save_screen(directory,"home-control-timeout");
    pending=false;
    uint32_t expired=command_id;
    click("40g");
    gbs_ui_control_result(expired,GBS_UI_CONTROL_CONFIRMED);
    assert(gbs_ui_keep_awake() && find_text(lv_scr_act(),"正在设定液重"));
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_UNKNOWN); pending=false;

    gbs_ui_init(submit,NULL); scene(1); machine.stale=true;
    gbs_ui_set_machine(&machine); gbs_ui_show(GBS_PAGE_STEAM);
    lv_obj_t *toggle=find_switch(lv_scr_act()); assert(toggle);
    assert(lv_obj_has_state(toggle,LV_STATE_DISABLED));
    tap(199,147); assert(lv_obj_has_state(find_switch(lv_scr_act()),LV_STATE_CHECKED));
    if(directory) save_screen(directory,"steam-stale");
    machine.stale=false; gbs_ui_set_machine(&machine);
    reject_submit=true; tap(199,147); reject_submit=false;
    assert(lv_obj_has_state(find_switch(lv_scr_act()),LV_STATE_CHECKED));
    if(directory) save_screen(directory,"steam-rejected");
    tap(199,147); assert(pending&&lv_obj_has_state(find_switch(lv_scr_act()),LV_STATE_CHECKED));
    assert(lv_obj_has_state(find_switch(lv_scr_act()),LV_STATE_DISABLED));
    if(directory) save_screen(directory,"steam-pending");
    machine.steam_enabled=false; ++machine.revision; gbs_ui_set_machine(&machine);
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_CONFIRMED); pending=false;
    assert(!lv_obj_has_state(find_switch(lv_scr_act()),LV_STATE_CHECKED)&&find_text(lv_scr_act(),"已确认"));
    if(directory) save_screen(directory,"steam-confirmed");
    tap(199,147); gbs_ui_control_result(command_id,GBS_UI_CONTROL_UNKNOWN); pending=false;
    assert(!lv_obj_has_state(find_switch(lv_scr_act()),LV_STATE_CHECKED));
    if(directory) save_screen(directory,"steam-unknown");

    gbs_ui_init(submit,NULL); scene(1); bridge.cloud=false;
    gbs_ui_set_bridge(&bridge);
    assert(find_text(lv_scr_act(),"联动连接中断") && find_text(lv_scr_act(),"云端暂不可用 · 等待恢复"));
    lv_obj_t *cloud=lv_obj_get_child(lv_scr_act(),3);
    assert(lv_obj_get_style_img_recolor(cloud,0).full==lv_color_hex(0xffc179).full);
    if(directory) save_screen(directory,"home-cloud-error");
    gbs_ui_init(submit,NULL); scene(1);
    machine.coffee=91.5; machine.steam=127; gbs_ui_set_machine(&machine);
    if(directory) save_screen(directory,"home-telemetry");
}

static void save_screen(const char *directory, const char *name)
{
    char path[1024]; snprintf(path, sizeof(path), "%s/%s.bmp", directory, name);
    paint();
    SDL_Surface *surface=SDL_CreateRGBSurfaceWithFormatFrom(pixels, WIDTH, HEIGHT, 32, WIDTH*4, SDL_PIXELFORMAT_ARGB8888);
    assert(surface); assert(SDL_SaveBMP(surface,path)==0); SDL_FreeSurface(surface);
}

static void visible_labels(lv_obj_t *root)
{
    if(lv_obj_check_type(root,&lv_label_class)&&lv_label_get_text(root)[0]) {
        lv_area_t area; lv_obj_get_coords(root,&area);
        if(area.x1<0||area.x2>=WIDTH||area.y1<0||area.y2>=HEIGHT)
            fprintf(stderr,"Label outside %ux%u: %s [%d,%d,%d,%d]\n",WIDTH,HEIGHT,lv_label_get_text(root),area.x1,area.y1,area.x2,area.y2);
        assert(area.x1>=0&&area.x2<WIDTH&&area.y1>=0&&area.y2<HEIGHT);
    }
    for(unsigned i=0;i<lv_obj_get_child_cnt(root);++i) visible_labels(lv_obj_get_child(root,i));
}

static void daily_control_regressions(const char *directory)
{
    gbs_ui_init(submit,NULL); scene(1); pending=false;
    gbs_ui_show(GBS_PAGE_MACHINE);
    pointer_event(120,245,true);
    for(int y=245;y>=65;y-=10) { pointer_event(120,y,true); lv_tick_inc(20); lv_timer_handler(); }
    pointer_event(120,65,false); lv_tick_inc(200); lv_timer_handler(); paint();
    assert(gbs_ui_page()==GBS_PAGE_MACHINE);
    lv_obj_t *power_row=find_text(lv_scr_act(),"机器电源"); assert(power_row);
    lv_area_t position; lv_obj_get_coords(power_row,&position);
    assert(position.y1>=44&&position.y2<HEIGHT);
    tap((position.x1+position.x2)/2,(position.y1+position.y2)/2); assert(gbs_ui_page()==GBS_PAGE_POWER);
    gbs_ui_show(GBS_PAGE_BBW); paint(); visible_labels(lv_scr_act());
    if(directory) save_screen(directory,"bbw-summary");
    tap(110,138); assert(gbs_ui_page()==GBS_PAGE_DOSE2);
    tap(193,204); assert(find_text(lv_scr_act(),"应用 41g"));
    if(directory) save_screen(directory,"bbw-dose-edit");
    unsigned count=requests; tap(120,254);
    assert(requests==count+1&&command==GBS_ACTION_DOSE2&&requested==41&&machine.dose2==40);
    if(directory) save_screen(directory,"bbw-dose-pending");
    tap(120,254); assert(requests==count+1);
    finish_requested(); assert(machine.dose1==30&&machine.dose2==41&&machine.dose_mode==1);
    if(directory) save_screen(directory,"bbw-dose-confirmed");
    gbs_ui_show(GBS_PAGE_BBW_MODE); tap(100,194); assert(find_text(lv_scr_act(),"脉冲模式"));
    if(directory) save_screen(directory,"bbw-modes");
    tap(120,254); assert(command==GBS_ACTION_BBW_MODE&&requested==3); finish_requested();
    assert(isnan(machine.weight)&&machine.dose_mode==3);

    gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_DOSE1); tap(193,204);
    machine.dose2=50; ++machine.revision; gbs_ui_set_machine(&machine);
    assert(find_text(lv_scr_act(),"设置已变化，请返回")); count=requests; tap(120,254); assert(requests==count);
    if(directory) save_screen(directory,"bbw-conflict");
    tap(22,22); click("继续编辑"); tap(22,22); click("放弃修改");
    gbs_ui_show(GBS_PAGE_DOSE1); tap(193,204);
    machine.dose2=60; // A newer backend snapshot must not bypass the UI's edit baseline.
    count=requests; tap(120,254); assert(requests==count&&!pending);

    gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_PREBREW);
    if(directory) save_screen(directory,"prebrew-summary");
    tap(110,78); assert(gbs_ui_page()==GBS_PAGE_PREBREW_MODE); tap(100,179);
    if(directory) save_screen(directory,"prebrew-modes");
    tap(120,254); assert(command==GBS_ACTION_PREBREW_MODE&&requested==2); finish_requested();
    assert(machine.prebrew_on==2.5&&machine.prebrew_off==3.5);
    gbs_ui_show(GBS_PAGE_PREBREW_ON); tap(193,204);
    assert(find_text(lv_scr_act(),"应用 2.6s"));
    if(directory) save_screen(directory,"prebrew-time");
    tap(120,254); assert(command==GBS_ACTION_PREBREW_ON&&requested==2.6); finish_requested();
    assert(machine.prebrew_off==3.5&&machine.prebrew_mode==2);
    gbs_ui_show(GBS_PAGE_PREBREW_OFF); tap(47,204); tap(120,254);
    assert(command==GBS_ACTION_PREBREW_OFF&&requested==3.4); finish_requested();
    assert(machine.prebrew_on==2.6);
    machine.prebrew_on=10; gbs_ui_set_machine(&machine); gbs_ui_show(GBS_PAGE_PREBREW_ON);
    count=requests; tap(193,204); tap(120,254); assert(requests==count);
    machine.prebrew_on=0; gbs_ui_set_machine(&machine); gbs_ui_show(GBS_PAGE_PREBREW_ON);
    tap(47,204); tap(120,254); assert(requests==count);

    gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_POWER);
    if(directory) save_screen(directory,"power");
    count=requests; tap(110,160); tap(120,254);
    assert(requests==count&&find_text(lv_scr_act(),"确认机器设置"));
    if(directory) save_screen(directory,"power-confirm");
    click("返回编辑"); assert(requests==count&&gbs_ui_page()==GBS_PAGE_POWER);
    tap(120,254); click("确认应用");
    assert(requests==count+1&&command==GBS_ACTION_POWER&&requested==0&&machine.machine_mode==1);
    assert(find_text(lv_scr_act(),"加热开启"));
    if(directory) save_screen(directory,"power-pending");
    tap(110,160); tap(120,254); assert(requests==count+1); finish_requested();
    assert(find_text(lv_scr_act(),"待机中"));
    if(directory) save_screen(directory,"power-confirmed");
    tap(110,206); tap(120,254); click("确认应用"); finish_requested(); assert(machine.machine_mode==1);

    gbs_ui_show(GBS_PAGE_STANDBY);
    if(directory) save_screen(directory,"standby-summary");
    const gbs_ui_page_t pages[]={GBS_PAGE_STANDBY_ENABLED,GBS_PAGE_STANDBY_MINUTES,GBS_PAGE_STANDBY_MODE};
    const gbs_ui_action_t actions[]={GBS_ACTION_STANDBY_ENABLED,GBS_ACTION_STANDBY_MINUTES,GBS_ACTION_STANDBY_MODE};
    for(unsigned i=0;i<3;++i) {
        gbs_ui_show(pages[i]); if(i==1) tap(193,204); else tap(110,i==0?78:128);
        count=requests; tap(120,254); assert(requests==count&&find_text(lv_scr_act(),"确认机器设置"));
        if(directory&&i==1) save_screen(directory,"standby-confirm");
        click("确认应用"); assert(requests==count+1&&command==actions[i]); finish_requested();
    }
    assert(!machine.standby_enabled&&machine.standby_minutes==31&&machine.standby_mode==1);
    gbs_ui_show(GBS_PAGE_STANDBY_MINUTES); tap(193,204); tap(120,254);
    machine.standby_mode=0; ++machine.revision; gbs_ui_set_machine(&machine);
    count=requests; assert(find_text(lv_scr_act(),"设置已变化，请返回")); tap(176,254); assert(requests==count);
    if(directory) save_screen(directory,"standby-conflict");

    gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_PREBREW_ON); tap(193,204); tap(120,254);
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_PARTIAL); pending=false;
    assert(machine.prebrew_on==2.5&&find_text(lv_scr_act(),"部分应用"));
    if(directory) save_screen(directory,"prebrew-partial");
    gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_POWER); tap(110,160); tap(120,254); click("确认应用");
    count=requests; gbs_ui_tick(45000); pending=false;
    assert(requests==count&&machine.machine_mode==1&&find_text(lv_scr_act(),"结果未确认"));
    if(directory) save_screen(directory,"power-unknown");
    machine.stale=true; gbs_ui_set_machine(&machine); tap(110,160); tap(120,254); assert(requests==count);
    if(directory) save_screen(directory,"power-stale");
    machine.stale=false; machine.writable=0; gbs_ui_set_machine(&machine);
    gbs_ui_show(GBS_PAGE_PREBREW_MODE); tap(110,180); tap(120,254); assert(requests==count);
    if(directory) save_screen(directory,"prebrew-unavailable");

    gbs_ui_init(submit,NULL); scene(1);
    for(unsigned i=GBS_PAGE_DOSE1;i<GBS_PAGE_COUNT;++i) {
        gbs_ui_show((gbs_ui_page_t)i); paint(); visible_labels(lv_scr_act());
    }
    puts("daily UI: BBW/prebrew/power/standby navigation, preserved values, confirmation, conflicts, limits and unavailable states passed");
}

static void collection_regressions(const char *directory)
{
    gbs_ui_init(submit,NULL); scene(1); gbs_ui_set_reader(read_data);
    unsigned before=requests,reads=data_requests;
    gbs_ui_show(GBS_PAGE_SCHEDULE); assert(data_requests==reads+1);
    tap(211,22); assert(data_requests==reads+1);
    if(directory) save_screen(directory,"schedule-loading");
    finish_data(GBS_DATA_SCHEDULE);
    assert(find_text(lv_scr_act(),"07:00 - 09:30"));
    if(directory) save_screen(directory,"schedule");
    tap(120,92); assert(gbs_ui_page()==GBS_PAGE_SCHEDULE_DETAIL);
    if(directory) save_screen(directory,"schedule-detail");
    tap(22,22); tap(207,255); assert(find_text(lv_scr_act(),"23:00 - 01:00"));
    tap(32,255); assert(find_text(lv_scr_act(),"07:00 - 09:30"));
    gbs_ui_show(GBS_PAGE_COFFEES); finish_data(GBS_DATA_HISTORY);
    if(directory) save_screen(directory,"history");
    tap(120,92); assert(gbs_ui_page()==GBS_PAGE_COFFEE_DETAIL&&find_text(lv_scr_act(),"31.2 s"));
    if(directory) save_screen(directory,"history-detail");
    tap(22,22); tap(207,255); tap(120,92); assert(gbs_ui_page()==GBS_PAGE_COFFEE_DETAIL&&find_text(lv_scr_act(),"—"));
    if(directory) save_screen(directory,"history-missing-values");
    tap(22,22);
    gbs_ui_data_t data=sample_data(GBS_DATA_HISTORY); data.state=GBS_DATA_STALE; gbs_ui_set_data(&data);
    if(directory) save_screen(directory,"history-stale");
    data.count=data.total=0; data.state=GBS_DATA_READY; gbs_ui_set_data(&data);
    assert(find_text(lv_scr_act(),"暂无出杯记录"));
    if(directory) save_screen(directory,"history-empty");
    data.valid=false; data.state=GBS_DATA_ERROR; gbs_ui_set_data(&data);
    if(directory) save_screen(directory,"history-error");
    assert(requests==before);
    puts("collections UI: on-demand refresh, pagination, details, missing metrics and stale/error/empty states passed");
}

static void schedule_edit_regressions(const char *directory)
{
    gbs_ui_init(submit,NULL); scene(1); gbs_ui_set_reader(read_data); gbs_ui_set_schedule_submit(submit_schedule);
    gbs_ui_show(GBS_PAGE_SCHEDULE); finish_data(GBS_DATA_SCHEDULE); tap(120,92); click("编辑计划");
    assert(gbs_ui_page()==GBS_PAGE_SCHEDULE_EDIT); unsigned before=requests;
    tap(60,75); assert(gbs_ui_page()==GBS_PAGE_SCHEDULE_ON); tap(90,190); tap(206,190);
    if(directory) save_screen(directory,"schedule-time-edit");
    click("完成"); assert(gbs_ui_page()==GBS_PAGE_SCHEDULE_EDIT);
    tap(120,132); assert(gbs_ui_page()==GBS_PAGE_SCHEDULE_DAYS); tap(38,179);
    if(directory) save_screen(directory,"schedule-days-edit");
    click("完成"); tap(177,187); assert(requests==before);
    if(directory) save_screen(directory,"schedule-edit");
    click("保存计划"); assert(find_text(lv_scr_act(),"确认保存")&&requests==before);
    if(directory) save_screen(directory,"schedule-confirm");
    click("确认保存"); assert(requests==before+1&&pending&&requested_plan.on_minutes==481&&!requested_plan.steam);
    if(directory) save_screen(directory,"schedule-saving");
    finish_schedule(); assert(find_text(lv_scr_act(),"已确认保存"));
    if(directory) save_screen(directory,"schedule-saved");
    click("返回计划"); finish_data(GBS_DATA_SCHEDULE); tap(120,92); click("编辑计划"); tap(64,188);
    click("保存计划"); click("确认保存"); gbs_ui_tick(45000); pending=schedule_pending=false;
    assert(find_text(lv_scr_act(),"结果未确认")&&requests==before+2);
    if(directory) save_screen(directory,"schedule-unknown");
    click("返回计划"); finish_data(GBS_DATA_SCHEDULE); tap(120,92); click("编辑计划"); tap(64,188);
    tap(22,22); assert(find_text(lv_scr_act(),"放弃这次修改？")); click("放弃修改");
    assert(gbs_ui_page()==GBS_PAGE_SCHEDULE_DETAIL);
    click("编辑计划"); tap(64,188);
    gbs_ui_data_t changed=sample_data(GBS_DATA_SCHEDULE); ++changed.items.schedules[0].off_minutes;
    gbs_ui_set_data(&changed); assert(find_text(lv_scr_act(),"计划已变化，请重新打开"));
    click("保存计划"); assert(requests==before+2&&!find_text(lv_scr_act(),"确认保存"));
    if(directory) save_screen(directory,"schedule-conflict");
    memset(&saved_plan,0,sizeof(saved_plan));
    puts("schedule editor: draft-only time/day/toggle edits, explicit confirmation, save readback, conflict, timeout and discard passed");
}

static void pointer_regressions(void)
{
    gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_MACHINE);
    SDL_Event e={0}; e.type=SDL_MOUSEBUTTONDOWN; e.button.button=SDL_BUTTON_LEFT; e.button.x=360; e.button.y=735;
    mouse_event(&e);
    // Coalesced delivery may carry the entire drag in its release position.
    e.type=SDL_MOUSEBUTTONUP; e.button.y=195; mouse_event(&e); paint();
    assert(gbs_ui_page()==GBS_PAGE_MACHINE);
    lv_obj_t *power=find_text(lv_scr_act(),"机器电源"); assert(power);
    lv_area_t bounds; lv_obj_get_coords(power,&bounds); assert(bounds.y1>44&&bounds.y2<280);
    tap(120,(bounds.y1+bounds.y2)/2); assert(gbs_ui_page()==GBS_PAGE_POWER);
    gbs_ui_show(GBS_PAGE_MACHINE);
    e.type=SDL_MOUSEBUTTONDOWN; e.button.button=SDL_BUTTON_RIGHT; e.button.x=360; e.button.y=195; mouse_event(&e);
    e.type=SDL_MOUSEBUTTONUP; mouse_event(&e); assert(gbs_ui_page()==GBS_PAGE_MACHINE);
    puts("pointer: coalesced drag release does not click a row; subsequent tap and left-button filtering passed");
}

#ifdef HUB_EQUIPMENT_SCENE
static void advance_camera(unsigned ms)
{
    for(unsigned t=0;t<ms;t+=20) {
        lv_tick_inc(20);
        if(gbs_scene_step(lv_tick_get())) lv_timer_ready(_lv_disp_get_refr_timer(NULL));
        lv_timer_handler();
    }
    paint();
}

// The ambient light varies even when the amber jets are off.
static bool espresso_stream(uint32_t pixel)
{
    unsigned red=(pixel>>16)&255,blue=pixel&255;
    return red>120 && red>blue+70;
}

/* Same synthetic cup and camera timestamps for all native displays. */
static void workflow_review(const char *directory)
{
    unsigned before=requests;
    gbs_ui_init(submit,NULL);
    scene(1);
    machine.weight=machine.dose1=20;machine.coffee=92.8;machine.steam=127;
    machine.smart_steam_available=true;
    gbs_ui_set_machine(&machine);
    advance_camera(3000); save_screen(directory,"1-ready");
    bridge.job=bridge.recipe_enabled=bridge.recipe_current=true;
    bridge.job_deadline_ms=190000;
    strcpy(bridge.job_id,"synthetic-layout");strcpy(bridge.flow_job_id,bridge.job_id);
    strcpy(bridge.recipe_job_id,bridge.job_id);strcpy(bridge.recipe_phase,"reading");
    strcpy(bridge.phase,"waiting_for_coffee");
    gbs_ui_set_bridge(&bridge);advance_camera(1760);save_screen(directory,"2-reading");
    bridge.recipe_log_valid=true;bridge.recipe_grams=30;
    strcpy(bridge.recipe_phase,"applying");gbs_ui_set_bridge(&bridge);
    advance_camera(2560);save_screen(directory,"3-setting");
    strcpy(bridge.recipe_phase,"applied");gbs_ui_set_bridge(&bridge);
    machine.weight=machine.dose1=30;gbs_ui_set_machine(&machine);
    advance_camera(6400);save_screen(directory,"4-waiting");
    // Sample both jets after native scaling. The camera holds between pours.
#ifdef HUB_AMOLED_175
    const int left=202*WIDTH+335,right=202*WIDTH+352;
#elif defined(HUB_AMOLED_216)
    const int left=197*WIDTH+357,right=197*WIDTH+377;
#else
    const int left=105*WIDTH+178,right=105*WIDTH+188;
#endif
    assert(!espresso_stream(pixels[left]) && !espresso_stream(pixels[right]));
    advance_camera(3500);
    assert(espresso_stream(pixels[left]) && espresso_stream(pixels[right]));
    assert(find_text(lv_scr_act(),"等待本杯结果") && !find_text(lv_scr_act(),"正在萃取"));
    save_screen(directory,"4-pouring");
    advance_camera(4800);
    assert(!espresso_stream(pixels[left]) && !espresso_stream(pixels[right]));
    advance_camera(3900);
    assert(espresso_stream(pixels[left]) && espresso_stream(pixels[right]));
    bridge.pending=true;bridge.answer_deadline_ms=140000;
    bridge.flow_result_valid=true;
    bridge.flow_result_grams=bridge.unconfirmed_grams=30.2;
    bridge.flow_result_seconds=bridge.unconfirmed_seconds=27.7;
    strcpy(bridge.phase,"sending");gbs_ui_set_bridge(&bridge);
    advance_camera(1700);save_screen(directory,"5-sending");
    bridge.job=bridge.pending=false;bridge.successes=1;
    bridge.result_grams=30.2;bridge.result_seconds=27.7;
    strcpy(bridge.phase,"ready");strcpy(bridge.outcome,"success");
    bridge.adjustment_checking=true;
    gbs_ui_set_bridge(&bridge);advance_camera(1420);save_screen(directory,"6-checking");
    bridge.adjustment_checking=false;bridge.grind_um10=1334;bridge.recipe_um10=1350;
    gbs_ui_set_bridge(&bridge);advance_camera(7620);
    assert(find_text(lv_scr_act(),"已调粗 1.6 µm"));
    save_screen(directory,"7-result");
    gbs_ui_show(GBS_PAGE_SETTINGS);save_screen(directory,"8-settings");
    gbs_ui_show(GBS_PAGE_SMART_STEAM);save_screen(directory,"9-steam");
    assert(before==requests);
}
#endif

#ifndef HUB_AMOLED_216
static void lcd_workflow(const char *directory)
{
    unsigned start=requests;
    gbs_ui_init(submit,NULL);
    scene(1);
    advance_camera(3000);
    assert(!gbs_scene_active());
    assert(find_text(lv_scr_act(),"等待磨粉")&&find_text(lv_scr_act(),"目标液重"));
    const char *workflow[]={"磨粉","配方","设定","结果","回传"};
    for(int i=0;i<5;i++) assert(find_text(lv_scr_act(),workflow[i]));
    if(directory) save_screen(directory,"lcd-ready");
    const gbs_ui_page_t pages[]={GBS_PAGE_LINK,GBS_PAGE_MACHINE,GBS_PAGE_CONNECTIONS,GBS_PAGE_SCALE,GBS_PAGE_CONNECTIONS,GBS_PAGE_SETTINGS};
    for(int i=0;i<6;i++) {
        tap(25+38*i,20);assert(gbs_ui_page()==pages[i]);gbs_ui_show(GBS_PAGE_HOME);
    }
    tap(55,250);assert(gbs_ui_page()==GBS_PAGE_COFFEE);gbs_ui_show(GBS_PAGE_HOME);
    tap(173,250);assert(gbs_ui_page()==GBS_PAGE_STEAM);gbs_ui_show(GBS_PAGE_HOME);
    scene(2);
    bridge.recipe_enabled=bridge.recipe_current=true;bridge.recipe_grams=30;
    strcpy(bridge.recipe_phase,"reading");
    gbs_ui_set_bridge(&bridge);advance_camera(1700);
    if(directory) save_screen(directory,"lcd-reading");
    bridge.recipe_log_valid=true;strcpy(bridge.recipe_phase,"applying"); gbs_ui_set_bridge(&bridge);
    advance_camera(2700);
    if(directory) save_screen(directory,"lcd-applying");
    strcpy(bridge.recipe_phase,"applied");gbs_ui_set_bridge(&bridge);
    advance_camera(4800);
    assert(gbs_scene_active() && find_text(lv_scr_act(),"等待本杯结果"));
    if(directory) save_screen(directory,"lcd-wait");
    scene(6);
    bridge.adjustment_checking=true;gbs_ui_set_bridge(&bridge);advance_camera(2200);
    assert(find_text(lv_scr_act(),"正在核对调磨"));
    if(directory) save_screen(directory,"lcd-return");
    bridge.adjustment_checking=false;bridge.grind_um10=1334;bridge.recipe_um10=1350;
    gbs_ui_set_bridge(&bridge);advance_camera(7100);
    assert(!gbs_scene_active() && find_text(lv_scr_act(),"已调粗 1.6 µm"));
    if(directory) save_screen(directory,"lcd-result");
    tap(190,90);paint();
    assert(gbs_ui_page()==GBS_PAGE_LINK && find_text(lv_scr_act(),"已调粗 1.6 µm"));
    if(directory) save_screen(directory,"lcd-receipt");
    gbs_ui_show(GBS_PAGE_HOME);
    bridge.recipe_um10=1314;gbs_ui_set_bridge(&bridge);paint();
    assert(find_text(lv_scr_act(),"已调细 2.0 µm"));
    bridge.recipe_um10=bridge.grind_um10=0;gbs_ui_set_bridge(&bridge);paint();
    assert(find_text(lv_scr_act(),"调磨状态未确认"));
    machine.smart_steam_available=true;gbs_ui_set_machine(&machine);
    gbs_ui_show(GBS_PAGE_SMART_STEAM);paint();
    if(directory) save_screen(directory,"lcd-options");
    tap(76,74);paint();assert(machine.smart_steam.enabled);
    gbs_ui_show(GBS_PAGE_DISPLAY);tap(90,109);paint();
    assert(!find_text(lv_scr_act(),"自动调暗 / 熄屏"));
    tap(90,109);assert(find_text(lv_scr_act(),"自动调暗 / 熄屏"));
    machine.scale_connected=false;machine.scale_battery_last_known=true; machine.scale_battery_last_percent=43;
    gbs_ui_set_machine(&machine);gbs_ui_show(GBS_PAGE_SCALE);paint();
    assert(find_text(lv_scr_act(),"43%"));
    if(directory) save_screen(directory,"lcd-scale");
    gbs_ui_show(GBS_PAGE_HOME);gbs_ui_set_variable_weight(38);paint();
    assert(find_text(lv_scr_act(),"38") && requests==start);
    puts("LCD: camera, acknowledgement, adjustment, standby settings and retained scale reading passed");
}
#endif

static void legacy_self_test(const char *directory)
{
    assert(gbs_ui_dim_enabled());
    scene(1);
    gbs_ui_show(GBS_PAGE_HOME); paint();
    assert(find_text(lv_scr_act(), "2") && find_text(lv_scr_act(), "128° / 128°"));
    if (directory) save_screen(directory, "home-steam-level");
    machine.steam_target = 131; machine.steam = 126; gbs_ui_set_machine(&machine); paint();
    assert(find_text(lv_scr_act(), "3") && find_text(lv_scr_act(), "126° / 131°"));
    bridge.invalid_coffee = bridge.job = true; gbs_ui_set_bridge(&bridge); gbs_ui_show(GBS_PAGE_LINK); paint();
    assert(find_text(lv_scr_act(), "萃取记录异常") && find_text(lv_scr_act(), "本杯未回传"));
    if (directory) save_screen(directory, "link-invalid-coffee");
    scene(1); gbs_ui_show(GBS_PAGE_HOME);
    tap(214,22); assert(gbs_ui_page()==GBS_PAGE_SETTINGS);
    scene(2); assert(gbs_ui_page()==GBS_PAGE_SETTINGS); // Background jobs never navigate.
    gbs_ui_show(GBS_PAGE_HOME);
    for (unsigned i=0; i<8; ++i) {
        tap(120,100); assert(gbs_ui_page()==GBS_PAGE_LINK);
        tap(22,22); assert(gbs_ui_page()==GBS_PAGE_HOME);
    }
    click("36g"); click("40g"); assert(requests==1 && requested==36);
    assert(machine.weight==30); // Accepted commands cannot fill a new selected preset.
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_UNKNOWN); pending=false;
    scene(5); assert(find_text(lv_scr_act(),"设定结果未确认"));
    gbs_ui_show(GBS_PAGE_WEIGHT); tap(193,204);
    machine.weight=machine.dose1=40; ++machine.revision; gbs_ui_set_machine(&machine);
    assert(find_text(lv_scr_act(),"设置已变化，请返回"));
    tap(22,22); assert(find_text(lv_scr_act(),"放弃这次修改？"));
    click("继续编辑"); assert(gbs_ui_page()==GBS_PAGE_WEIGHT);
    tap(22,22); click("放弃修改");
    gbs_ui_show(GBS_PAGE_HOME); scene(0);
    lv_obj_t *preset=find_text(lv_scr_act(),"20"); assert(preset);
    assert(lv_obj_has_state(lv_obj_get_parent(lv_obj_get_parent(preset)),LV_STATE_DISABLED));
    for (unsigned p=0; p<GBS_PAGE_COUNT; ++p) {
        gbs_ui_show((gbs_ui_page_t)p); paint();
        if(directory) { char name[32]; snprintf(name,sizeof(name),"page-%02u",p); save_screen(directory,name); }
    }
    gbs_ui_init(submit,NULL);
    for (unsigned n=0; n<=8; ++n) {
        scene(n); gbs_ui_show(GBS_PAGE_HOME); paint();
        if(directory) { char name[32]; snprintf(name,sizeof(name),"home-%u",n); save_screen(directory,name); }
        gbs_ui_show(GBS_PAGE_LINK);
        if(directory) { char name[32]; snprintf(name,sizeof(name),"link-%u",n); save_screen(directory,name); }
    }
    if(directory) {
        gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_SETTINGS); save_screen(directory,"settings");
        gbs_ui_show(GBS_PAGE_MACHINE); save_screen(directory,"machine");
        gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_WEIGHT); tap(193,204); tap(193,204);
        save_screen(directory,"quick-edit"); tap(120,253); save_screen(directory,"quick-pending");
        machine.weight=machine.dose1=32; ++machine.revision; gbs_ui_set_machine(&machine); gbs_ui_control_result(command_id,GBS_UI_CONTROL_CONFIRMED);
        pending=false; save_screen(directory,"quick-confirmed");
        gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_COFFEE); tap(193,204); save_screen(directory,"boiler");
        machine.steam_target=126; gbs_ui_set_machine(&machine); gbs_ui_show(GBS_PAGE_STEAM); tap(120,210);
        assert(find_text(lv_scr_act(),"应用 2 档")); save_screen(directory,"steam");
        gbs_ui_set_preferences(70,true); gbs_ui_show(GBS_PAGE_DISPLAY); save_screen(directory,"display");
        bridge.active=false; gbs_ui_set_bridge(&bridge); gbs_ui_show(GBS_PAGE_MODE); tap(110,155); save_screen(directory,"mode");
        scene(5); gbs_ui_show(GBS_PAGE_CONNECTIONS); save_screen(directory,"connections");
        scene(6); gbs_ui_show(GBS_PAGE_RECORD); save_screen(directory,"record");
    }
    control_regressions(directory);
    daily_control_regressions(directory);
    pointer_regressions();
    collection_regressions(directory);
    schedule_edit_regressions(directory);
    puts("native UI: navigation, confirmation timeout, stale/rejected steam controls, link colors and all pages passed");
}

#ifdef HUB_AMOLED_216
static bool scale_pending;
static uint32_t scale_started;
static bool scale_read(void *context)
{
    (void)context; ++data_requests; scale_pending=true; scale_started=SDL_GetTicks(); return true;
}
static void assert_idle_refresh(void)
{
    for(unsigned i=0;i<4;++i) { lv_tick_inc(100); lv_timer_handler(); }
    paint();
    unsigned before=flush_count;
    gbs_device_status_t device={.valid=true,.battery_present_known=true,.battery_present=true,
        .battery_percent_known=true,.battery_percent=84,.charging_known=true};
    for(unsigned i=0;i<8;++i) {
        device.observed_ms=10000+i*50;
        gbs_ui_set_machine(&machine); gbs_ui_set_bridge(&bridge); gbs_ui_set_device(&device); gbs_ui_tick(10000+i*50);
        lv_tick_inc(50); lv_timer_handler(); paint();
    }
    if(flush_count!=before) fprintf(stderr,"Idle page %u produced %u flushes\n",gbs_ui_page(),flush_count-before);
    assert(flush_count==before);
}

static void amoled_refresh_test(void)
{
    gbs_ui_init(submit,NULL); scene(1); pending=false;
    const gbs_ui_page_t pages[]={GBS_PAGE_HOME,GBS_PAGE_DISPLAY,GBS_PAGE_WEIGHT,GBS_PAGE_COFFEE,
        GBS_PAGE_STEAM,GBS_PAGE_LINK,GBS_PAGE_RECORD,GBS_PAGE_SCALE,GBS_PAGE_DEVICE_BATTERY};
    for(unsigned i=0;i<sizeof(pages)/sizeof(*pages);++i) { gbs_ui_show(pages[i]); assert_idle_refresh(); }
    gbs_ui_show(GBS_PAGE_HOME); paint();
    lv_obj_t *twenty=lv_obj_get_parent(find_text(lv_scr_act(),"20"));
    lv_obj_t *thirty_button=lv_obj_get_child(lv_scr_act(),lv_obj_get_index(lv_obj_get_parent(twenty))+1);
    lv_obj_t *thirty=lv_obj_get_parent(find_text(thirty_button,"30"));
    lv_color_t selected=lv_obj_get_style_bg_color(thirty,0),unselected=lv_obj_get_style_bg_color(twenty,0);
    assert(selected.full!=unselected.full);
    unsigned before=flush_count; machine.weight=20;machine.coffee=94.2;gbs_ui_set_machine(&machine);paint();
    assert(flush_count>before&&find_text(lv_scr_act(),"94.2°"));
    assert(lv_obj_get_style_bg_color(twenty,0).full==selected.full&&lv_obj_get_style_bg_color(thirty,0).full==unselected.full);
    assert_idle_refresh();
    const unsigned scenes[]={4,5,6,7};
    for(unsigned i=0;i<sizeof(scenes)/sizeof(*scenes);++i) {scene(scenes[i]);assert_idle_refresh();}
    scene(2);bridge.recipe_enabled=true;bridge.recipe_grams=30;strcpy(bridge.recipe_phase,"applying");gbs_ui_set_bridge(&bridge);assert_idle_refresh();
    scene(2);paint();assert(find_text(lv_scr_act(),"02:36"));before=flush_count;
    gbs_ui_tick(11000);paint();assert(flush_count>before&&find_text(lv_scr_act(),"02:35"));
    scene(1);machine.stale=true;gbs_ui_set_machine(&machine);assert_idle_refresh();
    scene(1);gbs_ui_show(GBS_PAGE_WEIGHT);tap(350,340);assert_idle_refresh();
    tap(240,432);gbs_ui_control_result(command_id,GBS_UI_CONTROL_CONFIRMED);pending=false;assert_idle_refresh();
    puts("AMOLED refresh: unchanged native pages submit zero flushes; telemetry, selection and control changes still refresh");
}
#ifdef HUB_EQUIPMENT_SCENE
enum { TEST_OK=0x90c0ff, TEST_SELECTION=0x90c0ff, TEST_OFFLINE=0x718197,
       TEST_LATER=0x91a8c8, TEST_BG=0x081222, TEST_MUTED=0xbad1ed, TEST_CURRENT=0x90c0ff,
       TEST_KEYS=318, TEST_NODE=26, TEST_CY=277 };
#else
enum { TEST_OK=0xa6edc4, TEST_SELECTION=0xe3bb83, TEST_OFFLINE=0x858c86,
       TEST_LATER=0xb9b7ba, TEST_BG=0x101410, TEST_MUTED=0xc0c8bd, TEST_CURRENT=0xffc179,
       TEST_KEYS=299, TEST_NODE=36, TEST_CY=123 };
#endif
static void assert_amoled_preset(unsigned selected)
{
    lv_obj_update_layout(lv_scr_act());
    unsigned found=0;
    for(unsigned i=0;i<lv_obj_get_child_cnt(lv_scr_act());++i) {
        lv_obj_t *button=lv_obj_get_child(lv_scr_act(),i);
        if(lv_obj_get_y(button)!=TEST_KEYS||lv_obj_get_child_cnt(button)!=2) continue;
        int index=(lv_obj_get_x(button)-24)/110;
        if(index<0||index>3) continue;
        lv_obj_t *face=lv_obj_get_child(button,1);
        if((lv_obj_get_style_bg_color(face,0).full==lv_color_hex(TEST_SELECTION).full)!=((unsigned)index==selected))
            fprintf(stderr,"Preset %d selected mismatch: expected %u, flow %s, outcome %s, request %u\n",index,selected,bridge.recipe_phase,bridge.outcome,command_id);
        assert((lv_obj_get_style_bg_color(face,0).full==lv_color_hex(TEST_SELECTION).full)==((unsigned)index==selected));
        ++found;
    }
    assert(found==4);
}
static void assert_scale_percentage(const char *text,uint32_t color)
{
    paint();
    lv_obj_t *reading=find_text(lv_scr_act(),text);
    assert(reading&&lv_obj_get_style_text_color(reading,0).full==lv_color_hex(color).full);
    const lv_font_t *font=lv_obj_get_style_text_font(reading,0);
    assert(lv_obj_get_height(reading)<=font->line_height);
    visible_labels(lv_scr_act());
}
static void assert_amoled_outline(int outlined)
{
    lv_obj_update_layout(lv_scr_act());
    unsigned found=0;
    for(unsigned i=0;i<lv_obj_get_child_cnt(lv_scr_act());++i) {
        lv_obj_t *button=lv_obj_get_child(lv_scr_act(),i);
        if(lv_obj_get_y(button)!=TEST_KEYS||lv_obj_get_child_cnt(button)!=2) continue;
        int index=(lv_obj_get_x(button)-24)/110;
        if(index<0||index>3) continue;
        lv_obj_t *face=lv_obj_get_child(button,1);
        assert((lv_obj_get_style_border_width(face,0)>=2)==(index==outlined));
        ++found;
    }
    assert(found==4);
}
static void assert_amoled_nodes(const char *states)
{
    lv_obj_update_layout(lv_scr_act());
    unsigned found=0,rings=0;
    for(unsigned i=0;i<lv_obj_get_child_cnt(lv_scr_act());++i) {
        lv_obj_t *node=lv_obj_get_child(lv_scr_act(),i);
        if(lv_obj_get_y(node)==TEST_CY-TEST_NODE/2&&lv_obj_get_width(node)==TEST_NODE&&lv_obj_get_height(node)==TEST_NODE) {
            int step=(lv_obj_get_x(node)+TEST_NODE/2-58)/91;assert(step>=0&&step<GBS_FLOW_COUNT);
            assert(lv_obj_get_style_border_width(node,0)==0);
            assert(lv_obj_get_style_bg_color(node,0).full==lv_color_hex(states[step]=='d'?TEST_OK:TEST_BG).full);
            ++found;
        }
        if(lv_obj_check_type(node,&lv_img_class)&&lv_obj_get_y(node)==TEST_CY-TEST_NODE/2-2&&lv_obj_get_width(node)==TEST_NODE+4&&lv_obj_get_height(node)==TEST_NODE+4) {
            int step=(lv_obj_get_x(node)+TEST_NODE/2+2-58)/91;assert(step>=0&&step<GBS_FLOW_COUNT);
            char state=states[step];
            assert(lv_obj_has_flag(node,LV_OBJ_FLAG_HIDDEN)==(state=='d'));
            uint32_t color=state=='d'?TEST_OK:state=='a'?TEST_CURRENT:state=='u'||state=='t'?0xffc179:state=='f'?0xe99d8b:TEST_LATER;
            assert(lv_obj_get_style_img_recolor(node,0).full==lv_color_hex(color).full);++rings;
        }
    }
    assert(found==GBS_FLOW_COUNT&&rings==GBS_FLOW_COUNT);
}
static void amoled_manual_after_receipt_test(const char *directory)
{
    gbs_ui_init(submit,NULL); scene(6); pending=false;
    gbs_ui_set_device_preferences(false,80);
    unsigned count=requests,reads=data_requests;
    click("40g");
    if(directory) save_screen(directory,"manual-after-receipt-pending");
    assert(pending&&requests==count+1&&requested==40);
    assert(find_text(lv_scr_act(),"正在设定液重"));
    assert(!find_text(lv_scr_act(),"本杯已回传")&&!find_text_containing(lv_scr_act(),"37.0s"));
    assert_amoled_preset(4); assert_amoled_outline(3);
    finish_requested();
    assert(find_text(lv_scr_act(),"液重已设定")&&!find_text(lv_scr_act(),"本杯已回传"));
    assert_amoled_preset(3); assert_amoled_outline(-1);
    assert(gbs_ui_take_tone()==GBS_TONE_SUCCESS&&gbs_ui_take_tone()==GBS_TONE_NONE);
    gbs_ui_set_bridge(&bridge); gbs_ui_set_machine(&machine); gbs_ui_tick(11000);
    assert_idle_refresh(); assert_amoled_preset(3); assert_amoled_outline(-1);
    if(directory) save_screen(directory,"manual-after-receipt-confirmed");
    gbs_ui_show(GBS_PAGE_LINK);
    assert(find_text(lv_scr_act(),"已设定")&&!find_text(lv_scr_act(),"收到回执"));
    assert(find_text(lv_scr_act(),"设定已完成")&&!find_text(lv_scr_act(),"设定已完成，本次自动跟随已取消"));
    if(directory) save_screen(directory,"manual-after-receipt-detail");
    gbs_ui_show(GBS_PAGE_HOME);
    bridge.job=true; bridge.job_deadline_ms=190000; bridge.recipe_enabled=true; bridge.recipe_grams=30;
    strcpy(bridge.job_id,"next-cup"); strcpy(bridge.flow_job_id,bridge.job_id); strcpy(bridge.recipe_job_id,bridge.job_id);
    bridge.recipe_current=bridge.recipe_log_valid=true;
    strcpy(bridge.recipe_phase,"applying"); gbs_ui_set_bridge(&bridge);
    assert(find_text(lv_scr_act(),"同步咖啡机")&&!find_text(lv_scr_act(),"液重已设定"));
    assert_amoled_preset(4); assert_amoled_outline(1); assert_amoled_nodes("ddaww");
    if(directory) save_screen(directory,"next-cup-recipe-pending");
    strcpy(bridge.recipe_phase,"applied"); machine.weight=machine.dose1=30; machine.dose_mode=1;
    gbs_ui_set_machine(&machine); gbs_ui_set_bridge(&bridge);
    assert(find_text(lv_scr_act(),"等待本杯结果")); assert_amoled_preset(1); assert_amoled_outline(-1); assert_amoled_nodes("dddaw");
    if(directory) save_screen(directory,"next-cup-recipe-confirmed");
    click("40g"); finish_requested();
    gbs_ui_show(GBS_PAGE_LINK);
    assert(find_text(lv_scr_act(),"设定已完成，本次自动跟随已取消"));
    gbs_ui_show(GBS_PAGE_HOME);
    bridge.job=false; ++bridge.successes; bridge.result_grams=39.9; bridge.result_seconds=26.1;
    bridge.flow_result_valid=true; bridge.flow_result_grams=39.9; bridge.flow_result_seconds=26.1;
    gbs_ui_set_bridge(&bridge);
    assert(find_text(lv_scr_act(),"本杯已回传")&&find_text_containing(lv_scr_act(),"39.9")&&!find_text(lv_scr_act(),"液重已设定"));
    assert(find_text(lv_scr_act(),"调磨状态未确认"));
    assert_amoled_preset(3); assert_amoled_outline(-1);
    click("36g"); gbs_ui_control_result(command_id,GBS_UI_CONTROL_FAILED); pending=false;
    assert(find_text(lv_scr_act(),"液重设定失败")&&!find_text(lv_scr_act(),"本杯已回传"));
    assert_amoled_preset(4); assert_amoled_outline(-1);
    click("20g"); gbs_ui_control_result(command_id,GBS_UI_CONTROL_UNKNOWN); pending=false;
    assert(find_text(lv_scr_act(),"设定结果未确认")&&!find_text(lv_scr_act(),"液重已设定"));
    assert_amoled_preset(4); assert_amoled_outline(-1);
    assert(requests==count+4&&data_requests==reads);
    puts("AMOLED consecutive cups: completed receipt -> manual preset -> next recipe, exact outline state, failures, new receipt and no extra requests passed");
}
static void amoled_cup_tone_test(void)
{
    gbs_ui_init(submit,NULL); scene(1); gbs_ui_set_device_preferences(false,80);
    unsigned controls=requests,reads=data_requests;
    bridge.job=true;bridge.job_deadline_ms=190000;strcpy(bridge.job_id,"cup-one");
    bridge.recipe_enabled=bridge.recipe_current=true;strcpy(bridge.recipe_phase,"waiting");
    gbs_ui_set_bridge(&bridge); assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    gbs_ui_set_bridge(&bridge); assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    bridge.recipe_current=false;strcpy(bridge.recipe_phase,"applied");gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE); // An old recipe is not this cup's success.
    bridge.recipe_current=true;strcpy(bridge.recipe_phase,"applying");gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    strcpy(bridge.recipe_phase,"applied");gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_SUCCESS&&gbs_ui_take_tone()==GBS_TONE_NONE);
    gbs_ui_set_bridge(&bridge);assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    bridge.pending=true;bridge.unconfirmed_grams=29.7;bridge.unconfirmed_seconds=25.656;gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    gbs_ui_set_bridge(&bridge);assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    bridge.job=bridge.pending=false;bridge.successes=1;strcpy(bridge.outcome,"success");gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_SUCCESS&&gbs_ui_take_tone()==GBS_TONE_NONE);
    gbs_ui_set_bridge(&bridge);assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    // Even coalesced snapshots only notify recipe confirmation and final acknowledgement.
    bridge.job=true;bridge.job_deadline_ms+=100000;strcpy(bridge.job_id,"cup-two");gbs_ui_set_bridge(&bridge);
    bridge.job=false;bridge.successes=2;gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_SUCCESS&&gbs_ui_take_tone()==GBS_TONE_SUCCESS);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    // A fast acknowledgement skips result receipt without synthesizing another success cue.
    bridge.job=true;strcpy(bridge.job_id,"cup-three");strcpy(bridge.recipe_phase,"waiting");gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    strcpy(bridge.recipe_phase,"applied");gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_SUCCESS&&gbs_ui_take_tone()==GBS_TONE_NONE);
    bridge.job=false;bridge.successes=3;gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_SUCCESS&&gbs_ui_take_tone()==GBS_TONE_NONE);
    gbs_ui_set_bridge(&bridge);gbs_ui_show(GBS_PAGE_LINK);gbs_ui_show(GBS_PAGE_HOME);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    const char *phases[]={"failed","unconfirmed"};
    for(unsigned i=0;i<2;++i) {
        gbs_ui_init(submit,NULL);scene(1);gbs_ui_set_device_preferences(false,80);
        bridge.job=true;strcpy(bridge.job_id,"cup-fault");bridge.recipe_enabled=bridge.recipe_current=true;
        strcpy(bridge.recipe_phase,phases[i]);gbs_ui_set_bridge(&bridge);
        assert(gbs_ui_take_tone()==GBS_TONE_FAILURE&&gbs_ui_take_tone()==GBS_TONE_NONE);
        gbs_ui_set_bridge(&bridge);assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    }
    // Booting into a cached live job and receiving a measurement are quiet; final receipt still notifies.
    gbs_ui_init(submit,NULL);gbs_ui_set_device_preferences(false,80);
    strcpy(bridge.recipe_phase,"applied");gbs_ui_set_bridge(&bridge);assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    bridge.pending=true;bridge.unconfirmed_grams=20;bridge.unconfirmed_seconds=25;gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    bridge.job=bridge.pending=false;++bridge.successes;strcpy(bridge.outcome,"success");gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_SUCCESS&&gbs_ui_take_tone()==GBS_TONE_NONE);
    bridge.job=true;
    gbs_ui_set_device_preferences(false,0);strcpy(bridge.job_id,"muted-cup");gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE);gbs_ui_set_device_preferences(false,80);gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE); // Enabling sound never replays muted stages.
    bridge.job=false;bridge.pending=false;gbs_ui_set_bridge(&bridge);
    bridge.job=true;gbs_ui_set_bridge(&bridge);assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    assert(controls==requests&&reads==data_requests);
    puts("AMOLED cup cues: two key successes, quiet intermediate stages, fast acknowledgements, failures, deduplication and mute passed");
}

static lv_obj_t *amoled_slider(void)
{
    for(unsigned i=0;i<lv_obj_get_child_cnt(lv_scr_act());++i) {
        lv_obj_t *child=lv_obj_get_child(lv_scr_act(),i);
        if(lv_obj_check_type(child,&lv_slider_class)) return child;
    }
    assert(false);return NULL;
}
static void edit_volume(unsigned volume)
{
    lv_obj_t *slider=amoled_slider();
    assert(lv_slider_get_min_value(slider)==0&&lv_slider_get_max_value(slider)==100);
    lv_slider_set_value(slider,volume,LV_ANIM_OFF);lv_event_send(slider,LV_EVENT_VALUE_CHANGED,NULL);
}
static void amoled_sound_volume_test(const char *directory)
{
    gbs_ui_init(submit,NULL);scene(1);pending=false;reject_submit=false;
    unsigned controls=requests,reads=data_requests,saves=sound_requests;
    assert(gbs_ui_sound_volume()==0&&!gbs_ui_sound_enabled());
    gbs_ui_show(GBS_PAGE_DISPLAY);click("音量");assert(gbs_ui_page()==GBS_PAGE_SOUND);
    assert(find_text(lv_scr_act(),"0%")&&gbs_ui_take_tone()==GBS_TONE_NONE);
    edit_volume(80);
    assert(gbs_ui_sound_volume()==0&&sound_requests==saves&&gbs_ui_take_tone()==GBS_TONE_NONE);
    tap(48,48);click("继续编辑");assert(gbs_ui_page()==GBS_PAGE_SOUND&&lv_slider_get_value(amoled_slider())==80);
    click("保存");
    assert(gbs_ui_sound_volume()==80&&sound_requests==saves+1&&requested_volume==80);
    assert(gbs_ui_take_tone()==GBS_TONE_SUCCESS&&gbs_ui_take_tone()==GBS_TONE_NONE);
    if(directory)save_screen(directory,"amoled-sound-80");
    edit_volume(100);assert(gbs_ui_sound_volume()==80&&sound_requests==saves+1&&gbs_ui_take_tone()==GBS_TONE_NONE);
    assert(!find_text(lv_scr_act(),"已保存")&&find_text(lv_scr_act(),"0% 静音 · 保存后提示"));
    click("保存");assert(gbs_ui_sound_volume()==100&&requested_volume==100);
    assert(gbs_ui_take_tone()==GBS_TONE_SUCCESS&&gbs_ui_take_tone()==GBS_TONE_NONE);
    if(directory)save_screen(directory,"amoled-sound-100");
    edit_volume(0);reject_submit=true;click("保存");reject_submit=false;
    assert(gbs_ui_sound_volume()==100&&find_text(lv_scr_act(),"保存失败，请重试"));
    assert(gbs_ui_take_tone()==GBS_TONE_FAILURE&&gbs_ui_take_tone()==GBS_TONE_NONE);
    click("保存");assert(gbs_ui_sound_volume()==0&&!gbs_ui_sound_enabled()&&requested_volume==0);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE&&find_text(lv_scr_act(),"已静音"));
    if(directory)save_screen(directory,"amoled-sound-muted");
    tap(48,48);assert(gbs_ui_page()==GBS_PAGE_DISPLAY&&find_text(lv_scr_act(),"0%"));
    click("音量");edit_volume(80);saves=sound_requests;tap(48,48);click("放弃修改");
    assert(gbs_ui_page()==GBS_PAGE_DISPLAY&&gbs_ui_sound_volume()==0&&sound_requests==saves);
    gbs_ui_init(submit,NULL);gbs_ui_set_device_preferences(false,80);
    assert(gbs_ui_sound_volume()==80&&gbs_ui_sound_enabled()&&gbs_ui_take_tone()==GBS_TONE_NONE);
    gbs_ui_set_device_preferences(false,101);assert(gbs_ui_sound_volume()==0);
    assert(requests==controls&&data_requests==reads&&!pending);
    puts("AMOLED sound volume: 0/80/100, draft isolation, save failure, discard, quiet restore and no Cloud controls passed");
}

static void assert_boiler_group_centered(const char *coffee,const char *steam)
{
    unsigned units=0;
    for(unsigned i=0;i<lv_obj_get_child_cnt(lv_scr_act());++i) {
        lv_obj_t *unit=lv_obj_get_child(lv_scr_act(),i);
        if(!lv_obj_check_type(unit,&lv_label_class)||strcmp(lv_label_get_text(unit),"分钟"))continue;
        bool right=lv_obj_get_x(unit)>240;lv_obj_t *clock=NULL;
        for(unsigned j=0;j<lv_obj_get_child_cnt(lv_scr_act());++j) {
            lv_obj_t *o=lv_obj_get_child(lv_scr_act(),j);
            if(lv_obj_check_type(o,&lv_img_class)&&lv_obj_get_y(o)==438&&lv_obj_get_width(o)==21&&
               (lv_obj_get_x(o)>240)==right)clock=o;
        }
        assert(clock);
        const lv_font_t *font=lv_obj_get_style_text_font(unit,0);
        int edge=lv_obj_get_x(unit)+lv_txt_get_width("分钟",strlen("分钟"),font,0,LV_TEXT_FLAG_NONE);
        assert(abs(lv_obj_get_x(clock)+edge-2*(right?356:129))<=1);
        lv_obj_t *number=find_text(lv_scr_act(),right?steam:coffee);assert(number);
        assert(lv_obj_get_x(number)-lv_obj_get_x(clock)-lv_obj_get_width(clock)==9);
        assert(lv_obj_get_y(unit)+font->line_height-font->base_line==462);++units;
    }
    assert(units==2);
}

static void amoled_boiler_warmup_test(const char *directory)
{
    gbs_ui_init(submit,NULL); scene(1); pending=false;
    unsigned controls=requests,reads=data_requests;
    int64_t now=time(NULL);
    machine.machine_mode=1; machine.boiler_observed_unix=now;
    machine.coffee_ready_unix=now+270; machine.steam_ready_unix=now+450;
    gbs_ui_set_machine(&machine); gbs_ui_show(GBS_PAGE_HOME); paint();
    lv_obj_t *coffee=find_text(lv_scr_act(),"5"),*steam=find_text(lv_scr_act(),"8");
    assert(coffee&&steam&&lv_obj_get_style_text_color(coffee,0).full==lv_color_hex(TEST_SELECTION).full);
    const lv_font_t *countdown_font=lv_obj_get_style_text_font(coffee,0);
    assert(countdown_font->line_height>=45&&find_text(lv_scr_act(),"咖啡预热")&&find_text(lv_scr_act(),"蒸汽预热"));
    assert_boiler_group_centered("5","8");
    lv_area_t area; lv_obj_get_coords(steam,&area); assert(area.x2<WIDTH&&area.y2<HEIGHT);
    assert_idle_refresh(); if(directory) save_screen(directory,"boiler-warming-both");
    machine.coffee_ready_unix=now+720;gbs_ui_set_machine(&machine);paint();
    assert(find_text(lv_scr_act(),"12"));assert_boiler_group_centered("12","8");
    if(directory)save_screen(directory,"boiler-warming-two-digits");
    machine.coffee_ready_unix=now+1440*60;gbs_ui_set_machine(&machine);paint();
    lv_obj_t *long_estimate=find_text(lv_scr_act(),"1440");assert(long_estimate);
    assert(lv_obj_get_height(long_estimate)<=countdown_font->line_height);
    assert_boiler_group_centered("1440","8");
    visible_labels(lv_scr_act());
    if(directory)save_screen(directory,"boiler-warming-four-digits");
    machine.coffee_ready_unix=now-1; gbs_ui_set_machine(&machine); paint();
    assert(find_text(lv_scr_act(),"/ 93°")&&find_text(lv_scr_act(),"8")&&!find_text(lv_scr_act(),"咖啡预热"));
    assert(lv_obj_get_style_text_font(find_text(lv_scr_act(),"/ 93°"),0)!=countdown_font);
    assert(lv_obj_get_x(find_text(lv_scr_act(),"/ 93°"))==159);
    if(directory) save_screen(directory,"boiler-steam-still-warming");
    machine.steam_enabled_known=true;machine.steam_enabled=false;gbs_ui_set_machine(&machine);paint();
    assert(!find_text(lv_scr_act(),"蒸汽预热"));
    machine.steam_enabled=true;machine.boiler_observed_unix=now-300;gbs_ui_set_machine(&machine);paint();
    assert(!find_text(lv_scr_act(),"蒸汽预热")); assert_idle_refresh();
    if(directory) save_screen(directory,"boiler-estimate-expired");
    machine.boiler_observed_unix=now;machine.stale=true;gbs_ui_set_machine(&machine);paint();
    assert(!find_text(lv_scr_act(),"蒸汽预热"));
    machine.stale=false;machine.steam_ready_unix=0;gbs_ui_set_machine(&machine);paint();
    assert(!find_text(lv_scr_act(),"蒸汽预热")&&requests==controls&&data_requests==reads);
}

static void amoled_scale_history_test(const char *directory)
{
    gbs_ui_init(submit,NULL);scene(1);pending=false;
    machine.scale_battery_last_known=true;machine.scale_battery_last_percent=28;
    machine.scale_battery_last_observed_unix=1792666020;
    const unsigned percentages[]={0,1,100};
    for(unsigned i=0;i<3;++i) {
        char text[16],name[48];snprintf(text,sizeof(text),"%u%%",percentages[i]);
        machine.scale_battery_percent=percentages[i];gbs_ui_set_machine(&machine);
        gbs_ui_show(GBS_PAGE_HOME);assert_scale_percentage(text,percentages[i]<=20?0xffc179:TEST_OK);
        assert(!find_text(lv_scr_act(),"28%"));
        if(directory) {snprintf(name,sizeof(name),"scale-current-%u-home",percentages[i]);save_screen(directory,name);}
        gbs_ui_show(GBS_PAGE_SCALE);assert_scale_percentage(text,percentages[i]<=20?0xffc179:TEST_OK);
        assert(!find_text(lv_scr_act(),"上次电量"));
    }
    gbs_ui_show(GBS_PAGE_HOME);
    gbs_ui_tick(machine.scale_observed_ms+180000);assert_scale_percentage("100%",TEST_OK);
    gbs_ui_tick(machine.scale_observed_ms+300000);assert_scale_percentage("28%",TEST_OFFLINE);
    gbs_ui_tick(10000);
    machine.scale_connected=false;machine.scale_battery_known=false;
    for(unsigned i=0;i<3;++i) {
        char text[16],name[48];snprintf(text,sizeof(text),"%u%%",percentages[i]);
        machine.scale_battery_last_percent=percentages[i];gbs_ui_set_machine(&machine);
        gbs_ui_show(GBS_PAGE_HOME);assert_scale_percentage(text,TEST_OFFLINE);
        if(directory) {snprintf(name,sizeof(name),"scale-history-%u-home",percentages[i]);save_screen(directory,name);}
        gbs_ui_show(GBS_PAGE_SCALE);assert_scale_percentage(text,TEST_OFFLINE);
        assert(find_text(lv_scr_act(),"未连接")&&find_text(lv_scr_act(),"上次电量")&&
               find_text(lv_scr_act(),"上次读取 2026-10-22 10:47 UTC"));
        if(directory) {snprintf(name,sizeof(name),"scale-history-%u-detail",percentages[i]);save_screen(directory,name);}
    }
    machine.scale_battery_last_percent=28;machine.scale_connected=true;
    gbs_ui_set_machine(&machine);assert_scale_percentage("28%",TEST_OFFLINE);
    assert(find_text(lv_scr_act(),"已连接")&&find_text(lv_scr_act(),"上次电量"));
    if(directory)save_screen(directory,"scale-online-history-detail");
    machine.scale_battery_known=true;machine.scale_battery_percent=78;machine.scale_stale=true;
    gbs_ui_set_machine(&machine);gbs_ui_tick(80000);assert_scale_percentage("28%",TEST_OFFLINE);
    assert(find_text(lv_scr_act(),"状态已过期")&&!find_text(lv_scr_act(),"78%"));
    if(directory)save_screen(directory,"scale-stale-history-detail");
    gbs_ui_init(submit,NULL);scene(1);
    machine.scale_connected_known=machine.scale_connected=machine.scale_battery_known=false;
    machine.scale_stale=true;machine.scale_observed_ms=0;
    machine.scale_battery_last_known=true;machine.scale_battery_last_percent=28;
    machine.scale_battery_last_observed_unix=1792666020;
    gbs_ui_set_machine(&machine);gbs_ui_show(GBS_PAGE_HOME);assert_scale_percentage("28%",TEST_OFFLINE);
    assert_idle_refresh();if(directory)save_screen(directory,"scale-coldboot-history-home");
    unsigned before=requests;click("36g");assert(pending&&requests==before+1&&requested==36);
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_UNKNOWN);pending=false;
    gbs_ui_show(GBS_PAGE_SCALE);assert_scale_percentage("28%",TEST_OFFLINE);
    assert(find_text(lv_scr_act(),"状态未知")&&find_text(lv_scr_act(),"上次电量"));
    assert_idle_refresh();if(directory)save_screen(directory,"scale-coldboot-history-detail");
    machine.scale_battery_last_percent=41;machine.scale_battery_last_observed_unix=time(NULL)-180;
    gbs_ui_set_machine(&machine);gbs_ui_show(GBS_PAGE_HOME);assert_scale_percentage("41%",TEST_OK);
    if(directory)save_screen(directory,"scale-recent-battery-disconnected");
    machine.scale_battery_last_percent=15;gbs_ui_set_machine(&machine);assert_scale_percentage("15%",0xffc179);
    machine.scale_battery_last_percent=41;machine.scale_battery_last_observed_unix=time(NULL)-3600;
    gbs_ui_set_machine(&machine);assert_scale_percentage("41%",TEST_OFFLINE);
    machine.scale_battery_last_observed_unix=time(NULL)+60;gbs_ui_set_machine(&machine);assert_scale_percentage("41%",TEST_OFFLINE);
    machine.scale_battery_last_percent=28;gbs_ui_set_machine(&machine);gbs_ui_show(GBS_PAGE_SCALE);

    machine.scale_battery_last_observed_unix=0;gbs_ui_set_machine(&machine);paint();
    assert(find_text(lv_scr_act(),"上次读取时间未知")&&!find_text(lv_scr_act(),"上次读取 2026-10-22 10:47 UTC"));
    if(directory)save_screen(directory,"scale-history-unknown-time-detail");
    machine.scale_battery_last_known=false;gbs_ui_set_machine(&machine);paint();
    assert(!find_text(lv_scr_act(),"28%")&&find_text(lv_scr_act(),"—")&&!find_text(lv_scr_act(),"上次电量"));
    if(directory)save_screen(directory,"scale-no-history-detail");
    machine.scale_battery_last_known=true;machine.scale_battery_last_percent=101;
    gbs_ui_set_machine(&machine);paint();assert(!find_text(lv_scr_act(),"101%")&&find_text(lv_scr_act(),"—"));
    puts("AMOLED scale history: current priority, gray retained battery, 0/1/100%, cold start, unknown time and unchanged refresh passed");
}
static void assert_amoled_image_color(int x,int y,uint32_t color)
{
    lv_obj_update_layout(lv_scr_act());
    unsigned found=0;
    for(unsigned i=0;i<lv_obj_get_child_cnt(lv_scr_act());++i) {
        lv_obj_t *image=lv_obj_get_child(lv_scr_act(),i);
        if(!lv_obj_check_type(image,&lv_img_class)||lv_obj_get_x(image)!=x||lv_obj_get_y(image)!=y)continue;
        assert(lv_obj_get_style_img_recolor(image,0).full==lv_color_hex(color).full);++found;
    }
    assert(found==1);
}
static void assert_amoled_ble_color(uint32_t color)
{
    assert_amoled_image_color(108,23,color);
    assert_amoled_image_color(147,22,color==TEST_OFFLINE?TEST_OFFLINE:0xa6edc4);
}
static void amoled_top_status_clock_test(void)
{
    const uint32_t green=TEST_OK,gray=TEST_OFFLINE;
    gbs_ui_init(submit,NULL);scene(1);paint();
    uint32_t header[WIDTH*78];memcpy(header,pixels,sizeof(header));
    // Reproduce a bridge poll arriving before the independent 250 ms UI tick.
    bridge.observed_ms=10200;gbs_ui_set_bridge(&bridge);paint();
    assert_amoled_image_color(36,23,gray);assert_amoled_image_color(180,23,gray);
    assert(memcmp(header,pixels,sizeof(header))!=0);
    puts("AMOLED clock regression: old snapshot-before-tick order reproduces a gray connected header");
    // Every updated frame needs a current clock after snapshots, including bridge-only polls.
    for(unsigned i=0;i<4;++i) {
        if(i%2==0)bridge.observed_ms=10200+i*500;
        gbs_ui_set_bridge(&bridge);gbs_ui_tick(10250+i*500);paint();
        assert_amoled_image_color(36,23,green);assert_amoled_image_color(180,23,green);
        assert(memcmp(header,pixels,sizeof(header))==0);
    }
    gbs_ui_tick(bridge.observed_ms+14999);paint();
    assert_amoled_image_color(36,23,green);assert_amoled_image_color(180,23,green);
    gbs_ui_tick(bridge.observed_ms+15000);paint();
    assert_amoled_image_color(36,23,gray);assert_amoled_image_color(180,23,gray);
    bridge.observed_ms+=15010;bridge.grinder=false;bridge.cloud=false;bridge.retry_at_ms=0;
    gbs_ui_set_bridge(&bridge);gbs_ui_tick(bridge.observed_ms+1);paint();
    assert_amoled_image_color(36,23,gray);assert_amoled_image_color(180,23,0xffc179);
    bridge.wifi=false;gbs_ui_set_bridge(&bridge);gbs_ui_tick(bridge.observed_ms+2);paint();
    assert_amoled_image_color(180,23,gray);
    puts("AMOLED clock regression: fresh/cached snapshots stay pixel-stable; real disconnect and 15 s expiry remain visible");
}
static void amoled_top_status_test(void)
{
    unsigned controls=requests,reads=data_requests;
    gbs_ui_init(submit,NULL);scene(1);
    assert_amoled_ble_color(TEST_OK);
    machine.ble.subscription=SHOT_SUB_PENDING;gbs_ui_set_machine(&machine);
    assert_amoled_image_color(108,23,TEST_OK);assert_amoled_image_color(147,22,0xffc179);
    machine.ble.subscription=SHOT_SUB_FAILED;gbs_ui_set_machine(&machine);
    assert_amoled_image_color(108,23,TEST_OK);assert_amoled_image_color(147,22,0xf08f83);
    machine.ble.connected=false;strcpy(machine.ble.status,"connecting");gbs_ui_set_machine(&machine);
    assert_amoled_image_color(108,23,0xffc179);assert_amoled_image_color(147,22,TEST_OFFLINE);
    machine.ble.connected=true;machine.ble.subscription=SHOT_SUB_READY;strcpy(machine.ble.status,"ready");
    machine.ble.control_ready=false;gbs_ui_set_machine(&machine);
    assert_amoled_ble_color(0xffc179);
    machine.ble.connected=false;machine.ble.cached_fresh=true;strcpy(machine.ble.status,"disconnected");
    gbs_ui_set_machine(&machine);assert_amoled_ble_color(TEST_OFFLINE);
    machine.ble.connected=machine.ble.control_ready=true;strcpy(machine.ble.status,"ready");
    gbs_ui_set_machine(&machine);gbs_ui_tick(24999);assert_amoled_ble_color(TEST_OK);
    gbs_ui_tick(25000);assert_amoled_ble_color(TEST_OFFLINE);
    assert(find_text(lv_scr_act(),"蓝牙状态未知")&&!find_text_containing(lv_scr_act(),"联动就绪"));
    scene(1);bridge.pairing=true;gbs_ui_set_bridge(&bridge);
    assert_amoled_image_color(36,23,0xf08f83);
    assert_amoled_image_color(322,23,TEST_OK);
    scene(1);bridge.cloud=false;gbs_ui_set_bridge(&bridge);
    assert_amoled_image_color(180,23,0xffc179);
    bridge.wifi=false;gbs_ui_set_bridge(&bridge);
    assert_amoled_image_color(180,23,TEST_OFFLINE);
    assert_amoled_image_color(396,23,TEST_MUTED);
    assert(requests==controls&&data_requests==reads);
    puts("AMOLED top status: BLE evidence, readiness, cached disconnect, 15 s expiry, pairing, cloud and independent battery colors passed");
}
static void amoled_early_cancel_test(void)
{
    unsigned controls=requests,reads=data_requests;
    gbs_ui_init(submit,NULL);scene(2);
    int64_t cancel_started=bridge.job_deadline_ms-10000;
    bridge.pending=bridge.canceling=true;bridge.observed_ms=cancel_started;bridge.answer_deadline_ms=cancel_started+20000;
    gbs_ui_set_bridge(&bridge);gbs_ui_tick(cancel_started);paint();
    assert(find_text(lv_scr_act(),"正在结束任务 · 等待确认")&&find_text(lv_scr_act(),"取消剩余")&&find_text(lv_scr_act(),"00:20"));
    assert(!find_text_containing(lv_scr_act(),"超时"));
    // Crossing the old brew deadline during cancellation cannot change its cause.
    gbs_ui_tick(cancel_started+11000);
    assert(find_text(lv_scr_act(),"正在结束任务 · 等待确认")&&find_text(lv_scr_act(),"取消剩余")&&find_text(lv_scr_act(),"00:09"));
    assert(!find_text_containing(lv_scr_act(),"超时"));
    bridge.observed_ms=cancel_started+11000;gbs_ui_set_bridge(&bridge);
    assert(find_text(lv_scr_act(),"取消剩余")&&find_text(lv_scr_act(),"00:09")&&!find_text_containing(lv_scr_act(),"超时"));
    bridge.observed_ms=200000;gbs_ui_set_bridge(&bridge);gbs_ui_tick(200000);
    assert(find_text(lv_scr_act(),"正在结束任务 · 等待确认")&&!find_text_containing(lv_scr_act(),"超时"));
    bridge.job=bridge.pending=bridge.canceling=false;bridge.job_id[0]=0;strcpy(bridge.outcome,"canceled");
    gbs_ui_set_bridge(&bridge);paint();
    assert(find_text(lv_scr_act(),"本杯已结束 · 本杯未回传")&&find_text(lv_scr_act(),"已结束"));
    assert(!find_text_containing(lv_scr_act(),"超时")&&requests==controls&&data_requests==reads);
    puts("AMOLED early cancel: neutral 20 s closing state remains distinct from a brew timeout after its original deadline");
}
static void amoled_variable_weight_test(const char *directory)
{
    gbs_ui_init(submit,NULL); scene(1); pending=false;
    saved_weight=40; weight_saves=0;
    unsigned controls=requests,reads=data_requests;
    assert(gbs_ui_variable_weight()==40);
    assert(find_text(lv_scr_act(),"20")&&find_text(lv_scr_act(),"30")&&find_text(lv_scr_act(),"36")&&find_text(lv_scr_act(),"40"));
    assert_amoled_preset(1); assert_amoled_outline(-1);
    if(directory)save_screen(directory,"variable-default");
    pointer_event(405,335,true);
    for(unsigned i=0;i<8;++i){lv_tick_inc(100);lv_timer_handler();}
    pointer_event(405,335,false);
    assert(gbs_ui_page()==GBS_PAGE_VARIABLE_WEIGHT&&requests==controls&&!pending);
    machine.weight=machine.dose1=35;++machine.revision;gbs_ui_set_machine(&machine);
    assert(find_text(lv_scr_act(),"40")&&!find_text(lv_scr_act(),"35"));
    tap(350,340); tap(350,340);
    assert(find_text(lv_scr_act(),"42")&&find_text(lv_scr_act(),"应用并记住"));
    if(directory)save_screen(directory,"variable-edit-42");
    tap(240,432);
    assert(pending&&requested==42&&requests==controls+1&&weight_saves==0);
    gbs_ui_show(GBS_PAGE_HOME);paint();
    assert(find_text(lv_scr_act(),"42")&&gbs_ui_variable_weight()==40);
    assert_amoled_preset(4);assert_amoled_outline(3);
    tap(405,335);assert(requests==controls+1);
    gbs_ui_control_result(command_id+1,GBS_UI_CONTROL_CONFIRMED);assert(weight_saves==0);
    finish_requested();
    assert(saved_weight==42&&gbs_ui_variable_weight()==42&&weight_saves==1);
    assert_amoled_preset(3);assert_amoled_outline(-1);
    if(directory)save_screen(directory,"variable-saved-42");
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_CONFIRMED);assert(weight_saves==1);
    const char *fixed[]={"20g","30g","36g"};
    for(unsigned i=0;i<3;++i){click(fixed[i]);finish_requested();assert_amoled_preset(i);assert(saved_weight==42&&weight_saves==1);}
    gbs_ui_show(GBS_PAGE_VARIABLE_WEIGHT);
    assert(find_text(lv_scr_act(),"42")&&!find_text(lv_scr_act(),"已设定"));
    tap(350,340);tap(40,110);
    assert(find_text(lv_scr_act(),"放弃修改"));click("放弃修改");
    assert(gbs_ui_variable_weight()==42&&weight_saves==1);
    const gbs_ui_control_t failures[]={GBS_UI_CONTROL_FAILED,GBS_UI_CONTROL_PARTIAL,GBS_UI_CONTROL_UNKNOWN};
    for(unsigned i=0;i<3;++i) {
        gbs_ui_show(GBS_PAGE_VARIABLE_WEIGHT);tap(350,340);tap(240,432);
        assert(pending&&requested==43);
        gbs_ui_control_result(command_id,failures[i]);pending=false;
        gbs_ui_control_result(command_id,GBS_UI_CONTROL_CONFIRMED);
        gbs_ui_show(GBS_PAGE_HOME);
        assert(saved_weight==42&&gbs_ui_variable_weight()==42&&weight_saves==1);
        assert_amoled_preset(4);assert_amoled_outline(-1);
    }
    gbs_ui_show(GBS_PAGE_VARIABLE_WEIGHT);tap(350,340);tap(240,432);
    reject_weight_save=true;finish_requested();reject_weight_save=false;
    assert(saved_weight==42&&gbs_ui_variable_weight()==42&&weight_saves==1);
    assert(find_text(lv_scr_act(),"保存失败，请重试"));
    controls=requests;
    gbs_ui_init(submit,NULL);gbs_ui_set_variable_weight(saved_weight);scene(1);
    assert(gbs_ui_variable_weight()==42&&find_text(lv_scr_act(),"42"));
    assert(requests==controls&&weight_saves==1&&data_requests==reads);
    assert_amoled_preset(1);assert_amoled_outline(-1);
    if(directory)save_screen(directory,"variable-restored-cloud-selection");
    click("42g");finish_requested();click("42g");finish_requested();
    assert(requests==controls+2&&weight_saves==1);
    bridge.job=true;bridge.recipe_enabled=bridge.recipe_current=bridge.recipe_log_valid=true;
    bridge.recipe_grams=48;bridge.job_deadline_ms=190000;
    strcpy(bridge.job_id,"variable-cup");strcpy(bridge.flow_job_id,bridge.job_id);strcpy(bridge.recipe_job_id,bridge.job_id);
    strcpy(bridge.recipe_phase,"applying");gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_variable_weight()==42&&weight_saves==1&&find_text(lv_scr_act(),"48"));
    assert_amoled_preset(4);assert_amoled_outline(3);
    controls=requests;tap(405,335);assert(requests==controls);
    strcpy(bridge.recipe_phase,"failed");gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_variable_weight()==42&&find_text(lv_scr_act(),"42"));
    assert_amoled_preset(4);assert_amoled_outline(-1);
    strcpy(bridge.recipe_phase,"applied");strcpy(bridge.recipe_job_id,"old-cup");gbs_ui_set_bridge(&bridge);
    assert(weight_saves==1);
    strcpy(bridge.recipe_job_id,bridge.job_id);gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_variable_weight()==48&&saved_weight==48&&weight_saves==2);
    assert_amoled_preset(3);assert_amoled_outline(-1);
    if(directory)save_screen(directory,"variable-recipe-saved-48");
    gbs_ui_show(GBS_PAGE_VARIABLE_WEIGHT);tap(350,340);tap(240,432);finish_requested();
    assert(gbs_ui_variable_weight()==49&&weight_saves==3);
    for(unsigned i=0;i<3;++i){gbs_ui_set_bridge(&bridge);gbs_ui_set_machine(&machine);}
    assert(gbs_ui_variable_weight()==49&&weight_saves==3);
    bridge.job=false;bridge.result_grams=47.8;bridge.result_seconds=28;++bridge.successes;
    gbs_ui_set_bridge(&bridge);assert(gbs_ui_variable_weight()==49&&weight_saves==3);
    bridge.job=true;++bridge.job_deadline_ms;strcpy(bridge.job_id,"fixed-cup");strcpy(bridge.recipe_job_id,bridge.job_id);
    bridge.recipe_grams=36;gbs_ui_set_bridge(&bridge);
    gbs_ui_show(GBS_PAGE_HOME);assert_amoled_preset(2);
    assert(gbs_ui_variable_weight()==49&&weight_saves==3&&data_requests==reads);
    controls=requests;
    gbs_ui_init(submit,NULL);gbs_ui_set_variable_weight(saved_weight);scene(1);
    assert(gbs_ui_variable_weight()==49&&requests==controls&&weight_saves==3);
    assert_amoled_preset(1);assert_amoled_outline(-1);
    puts("AMOLED variable preset: long press, fresh editor snapshot, success-only save, fixed slots, cancel, failure/unknown/partial, NVS rejection, restart, auto recipe, stale job and manual override PASS");
}

static void amoled_current_weight_test(const char *directory)
{
    unsigned controls=requests,reads=data_requests,saves=weight_saves;
    gbs_ui_init(submit,NULL);gbs_ui_set_variable_weight(42);pending=false;
    assert_amoled_preset(4);assert_amoled_outline(-1);
    scene(1);
    assert_amoled_preset(1);assert_amoled_outline(-1);
    assert(gbs_ui_variable_weight()==42);
    if(directory)save_screen(directory,"current-cloud-after-restart");
    const unsigned grams[]={20,30,36,42};
    for(unsigned i=0;i<4;++i) {
        machine.weight=grams[i];machine.dose1=20;machine.dose2=grams[i];machine.dose_mode=2;
        gbs_ui_set_machine(&machine);assert_amoled_preset(i);
    }
    machine.weight=machine.dose1=20;machine.dose_mode=1;
    gbs_ui_set_machine(&machine);assert_amoled_preset(0);
    machine.stale=true;machine.writable=0;bridge.grinder=false;gbs_ui_set_bridge(&bridge);
    gbs_ui_set_machine(&machine);assert_amoled_preset(0);assert_amoled_outline(-1);
    for(unsigned i=0;i<4;++i) {
        lv_obj_t *face=lv_obj_get_parent(find_text(lv_scr_act(),i==0?"20":i==1?"30":i==2?"36":"42"));
        assert(lv_obj_has_state(lv_obj_get_parent(face),LV_STATE_DISABLED));
        tap(75+110*i,345);
    }
    assert(requests==controls);
    if(directory)save_screen(directory,"current-offline-controls-disabled");
    gbs_ui_init(submit,NULL);gbs_ui_set_variable_weight(42);
    assert_amoled_preset(4);
    gbs_ui_set_bridge(&bridge);gbs_ui_set_machine(&machine);assert_amoled_preset(0);
    machine.weight=machine.dose2=42;machine.dose_mode=2;
    gbs_ui_set_machine(&machine);assert_amoled_preset(3);
    if(directory)save_screen(directory,"current-variable-cloud-selection");
    machine.weight=NAN;machine.dose_mode=0;
    gbs_ui_set_machine(&machine);assert_amoled_preset(4);
    machine.weight=30;machine.available=false;
    gbs_ui_set_machine(&machine);assert_amoled_preset(4);
    machine.available=true;machine.stale=false;machine.dose_mode=2;machine.dose2=30;
    bridge.grinder=true;gbs_ui_set_bridge(&bridge);gbs_ui_set_machine(&machine);
    assert_amoled_preset(1);assert_amoled_outline(-1);scene(1);assert_idle_refresh();
    assert(requests==controls&&data_requests==reads&&weight_saves==saves&&gbs_ui_variable_weight()==42);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    puts("AMOLED current weight: Cloud restores selection across restart/offline, dose changes update it, absent data stays neutral, disabled controls and no extra writes/reads PASS");
}

static void amoled_offline_weight_test(const char *directory)
{
    gbs_ui_init(submit,NULL);scene(1);pending=false;saved_weight=40;weight_saves=0;
    unsigned controls=requests,reads=data_requests;
    machine.stale=true;bridge.grinder=false;gbs_ui_set_bridge(&bridge);gbs_ui_set_machine(&machine);
    click("36g");assert(requests==controls+1&&pending&&requested==36);
    assert(find_text(lv_scr_act(),"正在设定液重"));assert_amoled_preset(4);assert_amoled_outline(2);
    if(directory)save_screen(directory,"offline-weight-pending");
    finish_requested();assert(machine.stale&&machine.weight==36);assert_amoled_preset(2);
    assert(find_text(lv_scr_act(),"手动目标 36g · Cloud 已设定"));
    assert(weight_saves==0&&gbs_ui_variable_weight()==40);
    if(directory)save_screen(directory,"offline-weight-confirmed");
    gbs_ui_show(GBS_PAGE_VARIABLE_WEIGHT);tap(350,340);tap(240,432);
    assert(pending&&requested==41&&requests==controls+2);finish_requested();
    assert(saved_weight==41&&weight_saves==1&&gbs_ui_variable_weight()==41);
    gbs_ui_show(GBS_PAGE_HOME);assert_amoled_preset(3);
    click("20g");assert(pending&&requests==controls+3);
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_FAILED);pending=false;
    assert_amoled_preset(4);assert(weight_saves==1&&gbs_ui_variable_weight()==41);
    assert(find_text(lv_scr_act(),"液重设定失败"));
    machine.writable=0;gbs_ui_set_machine(&machine);click("36g");assert(requests==controls+3);
    assert(data_requests==reads);
    puts("AMOLED offline weight: pending/confirmed/failed, variable success-only memory and Cloud-unavailable guard PASS");
}

static void amoled_wake_readiness_test(const char *directory)
{
    gbs_ui_init(submit,NULL);scene(1);pending=false;
    unsigned controls=requests;
    machine.boiler_observed_unix=time(NULL);machine.steam_ready_unix=time(NULL)+480;
    gbs_ui_set_machine(&machine);
    strcpy(bridge.outcome,"canceled");strcpy(bridge.clock_status,"syncing");
    gbs_ui_set_bridge(&bridge);paint();
    assert(find_text(lv_scr_act(),"正在校时")&&!find_text(lv_scr_act(),"本杯已结束"));
    if(directory)save_screen(directory,"wake-clock");
    strcpy(bridge.clock_status,"failed");gbs_ui_set_bridge(&bridge);paint();
    assert(find_text(lv_scr_act(),"校时暂未完成")&&!find_text(lv_scr_act(),"联动已就绪"));
    if(directory)save_screen(directory,"wake-clock-failed");
    strcpy(bridge.clock_status,"synchronized");bridge.cloud=false;gbs_ui_set_bridge(&bridge);paint();
    assert(find_text(lv_scr_act(),"恢复联动中")&&find_text_containing(lv_scr_act(),"等待云端连接"));
    if(directory)save_screen(directory,"wake-cloud");
    bridge.cloud_app_check=true;gbs_ui_set_bridge(&bridge);paint();
    assert(find_text(lv_scr_act(),"云端访问受阻")&&find_text_containing(lv_scr_act(),"请打开官方 App 检查"));
    lv_area_t app_bounds;lv_obj_get_coords(find_text_containing(lv_scr_act(),"请打开官方 App 检查"),&app_bounds);
    assert(app_bounds.y2<281&&app_bounds.x2<307);
    visible_labels(lv_scr_act());
    if(directory)save_screen(directory,"wake-official-app");
    bridge.cloud_policy_required=true;gbs_ui_set_bridge(&bridge);paint();
    assert(find_text(lv_scr_act(),"请确认用户协议")&&find_text_containing(lv_scr_act(),"确认协议后自动恢复"));
    lv_obj_get_coords(find_text_containing(lv_scr_act(),"确认协议后自动恢复"),&app_bounds);
    assert(app_bounds.y2<281&&app_bounds.x2<307);
    visible_labels(lv_scr_act());
    if(directory)save_screen(directory,"wake-policy-required");
    bridge.cloud_policy_required=false;gbs_ui_set_bridge(&bridge);paint();
    assert(find_text(lv_scr_act(),"云端访问受阻")&&!find_text(lv_scr_act(),"请确认用户协议"));
    bridge.wifi=false;gbs_ui_set_bridge(&bridge);paint();
    assert(find_text(lv_scr_act(),"正在恢复网络")&&!find_text(lv_scr_act(),"云端访问受阻"));
    bridge.wifi=true;strcpy(bridge.clock_status,"syncing");gbs_ui_set_bridge(&bridge);paint();
    assert(find_text(lv_scr_act(),"正在校时")&&!find_text(lv_scr_act(),"云端访问受阻"));
    strcpy(bridge.clock_status,"synchronized");bridge.cloud_app_check=false;gbs_ui_set_bridge(&bridge);paint();
    assert(find_text(lv_scr_act(),"恢复联动中")&&!find_text(lv_scr_act(),"云端访问受阻"));
    bridge.cloud=true;bridge.grinder=false;gbs_ui_set_bridge(&bridge);paint();
    assert(find_text_containing(lv_scr_act(),"等待磨豆机连接"));
    bridge.grinder=true;bridge.baseline=true;gbs_ui_set_bridge(&bridge);paint();
    assert(find_text_containing(lv_scr_act(),"正在同步任务状态"));
    bridge.baseline=false;gbs_ui_set_bridge(&bridge);paint();
    lv_obj_t *title=find_text(lv_scr_act(),"联动已就绪");
    lv_obj_t *detail=find_text_containing(lv_scr_act(),"时间已校准");
    assert(title&&detail&&find_text(lv_scr_act(),"蒸汽预热"));
    assert(lv_obj_get_style_text_color(title,0).full==lv_color_hex(TEST_OK).full);
    lv_area_t bounds;lv_obj_get_coords(detail,&bounds);
    assert(bounds.y2<281&&bounds.x2<307);
    visible_labels(lv_scr_act());
    if(directory)save_screen(directory,"wake-ready");
    machine.ble.subscription=SHOT_SUB_PENDING;gbs_ui_set_machine(&machine);paint();
    assert(find_text(lv_scr_act(),"萃取订阅中")&&!find_text(lv_scr_act(),"联动已就绪"));
    if(directory)save_screen(directory,"wake-subscribing");
    machine.ble.subscription=SHOT_SUB_FAILED;gbs_ui_set_machine(&machine);paint();
    title=find_text(lv_scr_act(),"萃取订阅失败");
    assert(title && lv_obj_get_style_text_color(title,0).full==lv_color_hex(0xe99d8b).full);
    assert(find_text(lv_scr_act(),"萃取仪表盘暂不可用") && !find_text(lv_scr_act(),"就绪"));
    assert(find_text(lv_scr_act(),"目标液重"));
    visible_labels(lv_scr_act());
    if(directory)save_screen(directory,"wake-subscription-failed");
    machine.ble.connected=false;gbs_ui_set_machine(&machine);paint();
    assert(find_text(lv_scr_act(),"蓝牙未连接")&&!find_text(lv_scr_act(),"萃取订阅失败"));
    if(directory)save_screen(directory,"wake-ble-offline");
    machine.ble.connected=true;machine.ble.subscription=SHOT_SUB_READY;gbs_ui_set_machine(&machine);paint();
    assert(find_text(lv_scr_act(),"联动已就绪")&&!find_text(lv_scr_act(),"萃取仪表盘暂不可用"));
    machine.ble.subscription=SHOT_SUB_FAILED;gbs_ui_set_machine(&machine);
    assert(!strcmp(bridge.outcome,"canceled")&&gbs_ui_stage(&bridge)==GBS_UI_EXPIRED);
    bridge.cloud_app_check=true;bridge.cloud_policy_required=true;bridge.job=true;bridge.job_deadline_ms=190000;
    strcpy(bridge.flow_job_id,"synthetic-wake-cup");strcpy(bridge.job_id,bridge.flow_job_id);
    gbs_ui_set_bridge(&bridge);paint();
    assert(find_text(lv_scr_act(),"等待本杯结果")&&!find_text(lv_scr_act(),"联动已就绪")&&!find_text(lv_scr_act(),"云端访问受阻")&&!find_text(lv_scr_act(),"请确认用户协议"));
    bridge.job=false;gbs_ui_set_bridge(&bridge);paint();
    assert(find_text(lv_scr_act(),"本杯已结束")&&!find_text(lv_scr_act(),"联动已就绪")&&!find_text(lv_scr_act(),"请确认用户协议"));
    assert(requests==controls);
    puts("AMOLED wake: real clock states, complete readiness, warmup independence, layout and current-cup precedence PASS");
}

static void amoled_self_test(const char *directory)
{
    gbs_ui_init(submit,NULL);scene(1);pending=false;
    machine.smart_steam_available=true;
    machine.smart_steam=(gbs_steam_status_t){.enabled=true,.phase=GBS_STEAM_WAIT_MACHINE};
    gbs_ui_set_machine(&machine);gbs_ui_show(GBS_PAGE_SMART_STEAM);paint();
    assert(find_text(lv_scr_act(),"智能蒸汽")&&find_text(lv_scr_act(),"等待咖啡机开机"));
    if(directory)save_screen(directory,"smart-steam-settings");
    unsigned policy_requests=requests;
    tap(424,133);assert(!machine.smart_steam.enabled&&requests==policy_requests);
    tap(424,133);assert(machine.smart_steam.enabled&&requests==policy_requests);
    gbs_ui_tick(13000);
    gbs_ui_show(GBS_PAGE_HOME);
    machine.smart_steam.phase=GBS_STEAM_APPLYING;gbs_ui_set_machine(&machine);paint();
    assert(find_text(lv_scr_act(),"自动关闭中"));
    if(directory)save_screen(directory,"smart-steam-applying");
    machine.smart_steam.phase=GBS_STEAM_READY;machine.steam_enabled=false;
    gbs_ui_set_machine(&machine);paint();assert(find_text(lv_scr_act(),"蒸汽已关闭"));
    if(directory)save_screen(directory,"smart-steam-morning");
    machine.smart_steam.target=true;machine.steam_enabled=true;gbs_ui_set_machine(&machine);paint();
    assert(find_text(lv_scr_act(),"拿铁 · 蒸汽"));
    if(directory)save_screen(directory,"smart-steam-afternoon");
    for(unsigned phase=GBS_STEAM_CLOCK;phase<=GBS_STEAM_STORAGE;++phase) {
        machine.smart_steam.phase=(gbs_steam_phase_t)phase;
        gbs_ui_set_machine(&machine);gbs_ui_show(GBS_PAGE_SMART_STEAM);paint();
        gbs_ui_show(GBS_PAGE_HOME);paint();
    }
    amoled_offline_weight_test(directory);
    amoled_current_weight_test(directory);
    amoled_variable_weight_test(directory);
    amoled_manual_after_receipt_test(directory);
    gbs_ui_init(submit,NULL); scene(1); pending=false;
    gbs_ui_set_scale_refresh(scale_read);
    assert(!gbs_ui_rotation_auto()&&!gbs_ui_sound_enabled()&&!gbs_ui_dim_enabled());
    paint(); visible_labels(lv_scr_act());
    assert(find_text(lv_scr_act(),"78%")&&find_text(lv_scr_act(),"84%")&&find_text(lv_scr_act(),"30"));
    if(directory) save_screen(directory,"amoled-home");
    const gbs_ui_page_t top_pages[]={GBS_PAGE_LINK,GBS_PAGE_MACHINE,GBS_PAGE_CONNECTIONS,GBS_PAGE_SCALE,GBS_PAGE_DEVICE_BATTERY,GBS_PAGE_SETTINGS};
    unsigned top_controls=requests;
    for(unsigned i=0;i<6;++i) {
        gbs_ui_show(GBS_PAGE_HOME);tap(60+72*i,48);assert(gbs_ui_page()==top_pages[i]);
        tap(48,48);assert(gbs_ui_page()==GBS_PAGE_HOME);
    }
    assert(requests==top_controls);
    tap(420,48); assert(gbs_ui_page()==GBS_PAGE_SETTINGS);
    gbs_ui_show(GBS_PAGE_HOME); tap(276,48); assert(gbs_ui_page()==GBS_PAGE_SCALE);
    unsigned reads=data_requests; click("刷新"); assert(data_requests==reads+1);
    if(directory) save_screen(directory,"amoled-scale");
    machine.scale_connected=false; gbs_ui_set_machine(&machine); paint();
    assert(find_text(lv_scr_act(),"未连接")&&find_text(lv_scr_act(),"—")&&!find_text(lv_scr_act(),"78%"));
    machine.scale_stale=true; gbs_ui_set_machine(&machine); assert(find_text(lv_scr_act(),"状态已过期"));
    if(directory) save_screen(directory,"amoled-scale-stale");
    machine.scale_observed_ms=0;machine.scale_connected_known=false;gbs_ui_set_machine(&machine);assert(find_text(lv_scr_act(),"状态未知"));
    machine.scale_observed_ms=10000;machine.scale_connected_known=true;
    machine.scale_stale=false; machine.scale_connected=true; machine.scale_battery_percent=1;
    gbs_ui_set_machine(&machine); assert(find_text(lv_scr_act(),"1%"));
    gbs_ui_show(GBS_PAGE_HOME); tap(348,48); assert(gbs_ui_page()==GBS_PAGE_DEVICE_BATTERY);
    if(directory) save_screen(directory,"amoled-battery");
    gbs_device_status_t missing={.valid=true,.battery_present_known=true}; gbs_ui_set_device(&missing);
    assert(find_text(lv_scr_act(),"未检测到")&&!find_text(lv_scr_act(),"84%"));
    gbs_device_status_t charging={.valid=true,.battery_present_known=true,.battery_present=true,.battery_percent_known=true,.battery_percent=50,.charging_known=true,.charging=true};
    gbs_ui_set_device(&charging);lv_obj_t *charge=find_text(lv_scr_act(),LV_SYMBOL_CHARGE);assert(charge&&!lv_obj_has_flag(charge,LV_OBJ_FLAG_HIDDEN));
    charging.charging_known=false;gbs_ui_set_device(&charging);charge=find_text(lv_scr_act(),LV_SYMBOL_CHARGE);assert(charge&&lv_obj_has_flag(charge,LV_OBJ_FLAG_HIDDEN));
    gbs_ui_show(GBS_PAGE_ORIENTATION); click("自动旋转"); assert(gbs_ui_rotation_auto());
    gbs_device_status_t rotated={.valid=true,.orientation=GBS_ORIENTATION_USB_TOP}; gbs_ui_set_device(&rotated);
    click("自动旋转"); assert(!gbs_ui_rotation_auto()&&find_text(lv_scr_act(),"USB-C 在上侧"));
    if(directory) save_screen(directory,"amoled-orientation");
    gbs_ui_show(GBS_PAGE_SOUND); edit_volume(80);click("保存"); assert(gbs_ui_sound_enabled());
    assert(gbs_ui_take_tone()==GBS_TONE_SUCCESS&&gbs_ui_take_tone()==GBS_TONE_NONE);
    if(directory) save_screen(directory,"amoled-sound");
    gbs_ui_tick(13000);
    gbs_ui_show(GBS_PAGE_HOME); scene(1); unsigned count=requests;
    machine.scale_connected=false; machine.scale_stale=true; gbs_ui_set_machine(&machine);
    click("36g"); click("40g"); assert(requests==count+1&&requested==36&&machine.weight==30);
    assert(find_text(lv_scr_act(),"正在设定液重")&&!find_text(lv_scr_act(),"液重已设定"));
    assert_amoled_outline(2);
    assert_amoled_preset(4);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    gbs_ui_control_result(command_id+1,GBS_UI_CONTROL_CONFIRMED);
    assert(find_text(lv_scr_act(),"正在设定液重")&&gbs_ui_take_tone()==GBS_TONE_NONE);
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_CONFIRMED); pending=false;
    gbs_ui_set_machine(&machine); gbs_ui_tick(13001); // Refresh must not consume the queued tone.
    assert(find_text(lv_scr_act(),"液重已设定")&&!find_text(lv_scr_act(),"设定结果未确认")&&gbs_ui_take_tone()==GBS_TONE_SUCCESS);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    uint32_t completed_id=command_id;
    gbs_ui_control_result(completed_id,GBS_UI_CONTROL_CONFIRMED);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    assert_amoled_outline(-1);
    assert_amoled_preset(2);
    if(directory) save_screen(directory,"amoled-manual-accepted");
    gbs_ui_show(GBS_PAGE_LINK); paint();
    assert(find_text(lv_scr_act(),"已设定")&&find_text(lv_scr_act(),"设定已完成"));
    assert(lv_obj_get_style_text_color(find_text(lv_scr_act(),"已设定"),0).full==lv_color_hex(TEST_OK).full);
    if(directory) save_screen(directory,"amoled-manual-detail");
    gbs_ui_show(GBS_PAGE_HOME);
    click("40g");
    gbs_ui_control_result(completed_id,GBS_UI_CONTROL_CONFIRMED);
    assert(find_text(lv_scr_act(),"正在设定液重")&&gbs_ui_take_tone()==GBS_TONE_NONE);
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_FAILED); pending=false;
    assert(find_text(lv_scr_act(),"液重设定失败")&&!find_text(lv_scr_act(),"液重已设定")&&gbs_ui_take_tone()==GBS_TONE_FAILURE);
    assert_amoled_outline(-1);
    assert_amoled_preset(4);
    if(directory) save_screen(directory,"amoled-manual-failed");
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_FAILED); assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    click("20g"); gbs_ui_control_result(command_id,GBS_UI_CONTROL_UNKNOWN); pending=false;
    assert(find_text(lv_scr_act(),"设定结果未确认")&&!find_text(lv_scr_act(),"液重设定失败")&&!find_text(lv_scr_act(),"液重已设定")&&gbs_ui_take_tone()==GBS_TONE_FAILURE);
    assert_amoled_outline(-1);
    assert_amoled_preset(4);
    if(directory) save_screen(directory,"amoled-manual-unknown");
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_CONFIRMED);
    assert(find_text(lv_scr_act(),"设定结果未确认")&&gbs_ui_take_tone()==GBS_TONE_NONE);
    count=requests;
    for(unsigned i=0;i<3;++i) {gbs_ui_set_machine(&machine);gbs_ui_set_bridge(&bridge);gbs_ui_tick(14000+i*1000);}
    assert(requests==count&&find_text(lv_scr_act(),"设定结果未确认"));
    click("36g"); gbs_ui_control_result(command_id,GBS_UI_CONTROL_PARTIAL); pending=false;
    assert(gbs_ui_take_tone()==GBS_TONE_FAILURE);
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_CONFIRMED);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    gbs_ui_set_device_preferences(false,0);
    click("20g"); gbs_ui_control_result(command_id,GBS_UI_CONTROL_CONFIRMED); pending=false;
    assert(find_text(lv_scr_act(),"液重已设定")&&gbs_ui_take_tone()==GBS_TONE_NONE);
    gbs_ui_init(submit,NULL); gbs_ui_set_device_preferences(false,80); scene(6);
    assert(gbs_ui_take_tone()==GBS_TONE_NONE); // A startup snapshot is not a new event.
    ++bridge.successes; gbs_ui_set_bridge(&bridge); assert(gbs_ui_take_tone()==GBS_TONE_SUCCESS);
    gbs_ui_set_bridge(&bridge); assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    scene(2); assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    bridge.job=false; strcpy(bridge.outcome,"job_disappeared"); gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_FAILURE);
    scene(2); bridge.job=false; strcpy(bridge.outcome,"delivery_refused"); gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_FAILURE);
    gbs_ui_set_bridge(&bridge); assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    scene(2); bridge.invalid_coffee=true; gbs_ui_set_bridge(&bridge);
    assert(gbs_ui_take_tone()==GBS_TONE_FAILURE);
    gbs_ui_set_bridge(&bridge); assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    scene(2); machine.weight=20;gbs_ui_set_machine(&machine);
    ++bridge.job_deadline_ms; bridge.recipe_enabled=true; bridge.recipe_grams=30; strcpy(bridge.recipe_phase,"applied");
    bridge.recipe_log_valid=true; strcpy(bridge.recipe_job_id,bridge.job_id);
    gbs_ui_set_bridge(&bridge); gbs_ui_show(GBS_PAGE_HOME); paint();
    assert(find_text(lv_scr_act(),"等待本杯结果")&&!find_text(lv_scr_act(),"设定结果未确认")&&gbs_ui_take_tone()==GBS_TONE_SUCCESS);
    assert_amoled_outline(-1);
    assert_amoled_preset(1);
    if(directory) save_screen(directory,"amoled-recipe-accepted");
    gbs_ui_show(GBS_PAGE_LINK); paint();
    assert(find_text(lv_scr_act(),"已同步")&&find_text(lv_scr_act(),"配方设定已完成"));
    assert(lv_obj_get_style_text_color(find_text(lv_scr_act(),"已同步"),0).full==lv_color_hex(TEST_OK).full);
    if(directory) save_screen(directory,"amoled-recipe-detail");
    gbs_ui_show(GBS_PAGE_HOME);
    strcpy(bridge.recipe_phase,"unconfirmed"); gbs_ui_set_bridge(&bridge); paint();
    assert(find_text(lv_scr_act(),"设定结果未确认")&&!find_text(lv_scr_act(),"等待本杯结果")&&gbs_ui_take_tone()==GBS_TONE_NONE);
    assert_amoled_preset(4);
    strcpy(bridge.recipe_phase,"applying"); gbs_ui_set_bridge(&bridge); paint();
    assert(find_text(lv_scr_act(),"同步咖啡机")); if(directory) save_screen(directory,"amoled-recipe-applying");
    strcpy(bridge.recipe_phase,"failed"); gbs_ui_set_bridge(&bridge);
    assert(find_text(lv_scr_act(),"咖啡机设定失败")&&gbs_ui_take_tone()==GBS_TONE_NONE);
    gbs_ui_set_bridge(&bridge); assert(gbs_ui_take_tone()==GBS_TONE_NONE);
    if(directory) save_screen(directory,"amoled-recipe-failed");
    strcpy(bridge.recipe_phase,"applying"); gbs_ui_set_bridge(&bridge);
    click("40g"); assert(pending&&requested==40&&bridge.job);
    assert(find_text(lv_scr_act(),"正在设定液重")&&find_text_containing(lv_scr_act(),"40g"));
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_CONFIRMED); pending=false;
    gbs_ui_show(GBS_PAGE_COFFEE);
    assert(find_text(lv_scr_act(),"93")&&!find_text(lv_scr_act(),"40.0")&&!find_text(lv_scr_act(),"已设定"));
    gbs_ui_show(GBS_PAGE_HOME); ++bridge.job_deadline_ms; gbs_ui_set_bridge(&bridge);
    assert(find_text(lv_scr_act(),"同步咖啡机")&&!find_text(lv_scr_act(),"液重已设定"));
    gbs_ui_init(submit,NULL); scene(4); machine.stale=true; gbs_ui_set_machine(&machine);
    assert(find_text(lv_scr_act(),"回传结果未确认")&&!find_text(lv_scr_act(),"机器状态已过期"));
    if(directory) save_screen(directory,"amoled-unknown-stale-machine");
    gbs_ui_init(submit,NULL); scene(1);
    strcpy(bridge.outcome,"delivery_unknown");strcpy(bridge.flow_job_id,"cold-start-unknown");gbs_ui_set_bridge(&bridge);
    assert(find_text(lv_scr_act(),"回传结果未确认")&&find_text(lv_scr_act(),"结果未确认 · 请查看详情"));
    assert(!find_text_containing(lv_scr_act(),"0.0g")&&!find_text_containing(lv_scr_act(),"0.0s"));
    gbs_ui_init(submit,NULL); scene(2); bridge.recipe_enabled=true; bridge.recipe_grams=30; strcpy(bridge.recipe_phase,"applied");
    gbs_ui_set_bridge(&bridge); gbs_ui_tick(bridge.job_deadline_ms);
    assert(find_text(lv_scr_act(),"正在结束本杯")&&find_text(lv_scr_act(),"00:00")&&!find_text(lv_scr_act(),"本杯已回传"));
    machine.stale=true; gbs_ui_set_machine(&machine); assert(find_text(lv_scr_act(),"正在结束本杯"));
    if(directory) save_screen(directory,"amoled-wait-expired");
    bridge.pending=bridge.canceling=true;bridge.observed_ms=bridge.job_deadline_ms+1;
    bridge.answer_deadline_ms=bridge.observed_ms+20000;bridge.job_deadline_ms=0;
    gbs_ui_set_bridge(&bridge);gbs_ui_tick(bridge.observed_ms);
    assert(find_text(lv_scr_act(),"正在结束本杯")&&find_text(lv_scr_act(),"本杯超时 · 尚无有效结果")&&find_text(lv_scr_act(),"00:00"));
    gbs_ui_init(submit,NULL); scene(1); machine.stale=true;machine.writable=0; gbs_ui_set_machine(&machine);
    count=requests; click("36g"); assert(requests==count); // A lost Cloud channel cannot submit a preset.
    gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_WEIGHT); tap(350,340);
    assert(find_text(lv_scr_act(),"应用 31g")); tap(240,432); assert(requested==31&&pending);
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_CONFIRMED); pending=false;
    assert(find_text(lv_scr_act(),"已设定")&&!find_text(lv_scr_act(),"请求已受理 · 待核对"));
    if(directory) save_screen(directory,"amoled-weight");
    gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_WEIGHT); tap(350,340);
    assert(find_text(lv_scr_act(),"应用 31g")); count=requests;
    tap(40,110); assert(find_text(lv_scr_act(),"放弃这次修改？")&&requests==count);
    click("继续编辑"); assert(gbs_ui_page()==GBS_PAGE_WEIGHT&&find_text(lv_scr_act(),"应用 31g"));
    gbs_ui_toggle_rotation(); assert(gbs_ui_rotation_auto()&&gbs_ui_page()==GBS_PAGE_WEIGHT&&requests==count);
    assert(find_text(lv_scr_act(),"应用 31g")&&find_text(lv_scr_act(),"自动旋转已开启"));
    reject_submit=true; gbs_ui_toggle_rotation(); reject_submit=false;
    assert(gbs_ui_rotation_auto()&&find_text(lv_scr_act(),"保存失败，请重试"));
    gbs_ui_tick(13000); assert(!find_text(lv_scr_act(),"保存失败，请重试"));
    gbs_ui_home_safe(); click("放弃修改"); assert(gbs_ui_page()==GBS_PAGE_HOME&&requests==count&&machine.weight==30);
    gbs_ui_home_safe(); assert(gbs_ui_page()==GBS_PAGE_HOME);
    click("36g"); assert(pending); gbs_ui_show(GBS_PAGE_LINK); gbs_ui_home_safe();
    assert(gbs_ui_page()==GBS_PAGE_HOME&&pending&&gbs_ui_keep_awake());
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_UNKNOWN); pending=false;
    gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_WEIGHT);
    tap(373,340);tap(373,340);count=requests;
    assert(find_text(lv_scr_act(),"应用 32g"));tap(420,48);
    assert(find_text(lv_scr_act(),"放弃这次修改？")&&requests==count);
    click("继续编辑");assert(gbs_ui_page()==GBS_PAGE_WEIGHT&&find_text(lv_scr_act(),"应用 32g"));
    tap(420,48);click("放弃修改");
    assert(gbs_ui_page()==GBS_PAGE_SETTINGS&&requests==count&&machine.weight==30);
    gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_WEIGHT); tap(373,340);count=requests;
    machine.weight=machine.dose1=40;++machine.revision;gbs_ui_set_machine(&machine);
    assert(find_text(lv_scr_act(),"设置已变化，请返回")&&find_text(lv_scr_act(),"应用 31g"));
    tap(240,432);assert(requests==count&&!pending);
    tap(40,110);click("继续编辑");assert(find_text(lv_scr_act(),"应用 31g"));
    tap(40,110);click("放弃修改");assert(requests==count&&machine.weight==40);
    gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_BBW);
    tap(220,236); assert(gbs_ui_page()==GBS_PAGE_DOSE2); tap(350,340);
    assert(find_text(lv_scr_act(),"应用 41g")); tap(240,432);
    assert(pending&&command==GBS_ACTION_DOSE2&&requested==41);
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_UNKNOWN); pending=false;
    gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_STEAM);
    tap(426,110); assert(pending&&command==GBS_ACTION_STEAM_ENABLED&&requested==0);
    gbs_ui_control_result(command_id,GBS_UI_CONTROL_UNKNOWN); pending=false;
    gbs_ui_init(submit,NULL); scene(1); gbs_ui_show(GBS_PAGE_SETTINGS);
    click("显示与声音");assert(gbs_ui_page()==GBS_PAGE_DISPLAY);
    click("音量");assert(gbs_ui_page()==GBS_PAGE_SOUND);edit_volume(80);click("保存");
    assert(gbs_ui_sound_enabled());gbs_ui_take_tone();tap(48,48);
    click("自动调暗 / 熄屏");assert(gbs_ui_page()==GBS_PAGE_DISPLAY);
    click("屏幕亮度");assert(gbs_ui_page()==GBS_PAGE_BRIGHTNESS);
    lv_obj_t *brightness_slider=NULL;
    for(unsigned i=0;i<lv_obj_get_child_cnt(lv_scr_act());++i) {
        lv_obj_t *child=lv_obj_get_child(lv_scr_act(),i);
        if(lv_obj_check_type(child,&lv_slider_class)) brightness_slider=child;
    }
    assert(brightness_slider&&lv_obj_get_style_bg_opa(brightness_slider,LV_PART_MAIN)==LV_OPA_COVER&&
           lv_obj_get_style_bg_opa(brightness_slider,LV_PART_INDICATOR)==LV_OPA_COVER&&
           lv_obj_get_style_bg_opa(brightness_slider,LV_PART_KNOB)==LV_OPA_COVER);
    count=requests;tap(320,270);assert(requests==count&&lv_slider_get_value(brightness_slider)>60);
    if(directory)save_screen(directory,"amoled-brightness");
    gbs_ui_init(submit,NULL);scene(1);gbs_ui_show(GBS_PAGE_PREBREW_ON);
    assert(find_text(lv_scr_act(),"上次设定 2.5 s")&&!find_text(lv_scr_act(),"设置出杯量"));
    gbs_ui_show(GBS_PAGE_PREBREW_OFF);assert(find_text(lv_scr_act(),"上次设定 3.5 s"));
    gbs_ui_init(submit,NULL); scene(1); gbs_ui_set_reader(read_data); gbs_ui_set_schedule_submit(submit_schedule);
    for(unsigned p=0;p<GBS_PAGE_COUNT;++p) {
        gbs_ui_show((gbs_ui_page_t)p); paint();
        if(directory) {char name[40]; snprintf(name,sizeof(name),"amoled-page-%02u",p); save_screen(directory,name);}
    }
    gbs_ui_init(submit,NULL);scene(1);bridge.valid=false;gbs_ui_set_bridge(&bridge);
    assert(find_text(lv_scr_act(),"正在准备联动")&&!find_text(lv_scr_act(),"等待磨粉"));
    bridge.valid=true;bridge.baseline=true;gbs_ui_set_bridge(&bridge);assert(find_text(lv_scr_act(),"正在建立基线"));
    strcpy(bridge.phase,"clock_waiting");gbs_ui_set_bridge(&bridge);assert(find_text(lv_scr_act(),"正在同步时间"));
    scene(7);bridge.flow_result_grams=bridge.unconfirmed_grams=30.2;bridge.flow_result_seconds=bridge.unconfirmed_seconds=27.7;gbs_ui_set_bridge(&bridge);
    assert(find_text_containing(lv_scr_act(),"30.2")&&find_text_containing(lv_scr_act(),"27.7s"));
    bridge.flow_result_grams=bridge.unconfirmed_grams=5000;gbs_ui_set_bridge(&bridge);paint();lv_obj_t *large=find_text_containing(lv_scr_act(),"5000.0");assert(large);
    lv_area_t large_area;lv_obj_get_coords(large,&large_area);
    assert(large_area.x2<WIDTH&&large_area.y2<HEIGHT);visible_labels(lv_scr_act());if(directory)save_screen(directory,"measurement-5000");
    bridge.flow_result_grams=bridge.unconfirmed_grams=30.2;gbs_ui_set_bridge(&bridge);paint();assert(find_text_containing(lv_scr_act(),"30.2"));
    if(directory)save_screen(directory,"measurement-return-30.2");
    gbs_ui_show(GBS_PAGE_RECORD);assert(find_text(lv_scr_act(),"30.2")&&find_text(lv_scr_act(),"27.7"));
    bridge.job=bridge.pending=false;bridge.successes=1;bridge.result_grams=30.2;bridge.result_seconds=27.7;strcpy(bridge.outcome,"success");gbs_ui_set_bridge(&bridge);
    assert(find_text(lv_scr_act(),"收到回执")&&find_text(lv_scr_act(),"30.2"));
    bridge.flow_result_grams=bridge.result_grams=29.4;
    bridge.flow_result_seconds=bridge.result_seconds=82.315;
    bridge.capped_feedback_seconds=65.535;
    gbs_ui_set_bridge(&bridge);
    assert(find_text(lv_scr_act(),"82.315")&&find_text(lv_scr_act(),"回传磨豆机 65.535 s"));
    gbs_ui_show(GBS_PAGE_HOME);
    const char *times="实测 82.315s · 回传 65.535s";
    lv_obj_t *times_label=find_text(lv_scr_act(),times);
    assert(times_label);
    lv_obj_update_layout(lv_scr_act());
    const lv_font_t *times_font=lv_obj_get_style_text_font(times_label,0);
    assert(lv_txt_get_width(times,strlen(times),times_font,0,LV_TEXT_FLAG_NONE)<=lv_obj_get_width(times_label));
    amoled_cup_tone_test();
    amoled_sound_volume_test(directory);
    amoled_boiler_warmup_test(directory);
    amoled_scale_history_test(directory);
    amoled_refresh_test();
    amoled_top_status_test();
    amoled_top_status_clock_test();
    amoled_early_cancel_test();
    amoled_wake_readiness_test(directory);
#ifdef HUB_EQUIPMENT_SCENE
    gbs_ui_init(submit,NULL); scene(1); gbs_ui_set_grinder_follow(true);
    gbs_ui_show(GBS_PAGE_DISPLAY); paint();
    assert(find_text(lv_scr_act(),"跟随磨豆机") && !find_text(lv_scr_act(),"自动调暗 / 熄屏"));
    count=requests;
    reject_submit=true; click("跟随磨豆机"); reject_submit=false;
    assert(!find_text(lv_scr_act(),"自动调暗 / 熄屏"));
    click("跟随磨豆机"); assert(find_text(lv_scr_act(),"自动调暗 / 熄屏"));
    click("跟随磨豆机"); assert(!find_text(lv_scr_act(),"自动调暗 / 熄屏") && requests==count);
    if(directory) save_screen(directory,"mosaico-grinder-follow");
#endif
    puts("AMOLED UI: 480 px pages, merged scale, separate battery, local preferences, stale guards, completed command feedback, event tones and glyph coverage passed");
}
#endif

#ifdef HUB_AMOLED_216
static void visual_review(const char *directory)
{
    gbs_ui_init(submit,NULL); scene(1); pending=false;
    machine.weight=machine.dose1=20; machine.coffee=92.8; machine.coffee_target=93;
    machine.steam=127; machine.steam_target=128; machine.scale_battery_percent=78;
    gbs_ui_set_machine(&machine); gbs_ui_show(GBS_PAGE_HOME); save_screen(directory,"ready");
    bridge.job=true; bridge.job_deadline_ms=173000; bridge.recipe_enabled=true; bridge.recipe_grams=30;
    bridge.recipe_current=bridge.recipe_log_valid=true;
    strcpy(bridge.job_id,"synthetic-review-cup");strcpy(bridge.flow_job_id,bridge.job_id);strcpy(bridge.recipe_job_id,bridge.job_id);
    strcpy(bridge.recipe_phase,"applying"); gbs_ui_set_bridge(&bridge); save_screen(directory,"setting");
    gbs_ui_show(GBS_PAGE_LINK);save_screen(directory,"link-setting");strcpy(bridge.recipe_phase,"applied");gbs_ui_set_bridge(&bridge);save_screen(directory,"link-accepted");
    gbs_ui_show(GBS_PAGE_HOME);save_screen(directory,"accepted");
    gbs_ui_show(GBS_PAGE_WEIGHT);for(int i=0;i<12;++i)tap(350,325);save_screen(directory,"quick");
    gbs_ui_show(GBS_PAGE_COFFEE);save_screen(directory,"coffee");
    gbs_ui_show(GBS_PAGE_STEAM);save_screen(directory,"steam");
    const gbs_ui_page_t pages[]={GBS_PAGE_SETTINGS,GBS_PAGE_DISPLAY,GBS_PAGE_ORIENTATION,GBS_PAGE_SCALE,GBS_PAGE_DEVICE_BATTERY,GBS_PAGE_CONNECTIONS};
    const char *names[]={"settings","display","orientation","scale","device-battery","connections"};
    for(unsigned i=0;i<sizeof(pages)/sizeof(*pages);++i){gbs_ui_show(pages[i]);save_screen(directory,names[i]);}
    gbs_ui_show(GBS_PAGE_RECORD);save_screen(directory,"record-empty");
    bridge.pending=bridge.flow_result_valid=true;bridge.flow_result_grams=bridge.unconfirmed_grams=30.2;bridge.flow_result_seconds=bridge.unconfirmed_seconds=27.7;bridge.answer_deadline_ms=100000;gbs_ui_set_bridge(&bridge);save_screen(directory,"record-pending");
    gbs_ui_show(GBS_PAGE_HOME);save_screen(directory,"sending");
    bridge.job=bridge.pending=false;bridge.successes=1;bridge.result_grams=30.2;bridge.result_seconds=27.7;strcpy(bridge.outcome,"success");gbs_ui_set_bridge(&bridge);save_screen(directory,"received");
    gbs_ui_show(GBS_PAGE_RECORD);save_screen(directory,"record-received");
    gbs_ui_set_reader(read_data);gbs_ui_set_schedule_submit(submit_schedule);
    gbs_ui_show(GBS_PAGE_COFFEES);finish_data(GBS_DATA_HISTORY);save_screen(directory,"history");tap(200,154);save_screen(directory,"history-detail");
    gbs_ui_show(GBS_PAGE_SCHEDULE);finish_data(GBS_DATA_SCHEDULE);save_screen(directory,"schedule");tap(200,154);save_screen(directory,"schedule-detail");
    tap(240,424);save_screen(directory,"schedule-edit");
    gbs_ui_show(GBS_PAGE_SCHEDULE_ON);save_screen(directory,"schedule-on");
    gbs_ui_show(GBS_PAGE_SCHEDULE_OFF);save_screen(directory,"schedule-off");
    gbs_ui_show(GBS_PAGE_SCHEDULE_DAYS);save_screen(directory,"schedule-days");
    const unsigned percentages[]={0,1,20,50,84,100};
    gbs_device_status_t device={.valid=true,.battery_present_known=true,.battery_present=true,.battery_percent_known=true,.charging_known=true};
    for(unsigned i=0;i<6;++i){char name[48];device.battery_percent=percentages[i];gbs_ui_set_device(&device);gbs_ui_show(GBS_PAGE_HOME);snprintf(name,sizeof(name),"battery-%u",percentages[i]);save_screen(directory,name);}
    device.battery_percent_known=false;gbs_ui_set_device(&device);save_screen(directory,"battery-unknown");
    device.battery_present=false;gbs_ui_set_device(&device);save_screen(directory,"battery-absent");
    device.battery_present=device.battery_percent_known=device.charging=true;device.battery_percent=50;gbs_ui_set_device(&device);save_screen(directory,"battery-charging");gbs_ui_show(GBS_PAGE_DEVICE_BATTERY);save_screen(directory,"battery-charging-detail");
    machine.scale_battery_percent=1;gbs_ui_set_machine(&machine);gbs_ui_show(GBS_PAGE_SCALE);save_screen(directory,"scale-1");machine.scale_battery_percent=100;gbs_ui_set_machine(&machine);save_screen(directory,"scale-100");
    machine.scale_stale=true;gbs_ui_set_machine(&machine);gbs_ui_tick(80000);save_screen(directory,"scale-stale");
    gbs_ui_init(submit,NULL);scene(1);bridge.valid=false;gbs_ui_set_bridge(&bridge);save_screen(directory,"coldboot");
    bridge.valid=true;bridge.baseline=true;gbs_ui_set_bridge(&bridge);save_screen(directory,"baseline");strcpy(bridge.phase,"clock_waiting");gbs_ui_set_bridge(&bridge);save_screen(directory,"clock");
    scene(4);save_screen(directory,"unknown-ready");gbs_ui_show(GBS_PAGE_LINK);save_screen(directory,"unknown-ready-detail");
    scene(1);strcpy(bridge.outcome,"interrupted_by_restart");gbs_ui_set_bridge(&bridge);gbs_ui_show(GBS_PAGE_HOME);save_screen(directory,"interrupted-ready");
    gbs_ui_init(submit,NULL);scene(1);pending=false;
    machine.weight=machine.dose1=20;machine.coffee=92.8;machine.steam=127;gbs_ui_set_machine(&machine);
    bridge.job=true;bridge.job_deadline_ms=173000;bridge.recipe_enabled=true;bridge.recipe_grams=30;
    strcpy(bridge.recipe_phase,"reading");gbs_ui_set_bridge(&bridge);save_screen(directory,"reading");
    strcpy(bridge.recipe_phase,"failed");gbs_ui_set_bridge(&bridge);save_screen(directory,"failed");
    bridge.recipe_enabled=false;gbs_ui_set_bridge(&bridge);save_screen(directory,"waiting");
    gbs_ui_tick(173000);save_screen(directory,"timeout");
    scene(5);save_screen(directory,"offline");
    scene(1);machine.stale=true;gbs_ui_set_machine(&machine);save_screen(directory,"stale");
    scene(1);machine.scale_connected=false;gbs_ui_set_machine(&machine);save_screen(directory,"scale-off-home");
    scene(1);click("36g");save_screen(directory,"manual");pending=false;
    gbs_ui_init(submit,NULL);scene(1);gbs_ui_set_device_preferences(true,0);gbs_ui_show(GBS_PAGE_ORIENTATION);save_screen(directory,"orientation-auto");
}

static void approved_reset(void)
{
    gbs_ui_init(submit,NULL); scene(1); pending=false;
    machine.weight=machine.dose1=20; machine.coffee=92.8; machine.steam=127;
    machine.ble.valid=machine.ble.configured=machine.ble.connected=machine.ble.control_ready=true;
    machine.ble.subscription=SHOT_SUB_READY;machine.ble.observed_ms=10000;
    gbs_ui_set_machine(&machine);
}

static void approved_job(void)
{
    bridge.job=true; bridge.recipe_enabled=bridge.recipe_current=true;
    bridge.job_deadline_ms=190000; bridge.recipe_grams=0;
    strcpy(bridge.job_id,"synthetic-approved-cup");
    strcpy(bridge.flow_job_id,bridge.job_id); strcpy(bridge.recipe_job_id,bridge.job_id);
    strcpy(bridge.recipe_phase,"reading"); strcpy(bridge.phase,"waiting_for_coffee");
    gbs_ui_set_bridge(&bridge);
}

static void approved_recipe(const char *phase)
{
    bridge.recipe_log_valid=true; bridge.recipe_grams=30;
    strcpy(bridge.recipe_phase,phase); gbs_ui_set_bridge(&bridge);
    if(!strcmp(phase,"applied")) {
        machine.weight=machine.dose1=30; gbs_ui_set_machine(&machine);
    }
}

static void approved_result(void)
{
    bridge.pending=true; bridge.job_deadline_ms=0; bridge.answer_deadline_ms=170000;
    bridge.flow_result_valid=true; bridge.flow_result_grams=bridge.unconfirmed_grams=30.2;
    bridge.flow_result_seconds=bridge.unconfirmed_seconds=27.7;
    strcpy(bridge.phase,"sending"); gbs_ui_set_bridge(&bridge);
}

static void approved_frame(const char *directory,const char *name,int64_t now)
{
    static const struct {const char *name,*title,*timer;const char *nodes;} expected[]={
        {"01-ready","等待磨粉",NULL,"wwwww"},
        {"02-read-recipe","读取配方中","02:58","wawww"},
        {"03-apply-recipe","同步咖啡机","02:52","ddaww"},
        {"04-wait-result","等待本杯结果","02:43","dddaw"},
        {"05-send-result","回传磨豆机","01:58","dddda"},
        {"06-complete","本杯已回传",NULL,"ddddd"},
        {"07-recipe-failed","配方读取失败","02:45","wfwww"},
        {"08-setting-failed","咖啡机设定失败","02:42","ddfww"},
        {"09-setting-unknown","设定结果未确认","02:42","dduww"},
        {"10-delivery-unknown","回传结果未确认",NULL,"ddddu"},
        {"11-timeout-closing","正在结束本杯","00:00","dddtw"},
        {"12-timeout-ended","本杯已结束",NULL,"dddtw"},
        {"13-editor","出杯量",NULL,NULL}
    };
    bridge.observed_ms=now; machine.ble.observed_ms=now;
    machine.scale_observed_ms=now; gbs_ui_set_machine(&machine); gbs_ui_set_bridge(&bridge);
    gbs_device_status_t device={.valid=true,.battery_present_known=true,.battery_present=true,
        .battery_percent_known=true,.battery_percent=84,.charging_known=true,.observed_ms=now};
    gbs_ui_set_device(&device);
    gbs_ui_tick(now);
#ifdef HUB_EQUIPMENT_SCENE
    // Advance the actual LVGL clock across stage boundaries. A single
    // future timestamp can leave the following snapshot in the old shot.
    bool waiting=!strcmp(name,"04-wait-result");
    for(int i=0;i<(waiting?48:90) && gbs_scene_active();i++) {
        lv_tick_inc(100);
        gbs_scene_step(lv_tick_get());
    }
    if(waiting) {
        assert(gbs_scene_active());
        paint();
        save_screen(directory,"04-wait-cup");
        // Keep synthetic job time fixed while the illustration advances.
        for(int i=0;i<36;i++) {
            lv_tick_inc(100);
            gbs_scene_step(lv_tick_get());
        }
    }
#endif
    paint(); visible_labels(lv_scr_act());
    unsigned index=0;
    while(index<sizeof(expected)/sizeof(*expected)&&strcmp(expected[index].name,name))++index;
    assert(index<sizeof(expected)/sizeof(*expected));
    assert(find_text(lv_scr_act(),expected[index].title));
    if(expected[index].timer)assert(find_text(lv_scr_act(),expected[index].timer));
    if(expected[index].nodes)assert_amoled_nodes(expected[index].nodes);
    save_screen(directory,name);
}

#ifdef HUB_EQUIPMENT_SCENE
/* Advance LVGL independently of the synthetic job deadline. */
static unsigned run_motion(unsigned duration)
{
    unsigned frames=0;
    for(unsigned t=0;t<duration;t+=10) {
        lv_tick_inc(10);
        if(gbs_scene_step(lv_tick_get())) ++frames;
        lv_timer_handler();
    }
    paint();
    return frames;
}

static void trajectory_test(void)
{
    unsigned controls=requests,reads=data_requests;
    approved_reset();
    paint();
    lv_obj_t *view=lv_obj_get_child(lv_scr_act(),-1);
    assert(lv_obj_check_type(view,&lv_img_class));
    approved_job();
    assert(run_motion(490)==15 && gbs_scene_active());
    uint32_t previous=pixels[171*WIDTH+353];
    approved_recipe("applying");
    assert(lv_obj_get_child(lv_scr_act(),-1)==view);
    assert(!gbs_scene_step(lv_tick_get())); // Early recipe cannot cut the grinder move.
    paint();
    assert(pixels[171*WIDTH+353]==previous);
    assert(run_motion(3100)>60 && gbs_scene_active());
    approved_recipe("applied");
    assert(find_text(lv_scr_act(),"等待本杯结果")); // Text is never held for the camera.
    assert(run_motion(5200)>125 && gbs_scene_active());
    uint32_t midway=pixels[115*WIDTH+360];
    assert(run_motion(1500)>20 && gbs_scene_active());
    uint32_t paddle=pixels[115*WIDTH+360];
    assert(paddle!=midway);
    const int left=197*WIDTH+357,right=197*WIDTH+377;
    assert(!espresso_stream(pixels[left]) && !espresso_stream(pixels[right]));
    assert(run_motion(4000)==100 && gbs_scene_active());
    assert(pixels[115*WIDTH+360]==paddle);
    assert(espresso_stream(pixels[left]) && espresso_stream(pixels[right]));
    assert(find_text(lv_scr_act(),"等待本杯结果") && !find_text(lv_scr_act(),"正在萃取"));
    gbs_ui_tick(27000); paint();
    assert(find_text(lv_scr_act(),"02:43"));
    previous=pixels[left];
    tap(420,48);
    assert(!gbs_scene_active() && run_motion(800)==0);
    tap(48,48); paint();
    assert(gbs_ui_page()==GBS_PAGE_HOME && gbs_scene_active() && pixels[left]==previous);
    run_motion(4800);
    assert(pixels[115*WIDTH+360]==paddle);
    assert(!espresso_stream(pixels[left]) && !espresso_stream(pixels[right]));
    run_motion(3900);
    assert(pixels[115*WIDTH+360]==paddle);
    assert(espresso_stream(pixels[left]) && espresso_stream(pixels[right]));
    assert(find_text(lv_scr_act(),"等待本杯结果") && requests==controls && data_requests==reads);
    previous=pixels[171*WIDTH+353];

    uint32_t jet_left=pixels[left],jet_right=pixels[right];
    // A direct receipt with no intervening "sending" is the usual fast path.
    bridge.job=bridge.pending=bridge.recipe_current=false; bridge.job_id[0]=0;
    bridge.successes=1; bridge.result_grams=19.4; bridge.result_seconds=62.515;
    bridge.flow_result_valid=true; bridge.flow_result_grams=19.4; bridge.flow_result_seconds=62.515;
    strcpy(bridge.phase,"ready"); strcpy(bridge.outcome,"success");
    bridge.adjustment_checking=true;
    gbs_ui_set_bridge(&bridge);
    assert(gbs_scene_step(lv_tick_get())); paint();
    assert(pixels[171*WIDTH+353]==previous);
    assert(pixels[left]==jet_left && pixels[right]==jet_right);
    assert(find_text(lv_scr_act(),"本杯已回传") && find_text(lv_scr_act(),"正在核对调磨"));
    run_motion(240);
    bridge.adjustment_checking=false;
    bridge.grind_um10=1334; bridge.recipe_um10=2031;
    gbs_ui_set_bridge(&bridge); paint();
    assert(find_text(lv_scr_act(),"已调粗 69.7 µm") && find_text_containing(lv_scr_act(),"目标 203.1"));
    assert(run_motion(4050)>110 && gbs_scene_active());
    assert(run_motion(4400)>105 && !gbs_scene_active());
    gbs_ui_set_bridge(&bridge); paint();
    unsigned count=flush_count;
    assert(run_motion(400)==0 && count==flush_count);
    // Reopening a completed cup must neither rewind nor replay the receipt.
    previous=pixels[171*WIDTH+353];
    tap(420,48);
    assert(gbs_ui_page()==GBS_PAGE_SETTINGS && !gbs_scene_active());
    lv_tick_inc(750);
    tap(48,48);
    paint();
    assert(gbs_ui_page()==GBS_PAGE_HOME && !gbs_scene_active());
    assert(pixels[171*WIDTH+353]==previous && run_motion(200)==0);

    // New cup, then a failed readback halfway through the move to the dial.
    approved_job();
    assert(gbs_scene_active() && !find_text(lv_scr_act(),"已调粗 69.7 µm"));
    run_motion(800);
    gbs_scene_select(SCENE_CHECKING,0);
    run_motion(4890);
    previous=pixels[171*WIDTH+353];
    gbs_scene_select(SCENE_UNKNOWN,0);
    assert(gbs_scene_step(lv_tick_get())); paint();
    assert(pixels[171*WIDTH+353]==previous);
    assert(run_motion(1600)>40 && !gbs_scene_active());
    gbs_scene_select(SCENE_WAIT,0);
    assert(run_motion(3300)>90 && gbs_scene_active());
    previous=pixels[171*WIDTH+353];
    approved_result();
    assert(gbs_scene_active() && gbs_scene_step(lv_tick_get()));
    paint();
    assert(pixels[171*WIDTH+353]==previous);
    run_motion(710);
    assert(pixels[171*WIDTH+353]!=previous);
    previous=pixels[171*WIDTH+353];
    tap(420,48);
    assert(gbs_ui_page()==GBS_PAGE_SETTINGS && !gbs_scene_active());
    lv_tick_inc(80);
    assert(!gbs_scene_step(lv_tick_get()));
    tap(48,48);
    paint();
    assert(gbs_ui_page()==GBS_PAGE_HOME && gbs_scene_active());
    assert(pixels[171*WIDTH+353]==previous);
    assert(requests==controls && data_requests==reads);
    puts("Equipment motion: medium framing, cup loop, pullback, direct ack, dial, interruption and navigation passed");
}
#endif

static void approved_review(const char *directory)
{
    unsigned controls=requests,reads=data_requests;
    approved_reset(); approved_frame(directory,"01-ready",10000);
    approved_job(); approved_frame(directory,"02-read-recipe",12000);
    approved_recipe("applying"); approved_frame(directory,"03-apply-recipe",18000);
    approved_recipe("applied"); approved_frame(directory,"04-wait-result",27000);
    approved_result(); approved_frame(directory,"05-send-result",52000);
    bridge.job=bridge.pending=bridge.recipe_current=false; bridge.job_id[0]=0;
    bridge.successes=1; bridge.result_grams=30.2; bridge.result_seconds=27.7;
    strcpy(bridge.outcome,"success"); approved_frame(directory,"06-complete",53000);
#ifdef HUB_EQUIPMENT_SCENE
    assert(find_text(lv_scr_act(),"调磨状态未确认"));
    bridge.adjustment_checking=true;
    gbs_ui_set_bridge(&bridge); paint(); visible_labels(lv_scr_act());
    assert(find_text(lv_scr_act(),"正在核对调磨"));
    save_screen(directory,"adjustment-checking");
    bridge.adjustment_checking=false;
    bridge.grind_um10=1320; bridge.recipe_um10=1336;
    bridge.result_grams=bridge.flow_result_grams=19.4;
    bridge.result_seconds=bridge.flow_result_seconds=32.157;
    machine.weight=machine.dose1=20; machine.dose_mode=1; gbs_ui_set_machine(&machine);
    gbs_ui_set_bridge(&bridge); paint(); visible_labels(lv_scr_act());
    assert(find_text(lv_scr_act(),"已调粗 1.6 µm") && !find_text(lv_scr_act(),"调磨状态未确认"));
    save_screen(directory,"adjustment-coarser");
    gbs_ui_show(GBS_PAGE_LINK); paint(); visible_labels(lv_scr_act());
    assert(find_text(lv_scr_act(),"132.0") && find_text(lv_scr_act(),"133.6"));
    save_screen(directory,"adjustment-link");
    gbs_ui_show(GBS_PAGE_RECORD); paint(); visible_labels(lv_scr_act());
    assert(find_text_containing(lv_scr_act(),"实磨 132.0 µm"));
    save_screen(directory,"adjustment-record");
    gbs_ui_show(GBS_PAGE_HOME);
    bridge.grind_um10=1641; bridge.recipe_um10=1316;
    bridge.result_seconds=bridge.flow_result_seconds=19.43;
    gbs_ui_set_bridge(&bridge); gbs_scene_step(lv_tick_get()+5000); paint(); visible_labels(lv_scr_act());
    assert(find_text(lv_scr_act(),"已调细 32.5 µm"));
    save_screen(directory,"adjustment-finer");
    bridge.recipe_um10=bridge.grind_um10;
    gbs_ui_set_bridge(&bridge); paint(); visible_labels(lv_scr_act());
    assert(find_text(lv_scr_act(),"间距未变"));
    save_screen(directory,"adjustment-unchanged");
    approved_job();
    assert(!find_text(lv_scr_act(),"间距未变"));
    assert(requests==controls&&data_requests==reads);
#endif

    approved_reset(); approved_job(); strcpy(bridge.recipe_phase,"failed");
    approved_frame(directory,"07-recipe-failed",25000);
    approved_reset(); approved_job(); approved_recipe("applying"); approved_recipe("failed");
    approved_frame(directory,"08-setting-failed",28000);
    approved_reset(); approved_job(); approved_recipe("applying"); approved_recipe("unconfirmed");
    approved_frame(directory,"09-setting-unknown",28000);
    approved_reset(); approved_job(); approved_recipe("applied"); approved_result();
    bridge.job=bridge.pending=bridge.recipe_current=false; bridge.job_id[0]=0;
    strcpy(bridge.outcome,"delivery_unknown"); approved_frame(directory,"10-delivery-unknown",53000);
    approved_reset(); approved_job(); approved_recipe("applied");
    bridge.pending=bridge.canceling=true; bridge.job_deadline_ms=0; bridge.answer_deadline_ms=210000;
    approved_frame(directory,"11-timeout-closing",190000);
    bridge.job=bridge.pending=bridge.canceling=bridge.recipe_current=false; bridge.job_id[0]=0;
    strcpy(bridge.outcome,"canceled"); approved_frame(directory,"12-timeout-ended",210000);

    approved_reset(); machine.weight=machine.dose1=30; gbs_ui_set_machine(&machine);
    gbs_ui_show(GBS_PAGE_WEIGHT); tap(373,340); tap(373,340);
    assert(find_text(lv_scr_act(),"应用 32g")); approved_frame(directory,"13-editor",10000);
    assert(requests==controls&&data_requests==reads);
#ifdef HUB_EQUIPMENT_SCENE
    trajectory_test();
#endif
    puts("Approved AMOLED review: 13 synthetic 480 x 480 frames, no device requests");
}
#endif

#ifdef HUB_AMOLED_175
static void round_review(const char *directory)
{
    static const struct { int x,y; gbs_ui_page_t page; } hits[]={
        {100,80,GBS_PAGE_LINK},{150,56,GBS_PAGE_MACHINE},{205,42,GBS_PAGE_CONNECTIONS},
        {261,42,GBS_PAGE_SCALE},{315,56,GBS_PAGE_DEVICE_BATTERY},{366,80,GBS_PAGE_SETTINGS},
        {100,165,GBS_PAGE_LINK},{171,407,GBS_PAGE_COFFEE},{295,407,GBS_PAGE_STEAM}
    };
    unsigned before=requests;
    gbs_ui_set_scale_refresh(scale_read);
    machine.smart_steam_available=true;
    gbs_ui_set_machine(&machine);
    paint(); visible_labels(lv_scr_act());
    tap(1,1); assert(gbs_ui_page()==GBS_PAGE_HOME);
    for(unsigned i=0;i<sizeof(hits)/sizeof(hits[0]);++i) {
        tap(hits[i].x,hits[i].y); assert(gbs_ui_page()==hits[i].page); paint();
        if(i<7) tap(89,88); else tap(85,135);
        assert(gbs_ui_page()==GBS_PAGE_HOME);
    }
    tap(366,80); tap(130,300); assert(gbs_ui_page()==GBS_PAGE_DISPLAY);
    tap(132,147); assert(gbs_ui_page()==GBS_PAGE_BRIGHTNESS);
    gbs_ui_show(GBS_PAGE_SMART_STEAM);
    tap(371,153); assert(machine.smart_steam.enabled);
    tap(371,153); assert(!machine.smart_steam.enabled);
    gbs_ui_tick(13000);
    gbs_ui_show(GBS_PAGE_HOME);
    pointer_event(359,349,true);
    for(unsigned i=0;i<8;++i){lv_tick_inc(100);lv_timer_handler();}
    pointer_event(359,349,false);
    assert(gbs_ui_page()==GBS_PAGE_VARIABLE_WEIGHT && requests==before && !pending);
    paint();
    lv_obj_t *draft=find_text(lv_scr_act(),"40");
    assert(draft && lv_obj_get_height(draft)<=lv_obj_get_style_text_font(draft,0)->line_height);
    gbs_ui_show(GBS_PAGE_HOME);
    const int grams[]={20,30,36,40};
    for(int i=0;i<4;i++) {
        tap(107+84*i,349);
        assert(requests==before+1 && pending && command==GBS_ACTION_WEIGHT && requested==grams[i]);
        finish_requested(); before=requests;
    }
    gbs_ui_init(submit,NULL); scene(1);
    gbs_ui_set_reader(read_data); gbs_ui_set_schedule_submit(submit_schedule);
    machine.smart_steam_available=machine.smart_steam.enabled=true;
    for(unsigned phase=GBS_STEAM_CLOCK;phase<=GBS_STEAM_STORAGE;++phase) {
        machine.smart_steam.phase=(gbs_steam_phase_t)phase;
        gbs_ui_set_machine(&machine);paint();
    }
    machine.smart_steam.phase=GBS_STEAM_READY;
    machine.smart_steam.target=true;gbs_ui_set_machine(&machine);
    for(int page=0;page<GBS_PAGE_COUNT;page++) {
        char name[32]; snprintf(name,sizeof(name),"page-%02d",page);
        gbs_ui_show(page); paint();
        if(page==GBS_PAGE_COFFEE || page==GBS_PAGE_VARIABLE_WEIGHT) {
            lv_obj_t *value=find_text(lv_scr_act(),page==GBS_PAGE_COFFEE?"93":"40");
            assert(value && lv_obj_get_height(value)<=lv_obj_get_style_text_font(value,0)->line_height);
        }
        if(directory)save_screen(directory,name);
    }
    assert(before==requests);
    puts("Round navigation, steam switch, long press, presets and page glyphs passed");
}
#endif

static void shot_review(const char *dir)
{
    unsigned controls=requests,reads=data_requests;
    gbs_ui_init(submit,NULL);scene(1);
    machine.weight=machine.dose1=35;
    machine.ble.subscription=SHOT_SUB_FAILED;
    gbs_ui_set_machine(&machine);paint();
    assert(find_text(lv_scr_act(),"萃取订阅失败"));
    save_screen(dir,"subscription-failed");
    machine.ble.subscription=SHOT_SUB_READY;
    gbs_ui_set_machine(&machine);paint();
    assert(!find_text(lv_scr_act(),"萃取订阅失败"));
    save_screen(dir,"ready");
    bridge.job=true;bridge.target_grams=35;bridge.target_seconds=30;
    bridge.job_deadline_ms=190000;strcpy(bridge.job_id,"demo");
    strcpy(bridge.phase,"waiting_for_coffee");gbs_ui_set_bridge(&bridge);
    lv_obj_t *top=lv_layer_top();
    gbs_shot_event_t e={.kind=SHOT_START,.job=1,.dose=1,.received_ms=11000};
    assert(gbs_ui_shot_step(&e,e.received_ms) && gbs_ui_keep_awake());
    e=(gbs_shot_event_t){.kind=SHOT_UPDATE,.received_ms=11400,.seconds=0.4,.grams=242};
    assert(gbs_ui_shot_step(&e,11400) && !find_text(top,"242.0"));
    save_screen(dir,"tare");
    for(int i=1;i<=30;i++) {
        e=(gbs_shot_event_t){.kind=SHOT_UPDATE,.received_ms=11000+1000*i,.seconds=i,
            .grams=i<5?0:i<=8?(i-4)*1.1:4.4+(i-8)*1.35};
        assert(gbs_ui_shot_step(&e,e.received_ms));
        if(i==21) {
            assert(gbs_ui_shot_step(NULL,32400));
            save_screen(dir,"flow");check_glyphs(top);visible_labels(top);
            assert(find_text(top,"21.4")&&find_text(top,"实时流速"));
        }
    }
    e.kind=SHOT_VALVE_OFF;e.received_ms+=600;
    assert(gbs_ui_shot_step(&e,e.received_ms) && find_text(top,"确认重量"));
    save_screen(dir,"settling");
    e.kind=SHOT_STOP;e.grams=35.1;e.target_grams=35;e.received_ms+=1700;
    assert(gbs_ui_shot_step(&e,e.received_ms));
    assert(gbs_ui_shot_step(NULL,44000));
    save_screen(dir,"done");check_glyphs(top);visible_labels(top);
    assert(find_text(top,"35.1") && find_text(top,"峰值流速"));
    assert(!gbs_ui_shot_step(NULL,49000));
    e=(gbs_shot_event_t){.kind=SHOT_START,.job=1,.received_ms=50000};
    assert(!gbs_ui_shot_step(&e,e.received_ms));
    e.kind=SHOT_VALVE_OFF;e.seconds=3.7;e.received_ms+=3700;
    assert(!gbs_ui_shot_step(&e,e.received_ms));
    assert(controls==requests && reads==data_requests && gbs_ui_page()==GBS_PAGE_HOME);
}

int main(int argc,char **argv)
{
    bool review=argc>2&&!strcmp(argv[1],"--review");
    bool approved=argc>2&&!strcmp(argv[1],"--approved-review");
    bool workflow=argc>2&&!strcmp(argv[1],"--workflow-review");
    bool shot=argc>2&&!strcmp(argv[1],"--shot-review");
    bool test=shot||workflow||review||approved||(argc>1 && !strcmp(argv[1],"--self-test"));
    self_testing=test;
    SDL_SetMainReady(); assert(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_TIMER)==0);
    SDL_Window *window=SDL_CreateWindow("GbS Touch - SYNTHETIC DATA - 0: unavailable, 1-8: scenarios",SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,WIDTH*SCALE,HEIGHT*SCALE,test?SDL_WINDOW_HIDDEN:SDL_WINDOW_SHOWN);
    assert(window); renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_SOFTWARE); assert(renderer);
    texture=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,WIDTH,HEIGHT); assert(texture);
    lv_init();
    static lv_color_t buffer[WIDTH*24]; static lv_disp_draw_buf_t draw; static lv_disp_drv_t display;
    lv_disp_draw_buf_init(&draw,buffer,NULL,WIDTH*24); lv_disp_drv_init(&display);
    display.hor_res=WIDTH; display.ver_res=HEIGHT; display.flush_cb=flush; display.draw_buf=&draw; lv_disp_drv_register(&display);
    lv_indev_drv_init(&input); input.type=LV_INDEV_TYPE_POINTER; input.read_cb=read_pointer; pointer_device=lv_indev_drv_register(&input);
    gbs_ui_init(submit,NULL); scene(1);
    gbs_ui_set_reader(read_data); gbs_ui_set_schedule_submit(submit_schedule);
    if(test) {
        if(shot) {shot_review(argv[2]);SDL_Quit();return 0;}
#ifdef HUB_EQUIPMENT_SCENE
        if(workflow) {workflow_review(argv[2]);SDL_Quit();return 0;}
#endif
#ifdef HUB_AMOLED_216
#ifdef HUB_AMOLED_175
        round_review(argc>2?argv[2]:NULL);
        SDL_Quit(); return 0;
#endif
        if(approved) approved_review(argv[2]); else if(review) visual_review(argv[2]); else if(WIDTH==480) amoled_self_test(argc>2?argv[2]:NULL); else legacy_self_test(NULL);
#else
        legacy_self_test(argc>2?argv[2]:NULL);
        lcd_workflow(argc>2?argv[2]:NULL);
#endif
        SDL_Quit(); return 0;
    }
#ifdef HUB_AMOLED_216
    gbs_ui_set_scale_refresh(scale_read);
#endif
    bool native_pointer=false;
#ifdef __APPLE__
    bool gbs_cocoa_input(SDL_Window *,void (*)(int,int,bool));
    native_pointer=gbs_cocoa_input(window,window_pointer);
#endif
    uint32_t last=SDL_GetTicks(),scene_start=last; bool running=true;
    while(running) {
        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            if(e.type==SDL_QUIT) running=false;
            if(!native_pointer) mouse_event(&e);
            if(e.type==SDL_WINDOWEVENT&&e.window.event==SDL_WINDOWEVENT_FOCUS_LOST) {
                lv_indev_reset(pointer_device,NULL); pressed=false;
            }
            if(e.type==SDL_KEYDOWN) {
                if(e.key.keysym.sym==SDLK_ESCAPE) gbs_ui_show(GBS_PAGE_HOME);
                if(e.key.keysym.sym>=SDLK_0&&e.key.keysym.sym<=SDLK_8) { scene(e.key.keysym.sym-SDLK_0); scene_start=SDL_GetTicks(); }
            }
        }
        uint32_t now=SDL_GetTicks(); lv_tick_inc(now-last); last=now;
        if(pending&&now-submitted_at>1500) {
            pending=false;
            if(scenario==4) gbs_ui_control_result(command_id,GBS_UI_CONTROL_UNKNOWN);
            else if(schedule_pending) finish_schedule();
            else finish_requested();
        }
        for(unsigned i=0;i<GBS_DATA_COUNT;++i)
            if(data_pending[i]&&now-data_started[i]>700) finish_data(i);
#ifdef HUB_AMOLED_216
        if(scale_pending&&now-scale_started>=700) {
            scale_pending=false; machine.scale_stale=false; machine.scale_observed_ms=10000+now-scene_start;
            gbs_ui_set_machine(&machine);
        }
#endif
        gbs_ui_tick(10000+now-scene_start);
#ifdef HUB_EQUIPMENT_SCENE
        if(gbs_scene_step(lv_tick_get())) lv_timer_ready(_lv_disp_get_refr_timer(NULL));
#endif
        lv_timer_handler(); SDL_Delay(10);
    }
#ifdef __APPLE__
    void gbs_cocoa_input_stop(void);
    gbs_cocoa_input_stop();
#endif
    SDL_Quit(); return 0;
}
