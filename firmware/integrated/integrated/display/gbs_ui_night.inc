/* Mosaico-only layout. The shared AMOLED code still supplies every status,
 * action, freshness decision, flow node and selected or pending preset. */
LV_FONT_DECLARE(gbs_spacing_16)
LV_FONT_DECLARE(gbs_spacing_18)
static lv_obj_t *spacing_line;

static bool spacing_confirmed(void)
{
    return ui.bridge.grind_um10 && ui.bridge.recipe_um10;
}

static const char *spacing_caption(char *text, size_t size)
{
    if (ui.bridge.adjustment_checking) return "正在核对调磨";
    if (!spacing_confirmed()) return "调磨状态未确认";
    int change = (int)ui.bridge.recipe_um10 - ui.bridge.grind_um10;
    if (!change) return "间距未变";
    int amount = change < 0 ? -change : change;
    snprintf(text, size, "%s %d.%d µm", change > 0 ? "已调粗" : "已调细", amount / 10, amount % 10);
    return text;
}

static void night_header(void)
{
    lv_obj_t *scr=lv_scr_act();
    amoled_field(F_GLANCE_STAGE,29,112,204,&gbs_font_28_semibold,TEXT);
    amoled_field(F_GLANCE_PATH,30,141,207,&gbs_font_16,MUTED);
    lv_obj_set_style_text_letter_space(ui.fields[F_GLANCE_STAGE],-1,0);
    lv_label_set_long_mode(ui.fields[F_GLANCE_STAGE],LV_LABEL_LONG_CLIP);
    amoled_field(F_GLANCE_VALUE,27,211,202,&gbs_number_56,TEXT);
    lv_obj_set_style_text_letter_space(ui.fields[F_GLANCE_VALUE],-2,0);
    lv_label_set_long_mode(ui.fields[F_GLANCE_VALUE],LV_LABEL_LONG_CLIP);
    amoled_field(F_GLANCE_UNIT,128,210,35,&gbs_number_27,MUTED);
    amoled_field(F_GLANCE_CAPTION,31,241,185,&gbs_font_16,MUTED);
    am_measure[0]=amoled_text(scr,"",28,190,84,&gbs_number_34,TEXT);
    am_measure[1]=amoled_text(scr,"g",111,190,18,&gbs_number_18,MUTED);
    am_measure[2]=amoled_text(scr,"",147,190,84,&gbs_number_34,TEXT);
    am_measure[3]=amoled_text(scr,"s",225,190,18,&gbs_number_18,MUTED);
    spacing_line=amoled_text(scr,"",30,246,207,&gbs_spacing_16,MUTED);
    refresh_hidden(spacing_line,true);
    am_separator=box(scr,136,164,1,26,LINE);
    ui.phase_icon=icon(scr,GBS_ICON_FLOW_CLOCK,30,203,24,MUTED);
    am_phase_question=amoled_text(scr,"?",30,223,27,&gbs_font_23_semibold,WARN);
    am_detail=icon(scr,GBS_ICON_FLOW_CHEVRON_RIGHT,210,94,17,MUTED);
    amoled_hit(24,77,432,239,GBS_PAGE_LINK);
}

static int night_width(const char *s,const lv_font_t *font,int spacing)
{
    return lv_txt_get_width(s,strlen(s),font,spacing,LV_TEXT_FLAG_NONE);
}

static void night_reading(unsigned i,int x,double reading)
{
    char number[24];
    snprintf(number,sizeof(number),"%.1f",reading);
    const lv_font_t *font=&gbs_number_34;
    if(night_width(number,font,0)>82) font=&gbs_number_27;
    if(night_width(number,font,0)>82) font=&gbs_number_20;
    lv_obj_t *o=am_measure[i];
    refresh_label(o,number);
    refresh_font(o,font,0);
    lv_obj_set_pos(o,x,amoled_text_y(font,190));
    lv_obj_set_width(o,88);
    lv_obj_set_x(am_measure[i+1],x+night_width(number,font,0)+4);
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
    bool ready=!timer && stage==GBS_UI_READY && !manual;
    bool show_weight=ready && ui.machine.available && !ui.machine.stale &&
        !ui.machine.scale_disabled && isfinite(ui.machine.weight) && ui.machine.weight>0;
    bool metric=timer || show_weight;
    char value_text[24]="";
    uint32_t accent=detail || closing || question ? (color==RED?RED:WARN) : color;
    const lv_font_t *heading=&gbs_font_28_semibold;
    refresh_font(ui.fields[F_GLANCE_STAGE],heading,0);
    lv_obj_set_y(ui.fields[F_GLANCE_STAGE],amoled_text_y(heading,112));
    set(F_GLANCE_STAGE,title);
    refresh_color(ui.fields[F_GLANCE_STAGE],LV_STYLE_TEXT_COLOR,
        lv_color_hex(detail||closing||question||(recovery&&!manual)?accent:TEXT),0);
    lv_obj_set_x(am_detail,32+night_width(title,heading,-1));
    refresh_color(am_detail,LV_STYLE_IMG_RECOLOR,lv_color_hex(detail?accent:MUTED),0);

    if((pair||single) && !(ui.bridge.capped_feedback_seconds>0)) subtitle="实测";
    const lv_font_t *small=night_width(subtitle,&gbs_font_16,0)>207?&gbs_font_15:&gbs_font_16;
    set(F_GLANCE_PATH,subtitle);
    refresh_font(ui.fields[F_GLANCE_PATH],small,0);
    lv_obj_set_y(ui.fields[F_GLANCE_PATH],amoled_text_y(small,141));
    refresh_color(ui.fields[F_GLANCE_PATH],LV_STYLE_TEXT_COLOR,lv_color_hex(detail?accent:MUTED),0);

    const lv_font_t *digits=&gbs_number_56;
    if(timer) {
        unsigned seconds=closing&&timed_out?0:gbs_ui_remaining(
            ui.bridge.pending?ui.bridge.answer_deadline_ms:ui.bridge.job_deadline_ms,ui.now);
        snprintf(value_text,sizeof(value_text),"%02u:%02u",seconds/60,seconds%60);
        caption=closing&&!timed_out?"取消剩余":ui.bridge.pending&&!closing?"回传剩余":"本杯剩余";
    } else if(show_weight) {
        double grams=ui.machine.weight;
        snprintf(value_text,sizeof(value_text),floor(grams)==grams?"%.0f":"%.1f",grams);
        caption="目标液重";
        lv_obj_set_x(ui.fields[F_GLANCE_UNIT],33+night_width(value_text,digits,-2));
    }
    if(night_width(value_text,digits,-2)>198) digits=&gbs_number_45;
    set(F_GLANCE_VALUE,value_text);
    set(F_GLANCE_UNIT,show_weight?"g":"");
    refresh_font(ui.fields[F_GLANCE_VALUE],digits,0);
    lv_obj_set_y(ui.fields[F_GLANCE_VALUE],amoled_text_y(digits,show_weight&&recovery?218:211));
    lv_obj_set_y(ui.fields[F_GLANCE_UNIT],amoled_text_y(&gbs_number_27,show_weight&&recovery?217:210));
    refresh_color(ui.fields[F_GLANCE_VALUE],LV_STYLE_TEXT_COLOR,lv_color_hex(closing?WARN:TEXT),0);
    refresh_hidden(ui.fields[F_GLANCE_VALUE],!metric);
    refresh_hidden(ui.fields[F_GLANCE_UNIT],!show_weight);

    for(unsigned i=0;i<4;++i) refresh_hidden(am_measure[i],!pair && !(single&&i>=2));
    refresh_hidden(am_separator,!pair);
    if(pair) night_reading(0,28,ui.bridge.result_grams);
    if(pair||single) night_reading(2,pair?141:28,ui.bridge.result_seconds);
    char spacing[48];
    if(received) {
        caption=spacing_caption(spacing,sizeof(spacing));
        if(ui.bridge.adjustment_checking) {glyph=GBS_ICON_CLOCK;accent=MUTED;}
        else if(spacing_confirmed()) {glyph=GBS_ICON_CHECK;accent=GREEN;}
        else {glyph=GBS_ICON_HELP_CIRCLE;accent=WARN;}
    }
    bool confirmed=received && !ui.bridge.adjustment_checking && spacing_confirmed();
    refresh_hidden(spacing_line,!confirmed);
    if(confirmed) {
        char gaps[72];
        snprintf(gaps,sizeof(gaps),"实磨 %.1f  →  目标 %.1f",ui.bridge.grind_um10/10.,ui.bridge.recipe_um10/10.);
        if(night_width(gaps,&gbs_spacing_16,0)>207)
            snprintf(gaps,sizeof(gaps),"%.1f → %.1f µm",ui.bridge.grind_um10/10.,ui.bridge.recipe_um10/10.);
        refresh_label(spacing_line,gaps);
    }
    const lv_font_t *caption_font=confirmed?&gbs_spacing_18:received?&gbs_spacing_16:&gbs_font_16;
    if(confirmed && night_width(caption,caption_font,0)>185) caption_font=&gbs_spacing_16;
    refresh_font(ui.fields[F_GLANCE_CAPTION],caption_font,0);
    if(ready && !detail) {glyph=GBS_ICON_FLOW_WAIT_GRINDER;accent=MUTED;}
    refresh_hidden(am_phase_question,!question);
    refresh_hidden(ui.phase_icon,metric||question);
    if(!metric&&!question) {
        icon_source(ui.phase_icon,glyph,24);
        refresh_color(ui.phase_icon,LV_STYLE_IMG_RECOLOR,lv_color_hex(accent),0);
    }
    lv_obj_set_pos(ui.fields[F_GLANCE_CAPTION],metric?30:61,amoled_text_y(caption_font,metric?242:221));
    set(F_GLANCE_CAPTION,caption);
    refresh_color(ui.fields[F_GLANCE_CAPTION],LV_STYLE_TEXT_COLOR,lv_color_hex(metric?MUTED:accent),0);

    gbs_scene_t scene=SCENE_WIDE;
    if(received) scene=confirmed?SCENE_CONFIRMED:ui.bridge.adjustment_checking?SCENE_CHECKING:SCENE_UNKNOWN;
    else if(stage==GBS_UI_SENDING) scene=SCENE_SENDING;
    else if(stage==GBS_UI_WAIT && !manual && !closing) {
        const char *phase=ui.bridge.recipe_phase;
        if(recipe_active && (!strcmp(phase,"waiting") || !strcmp(phase,"reading"))) scene=SCENE_GRIND;
        else if(recipe_active && !strcmp(phase,"applying")) scene=SCENE_APPLY;
        else if(!detail) scene=SCENE_WAIT;
    }
    gbs_scene_select(scene,confirmed?(int)ui.bridge.recipe_um10-ui.bridge.grind_um10:0);
}
