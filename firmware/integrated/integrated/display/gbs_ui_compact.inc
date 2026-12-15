/* 240 x 280 native geometry. The status, flow and preset state come from the
 * same refresh pass as the two 480 x 480 panels. No scaled touch coordinates. */
static const char *smart_steam_caption(void);
static lv_obj_t *gap_lcd;

static void amoled_home(void)
{
    lv_obj_t *screen=lv_scr_act();
    ui.native_layout=am_top=true;
    ui.grinder_icon=icon(screen,GBS_ICON_FLOW_GRINDER,12,8,27,AM_OFFLINE);
    am_machine=icon(screen,GBS_ICON_FLOW_MACHINE,50,8,27,AM_OFFLINE);
    am_ble=icon(screen,GBS_ICON_FLOW_BLUETOOTH,72,8,9,AM_OFFLINE);
    ui.cloud_icon=icon(screen,GBS_ICON_FLOW_CLOUD,88,8,27,AM_OFFLINE);
    ui.scale_shape=icon(screen,GBS_ICON_FLOW_SCALE,124,6,31,AM_OFFLINE);
    centered(amoled_field(F_SCALE,124,26,31,&gbs_lcd_10,AM_OFFLINE));
    // This board exposes Wi-Fi status in the device battery slot.
    wifi_status=icon(screen,GBS_ICON_WIFI,169,12,18,AM_OFFLINE);
    icon(screen,GBS_ICON_FLOW_SETTINGS,202,8,27,MUTED);
    const int pages[]={GBS_PAGE_LINK,GBS_PAGE_MACHINE,GBS_PAGE_CONNECTIONS,
                       GBS_PAGE_SCALE,GBS_PAGE_CONNECTIONS,GBS_PAGE_SETTINGS};
    for(unsigned i=0;i<6;++i) {
        lv_obj_t *hit=amoled_hit(6+38*i,0,38,42,pages[i]);
        if(i==3) am_scale_hit=hit;
    }
    amoled_field(F_GLANCE_STAGE,11,62,106,&gbs_lcd_14,TEXT);
    lv_obj_set_style_text_letter_space(ui.fields[F_GLANCE_STAGE],-1,0);
    am_detail=icon(screen,GBS_ICON_FLOW_CHEVRON_RIGHT,92,51,10,MUTED);
    amoled_field(F_GLANCE_PATH,11,79,109,&gbs_lcd_10,MUTED);
    amoled_field(F_GLANCE_VALUE,10,119,108,&gbs_number_32,TEXT);
    lv_obj_set_style_text_letter_space(ui.fields[F_GLANCE_VALUE],-1,0);
    amoled_field(F_GLANCE_UNIT,60,118,16,&gbs_number_16,MUTED);
    amoled_field(F_GLANCE_CAPTION,11,136,106,&gbs_lcd_10,MUTED);
    for(int i=0;i<2;i++) {
        am_measure[2*i]=amoled_text(screen,"",11+55*i,106,45,&gbs_number_16,TEXT);
        am_measure[2*i+1]=amoled_text(screen,i?"s":"g",54+55*i,106,10,&gbs_lcd_10,MUTED);
    }
    gap_lcd=amoled_text(screen,"",11,142,109,&gbs_lcd_10,MUTED);
    am_separator=box(screen,63,94,1,13,LINE);
    ui.phase_icon=icon(screen,GBS_ICON_FLOW_CLOCK,11,115,13,MUTED);
    am_phase_question=amoled_text(screen,"?",11,127,15,&gbs_lcd_14,WARN);
    amoled_hit(1,42,238,140,GBS_PAGE_LINK);

    const char *names[]={"磨粉","配方","设定","结果","回传"};
    for(unsigned i=0;i<GBS_FLOW_COUNT;++i) {
        int x=28+46*i;
        if(i<4) am_lines[i]=box(screen,x+9,NODE_Y,29,1,LINE);
        am_nodes[i]=box(screen,x-8,NODE_Y-8,NODE_SIZE,NODE_SIZE,BG);
        lv_obj_set_style_radius(am_nodes[i],LV_RADIUS_CIRCLE,0);
        am_node_rings[i]=icon(screen,GBS_ICON_FLOW_NODE_RING,x-9,NODE_Y-9,RING_SIZE,AM_FUTURE);
        am_node_icons[i]=icon(screen,GBS_ICON_FLOW_CLOCK,x-5,NODE_Y-5,11,AM_FUTURE);
        am_node_questions[i]=amoled_text(screen,"?",x-9,NODE_Y+4,18,&gbs_lcd_10,WARN);
        am_node_labels[i]=amoled_text(screen,names[i],x-20,NODE_LABEL,40,&gbs_lcd_10,AM_FUTURE);
        centered(am_node_questions[i]);centered(am_node_labels[i]);
    }
    for(unsigned i=0;i<4;++i) {
        lv_obj_t *b=ui.presets[i]=amoled_hit(9+56*i,KEYS_Y,53,KEY_HEIGHT,PRESET+i);
        lv_obj_set_style_opa(b,LV_OPA_90,LV_STATE_DISABLED);
        lv_obj_t *face=ui.preset_faces[i]=box(b,0,FACE_Y,53,FACE_HEIGHT,SURFACE);
        centered(amoled_text(face,"",0,KEY_BASE,53,&gbs_number_18,TEXT));
        if(i==3) {
            label(face,LV_SYMBOL_EDIT,40,1,13,&lv_font_montserrat_12,MUTED);
            lv_obj_add_event_cb(b,event,LV_EVENT_LONG_PRESSED,(void*)(intptr_t)(PRESET+3));
        }
    }
    for(int i=0;i<2;i++) {
        int x=12+117*i;
        icon(screen,i?GBS_ICON_FLOW_STEAM:GBS_ICON_FLOW_DROP,x,232,13,MUTED);
        am_boiler_title[i]=amoled_text(screen,i?"蒸汽":"咖啡",x+17,243,75,&gbs_lcd_12,MUTED);
        icon(screen,GBS_ICON_FLOW_CHEVRON_RIGHT,x+93,233,10,MUTED);
        am_boiler_clock[i]=icon(screen,GBS_ICON_FLOW_CLOCK,x,255,13,GOLD);
        amoled_field(i?F_STEAM:F_COFFEE,x+17,267,53,&gbs_number_16,TEXT);
        amoled_field(i?F_STEAM_TARGET:F_COFFEE_TARGET,x+65,267,45,&gbs_lcd_10,MUTED);
        amoled_hit(120*i,227,120,53,i?GBS_PAGE_STEAM:GBS_PAGE_COFFEE);
    }
    rule(screen,120,231,1,41);
    gbs_scene_open(screen);
}

static int lcd_width(const char *s,const lv_font_t *font)
{
    return lv_txt_get_width(s,strlen(s),font,0,LV_TEXT_FLAG_NONE);
}

static void compact_reading(int id,int x,double number)
{
    char text[24];
    snprintf(text,sizeof(text),"%.1f",number);
    const lv_font_t *font=lcd_width(text,&gbs_number_16)>42?&gbs_lcd_12:&gbs_number_16;
    refresh_label(am_measure[id],text);
    refresh_font(am_measure[id],font,0);
    lv_obj_set_pos(am_measure[id],x,amoled_text_y(font,106));
    lv_obj_set_x(am_measure[id+1],x+lcd_width(text,font)+2);
}

static void night_glance(gbs_ui_stage_t stage,const char *title,const char *subtitle,
    const char *caption,gbs_icon_t glyph,uint32_t color,bool detail,bool manual,
    bool closing,bool timed_out,bool recipe_active,bool recovery)
{
    bool timer=ui.bridge.job;
    bool received=!timer && stage==GBS_UI_RECEIVED && !manual;
    bool pair=received && ui.bridge.result_seconds>0 && ui.bridge.result_grams>0;
    bool single=received && ui.bridge.result_seconds>0 && !pair;
    bool question=!timer && stage==GBS_UI_UNKNOWN && !manual;
    bool show_weight=!timer && stage==GBS_UI_READY && !manual && ui.machine.available &&
        !ui.machine.stale && !ui.machine.scale_disabled && isfinite(ui.machine.weight) && ui.machine.weight>0;
    bool metric=timer||show_weight;
    bool confirmed=received&&!ui.bridge.adjustment_checking&&spacing_confirmed();
    uint32_t accent=detail||closing||question?(color==RED?RED:WARN):color;
    set(F_GLANCE_STAGE,title);
    refresh_color(ui.fields[F_GLANCE_STAGE],LV_STYLE_TEXT_COLOR,
        lv_color_hex(detail||closing||question||(recovery&&!manual)?accent:TEXT),0);
    int w=lv_txt_get_width(title,strlen(title),&gbs_lcd_14,-1,LV_TEXT_FLAG_NONE);
    lv_obj_set_x(am_detail,13+w);
    refresh_color(am_detail,LV_STYLE_IMG_RECOLOR,lv_color_hex(detail?accent:MUTED),0);
    char text[72];
    if(pair||single) subtitle=ui.bridge.capped_feedback_seconds>0?"实测 · 回传时长见详情":"实测";
    if(recipe_active&&!manual&&!closing&&stage==GBS_UI_WAIT&&!strcmp(ui.bridge.recipe_phase,"applied")) {
        snprintf(text,sizeof(text),"目标 %.0fg · 已设定",ui.bridge.recipe_grams);
        subtitle=text;
    }
    set(F_GLANCE_PATH,subtitle);
    refresh_color(ui.fields[F_GLANCE_PATH],LV_STYLE_TEXT_COLOR,lv_color_hex(detail?accent:MUTED),0);
    if(timer) {
        unsigned seconds=closing&&timed_out?0:gbs_ui_remaining(
            ui.bridge.pending?ui.bridge.answer_deadline_ms:ui.bridge.job_deadline_ms,ui.now);
        snprintf(text,sizeof(text),"%02u:%02u",seconds/60,seconds%60);
        caption=closing&&!timed_out?"取消剩余":ui.bridge.pending&&!closing?"回传剩余":"本杯剩余";
    } else if(show_weight) {
        double grams=ui.machine.weight;
        snprintf(text,sizeof(text),floor(grams)==grams?"%.0f":"%.1f",grams);
        caption="目标液重";
    } else text[0]=0;
    const lv_font_t *digits=lcd_width(text,&gbs_number_32)>(show_weight?93:108)?&gbs_number_28:&gbs_number_32;
    refresh_font(ui.fields[F_GLANCE_VALUE],digits,0);
    lv_obj_set_y(ui.fields[F_GLANCE_VALUE],amoled_text_y(digits,119));
    lv_obj_set_x(ui.fields[F_GLANCE_UNIT],13+lv_txt_get_width(text,strlen(text),digits,-1,LV_TEXT_FLAG_NONE));
    set(F_GLANCE_VALUE,text); set(F_GLANCE_UNIT,show_weight?"g":"");
    refresh_color(ui.fields[F_GLANCE_VALUE],LV_STYLE_TEXT_COLOR,lv_color_hex(closing?WARN:TEXT),0);
    for(unsigned i=0;i<4;i++) refresh_hidden(am_measure[i],!pair&&!(single&&i>=2));
    refresh_hidden(am_separator,!pair);
    if(pair) compact_reading(0,11,ui.bridge.result_grams);
    if(pair||single) compact_reading(2,pair?67:11,ui.bridge.result_seconds);
    refresh_hidden(gap_lcd,!confirmed);
    if(received) {
        if(confirmed) {
            snprintf(text,sizeof(text),"实磨 %.1f → 目标 %.1f",ui.bridge.grind_um10/10.,ui.bridge.recipe_um10/10.);
            if(lcd_width(text,&gbs_lcd_10)>108)
                snprintf(text,sizeof(text),"%.1f → %.1f µm",ui.bridge.grind_um10/10.,ui.bridge.recipe_um10/10.);
            refresh_label(gap_lcd,text);
        }
        caption=spacing_caption(text,sizeof(text));
        glyph=confirmed?GBS_ICON_CHECK:ui.bridge.adjustment_checking?GBS_ICON_CLOCK:GBS_ICON_HELP_CIRCLE;
        accent=confirmed?GREEN:ui.bridge.adjustment_checking?MUTED:WARN;
    }
    refresh_hidden(am_phase_question,!question);
    refresh_hidden(ui.phase_icon,metric||question);
    if(!metric&&!question) {
        icon_source(ui.phase_icon,glyph,13);
        refresh_color(ui.phase_icon,LV_STYLE_IMG_RECOLOR,lv_color_hex(accent),0);
    }
    const lv_font_t *small=received&&lcd_width(caption,&gbs_lcd_12)<=92?&gbs_lcd_12:&gbs_lcd_10;
    refresh_font(ui.fields[F_GLANCE_CAPTION],small,0);
    lv_obj_set_pos(ui.fields[F_GLANCE_CAPTION],metric?11:27,amoled_text_y(small,metric?136:126));
    set(F_GLANCE_CAPTION,caption);
    refresh_color(ui.fields[F_GLANCE_CAPTION],LV_STYLE_TEXT_COLOR,lv_color_hex(metric?MUTED:accent),0);
    select_equipment(stage,received,manual,closing,recipe_active,detail);
}

static void compact_boiler(unsigned i,unsigned primary,unsigned id,unsigned minutes,bool fresh)
{
    int x=29+117*i;
    char text[48];
    refresh_color(am_boiler_title[i],LV_STYLE_TEXT_COLOR,lv_color_hex(minutes?GOLD:MUTED),0);
    refresh_color(ui.fields[primary],LV_STYLE_TEXT_COLOR,lv_color_hex(minutes?GOLD:TEXT),0);
    refresh_color(ui.fields[id],LV_STYLE_TEXT_COLOR,lv_color_hex(minutes?GOLD:MUTED),0);
    if(minutes) snprintf(text,sizeof(text),"%u",minutes);
    else if(!fresh) strcpy(text,"—");
    else if(!i && isfinite(ui.machine.coffee)) snprintf(text,sizeof(text),"%.1f°",ui.machine.coffee);
    else if(i && !(ui.machine.steam_enabled_known&&!ui.machine.steam_enabled) &&
            (ui.machine.steam_target==126||ui.machine.steam_target==128||ui.machine.steam_target==131))
        snprintf(text,sizeof(text),"%d",ui.machine.steam_target==126?1:ui.machine.steam_target==128?2:3);
    else strcpy(text,"—");
    set(primary,text);
    int unit=x+lcd_width(text,&gbs_number_16)+5;
    if(minutes) strcpy(text,"分钟");
    else if(!fresh) strcpy(text,"—");
    else if(!i&&isfinite(ui.machine.coffee_target)) snprintf(text,sizeof(text),"/ %.0f°",ui.machine.coffee_target);
    else if(i&&isfinite(ui.machine.steam)&&isfinite(ui.machine.steam_target))
        snprintf(text,sizeof(text),"%.0f° / %.0f°",ui.machine.steam,ui.machine.steam_target);
    else strcpy(text,"—");
    if(i&&ui.machine.smart_steam_available&&ui.machine.smart_steam.enabled) {
        const gbs_steam_status_t *s=&ui.machine.smart_steam;
        bool manual=s->phase==GBS_STEAM_MANUAL||s->phase==GBS_STEAM_OUTSIDE;
        refresh_label(am_boiler_title[i],s->phase==GBS_STEAM_READY?
            (s->target?"拿铁 · 蒸汽":"美式 · 蒸汽"):manual?"手动 · 蒸汽":"智能蒸汽");
        bool off=ui.machine.steam_enabled_known&&!ui.machine.steam_enabled;
        if((s->phase!=GBS_STEAM_READY&&!manual)||(s->phase==GBS_STEAM_READY&&!s->target)||(manual&&off)) {
            set(primary,"");refresh_hidden(am_boiler_clock[i],true);unit=x;
            snprintf(text,sizeof(text),"%s",s->phase==GBS_STEAM_READY||(manual&&off)?"蒸汽已关闭":smart_steam_caption());
            refresh_color(ui.fields[id],LV_STYLE_TEXT_COLOR,lv_color_hex(s->phase==GBS_STEAM_READY?GREEN:
                s->phase>=GBS_STEAM_FAILED?RED:MUTED),0);
        }
    }
    lv_obj_set_x(ui.fields[id],unit);lv_obj_set_width(ui.fields[id],(i?233:118)-unit);
    set(id,text);
}

static void compact_settings(void)
{
    const char *names[]={"咖啡机","历史记录","定时计划","屏幕设置","联动模式",
                         "连接与系统","关于与更新","智能蒸汽","USB 电脑配置"};
    const int actions[]={GBS_PAGE_MACHINE,GBS_PAGE_COFFEES,GBS_PAGE_SCHEDULE,GBS_PAGE_DISPLAY,
                         GBS_PAGE_MODE,GBS_PAGE_CONNECTIONS,GBS_PAGE_ABOUT,GBS_PAGE_SMART_STEAM,USB_SETUP};
    const gbs_icon_t symbols[]={GBS_ICON_COFFEE,GBS_ICON_HISTORY,GBS_ICON_CLOCK,GBS_ICON_SUN,GBS_ICON_LINK,
        GBS_ICON_WIFI,GBS_ICON_HELP_CIRCLE,GBS_ICON_FLOW_STEAM,GBS_ICON_DEVICE_DESKTOP};
    int y=0;
    for(int i=0;i<9;i++) {
        if(i==7&&!ui.machine.smart_steam_available) continue;
        lv_obj_t *r=button(ui.body,"",0,y,216,44,actions[i],false);
        lv_obj_set_style_bg_opa(r,LV_OPA_TRANSP,0);lv_obj_set_style_border_width(r,0,0);
        icon(r,symbols[i],0,14,16,i==4?GREEN:MUTED);
        label(r,names[i],23,11,130,&gbs_lcd_14,TEXT);
        if(i==4||i==7||i==8) {
            const char *note=i==8?"10 min":i==4?(ui.bridge.active?"运行":"监测"):
                (ui.machine.smart_steam.enabled?"已开启":"已关闭");
            lv_obj_t *v=label(r,note,142,13,54,&gbs_lcd_12,MUTED);
            lv_obj_set_style_text_align(v,LV_TEXT_ALIGN_RIGHT,0);
        }
        icon(r,GBS_ICON_CHEVRON_RIGHT,201,16,12,MUTED);
        rule(r,0,43,216,1);
        y+=44;
    }
}

static lv_obj_t *compact_toggle(lv_obj_t *parent,int y,const char *name,bool on,int action)
{
    lv_obj_t *r=button(parent,"",0,y,216,44,action,false);
    lv_obj_set_style_bg_opa(r,LV_OPA_TRANSP,0);lv_obj_set_style_border_width(r,0,0);
    label(r,name,0,11,177,&gbs_lcd_14,TEXT);
    lv_obj_t *track=box(r,181,13,34,18,on?GREEN:LINE);
    lv_obj_set_style_radius(track,9,0);
    lv_obj_t *knob=box(track,on?18:2,2,14,14,on?BG:TEXT);
    lv_obj_set_style_radius(knob,7,0);
    rule(r,0,43,216,1);
    return r;
}

static void compact_steam(void)
{
    icon_button(lv_scr_act(),GBS_ICON_CHEVRON_LEFT,0,0,BACK);
    label(lv_scr_act(),"智能蒸汽",44,11,175,&gbs_lcd_14,TEXT);
    const gbs_steam_schedule_t *schedule=&ui.machine.smart_steam.schedule;
    int offset=schedule->utc_offset_minutes,absolute=offset<0?-offset:offset;
    char text[84];snprintf(text,sizeof(text),"UTC%c%02d:%02d 开机设置",offset<0?'-':'+',absolute/60,absolute%60);
    lv_obj_t *r=compact_toggle(lv_scr_act(),53,text,ui.machine.smart_steam.enabled,SMART_STEAM_TOGGLE);
    lv_obj_set_x(r,12);
    if(!ui.machine.smart_steam_available) lv_obj_add_state(r,LV_STATE_DISABLED);
    for(unsigned i=0;i<2;i++) {
        const gbs_steam_window_t *w=&schedule->windows[i];
        snprintf(text,sizeof(text),"%02u:%02u–%02u:%02u   %s",w->start_minute/60,w->start_minute%60,
            w->end_minute/60,w->end_minute%60,!w->enabled?"已关闭":w->target?"开启蒸汽":"关闭蒸汽");
        label(lv_scr_act(),text,13,109+i*27,218,&gbs_lcd_14,TEXT);
    }
    label(lv_scr_act(),"其他时间保持原设置",13,171,218,&gbs_lcd_12,MUTED);
    label(lv_scr_act(),"手动修改本时段优先 · 休眠时暂停",13,193,218,&gbs_lcd_12,MUTED);
    centered(field(lv_scr_act(),F_DEVICE_NOTE,10,233,220,&gbs_lcd_14,GOLD));
}
