#include <stdlib.h>
/* The display draws a read-only layer above the current page. Leave its controls, drafts,
 * receipt handling and navigation stack intact for the return from the shot. */
LV_FONT_DECLARE(gbs_shot_caption);
LV_FONT_DECLARE(gbs_shot_number);

enum { SHOT_AXIS=0x97b4d3, SHOT_GRID=0x273b56, SHOT_TRACK=0x243b57,
#if !defined(HUB_AMOLED_216)
       PLOT_LEFT=28, PLOT_RIGHT=219, PLOT_TOP=158, PLOT_BOTTOM=251,
       CENTER=120, ARC_Y=97, RADIUS=89, STATUS_Y=104, READING_Y=146, DIAL_Y=73, NARROW=1 };
#elif defined(HUB_AMOLED_175)
       PLOT_LEFT=101, PLOT_RIGHT=373, PLOT_TOP=263, PLOT_BOTTOM=377,
       CENTER=233, ARC_Y=166, RADIUS=147, STATUS_Y=179, READING_Y=239, DIAL_Y=128, NARROW=1 };
#else
       PLOT_LEFT=51, PLOT_RIGHT=445, PLOT_TOP=286, PLOT_BOTTOM=423,
       CENTER=240, ARC_Y=178, RADIUS=165, STATUS_Y=198, READING_Y=256, DIAL_Y=143, NARROW=0 };
#endif

static int shot_width(const char *s,const lv_font_t *font,int spacing)
{
    return lv_txt_get_width(s,strlen(s),font,spacing,LV_TEXT_FLAG_NONE);
}

static struct {
    gbs_shot_t shot;
    lv_obj_t *layer, *caption, *status, *number[3], *unit[3];
    int64_t next_ms;
    float angle_from, angle, fraction;
    int max_rate, max_s, max_g, step_s, step_g;
    int tenths;
} dial;

static void shot_line(lv_draw_ctx_t *ctx, int x1, int y1, int x2, int y2, int width, uint32_t color, bool dashed)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.width=width; d.color=lv_color_hex(color);
    if(dashed) { d.dash_width=6; d.dash_gap=4; }
    else if(width>1) d.round_start=d.round_end=true;
    lv_draw_line(ctx,&d,&(lv_point_t){x1,y1},&(lv_point_t){x2,y2});
}

static void shot_dot(lv_draw_ctx_t *ctx, int x, int y, int r, uint32_t color, lv_opa_t opacity)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color=lv_color_hex(color); d.bg_opa=opacity; d.radius=LV_RADIUS_CIRCLE;
    lv_draw_rect(ctx,&d,&(lv_area_t){x-r,y-r,x+r-1,y+r-1});
}

// Small tick labels are drawn directly, with no per-frame LVGL object allocation.
static void shot_text(lv_draw_ctx_t *ctx, int x, int y, const char *text, uint32_t color, const lv_font_t *font)
{
    int w=shot_width(text,font,0);
    lv_area_t bounds={x-w/2,y-font->line_height/2,x-w/2+w+1,y+font->line_height/2+1};
    if(!_lv_area_is_on(&bounds,ctx->clip_area)) return;
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font=font; d.color=lv_color_hex(color);
    lv_draw_label(ctx,&d,&bounds,text,NULL);
}

static lv_point_t shot_radial(int degrees,int radius)
{
    return (lv_point_t){CENTER + lv_trigo_sin(degrees+90)*radius/32768,
                       ARC_Y + lv_trigo_sin(degrees)*radius/32768};
}

static void shot_arc(lv_draw_ctx_t *ctx)
{
    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.width=COMPACT?8:13; arc.color=lv_color_hex(SHOT_TRACK); arc.rounded=true;
    const lv_point_t center={CENTER,ARC_Y};
    lv_draw_arc(ctx,&arc,&center,RADIUS,175,5);
    int end=175+lroundf(dial.angle*190);
    bool known=isfinite(dial.shot.phase==SHOT_COMPLETE ? dial.shot.peak : dial.shot.rate);
    if(known) {
        arc.color=lv_color_hex(WARN);
        if(end>175) lv_draw_arc(ctx,&arc,&center,RADIUS,175,end%360);
        lv_point_t p=shot_radial(end,RADIUS-arc.width/2);
        shot_dot(ctx,p.x,p.y,COMPACT?8:13,WARN,45);
        shot_dot(ctx,p.x,p.y,COMPACT?7:11,WARN,255);
        shot_dot(ctx,p.x,p.y,COMPACT?5:8,TEXT,255);
    }
    for(int i=0;i<=18;i++) {
        int degrees=175+(190*i+9)/18;
        lv_point_t a=shot_radial(degrees,RADIUS-(COMPACT?13:23)),b=shot_radial(degrees,RADIUS-(COMPACT?(i%3?16:20):(i%3?28:34)));
        shot_line(ctx,a.x,a.y,b.x,b.y,i%3?1:2,known&&degrees<=end?WARN:SHOT_AXIS,false);
        if(i%6==0 && (!COMPACT || i==0 || i==18)) {
            char tick[16]; snprintf(tick,sizeof(tick),"%d",dial.max_rate*(i/6)/3);
            lv_point_t p=shot_radial(degrees,RADIUS-(COMPACT?29:49));
            shot_text(ctx,p.x,p.y,tick,MUTED,COMPACT?&gbs_font_10:&gbs_number_16);
        }
    }
    if(NARROW) return;
    shot_line(ctx,188,93,194,93,1,WARN,false);
    shot_line(ctx,190,97,194,97,1,WARN,false);
    int x=dial.shot.phase==SHOT_RUNNING?206:198;
    shot_dot(ctx,x,198,8,GOLD,58);
    if(dial.shot.phase==SHOT_RUNNING) shot_dot(ctx,x,198,4,GOLD,255);
    else {
        shot_dot(ctx,x,198,8,GOLD,255);
        shot_dot(ctx,x,198,6,BG,255);
        if(dial.shot.phase==SHOT_COMPLETE) {
            shot_line(ctx,x-3,198,x-1,200,2,GOLD,false);
            shot_line(ctx,x-1,200,x+3,196,2,GOLD,false);
        } else {
            shot_line(ctx,x,194,x,198,1,GOLD,false);
            shot_line(ctx,x,198,x+3,200,1,GOLD,false);
        }
    }
}

static int shot_x(float seconds)
{
    return PLOT_LEFT+lroundf(seconds*(PLOT_RIGHT-PLOT_LEFT)/dial.max_s);
}

static int shot_y(float grams)
{
    return PLOT_BOTTOM-lroundf(grams*(PLOT_BOTTOM-PLOT_TOP)/dial.max_g);
}

static void shot_trace(lv_draw_ctx_t *ctx)
{
    const gbs_shot_t *s=&dial.shot;
    int x=0,y=0;
    for(unsigned i=0;i<s->count;i++) {
        int px=x, py=y;
        x=shot_x(s->points[i].seconds); y=shot_y(s->points[i].grams);
        if(!i || s->points[i].gap_before) continue;
        if(i+1==s->count) {
            x=px+lroundf((x-px)*dial.fraction);
            y=py+lroundf((y-py)*dial.fraction);
        }
        if(x>px && (y<PLOT_BOTTOM || py<PLOT_BOTTOM) && px<=ctx->clip_area->x2 && x>=ctx->clip_area->x1) {
            lv_draw_mask_line_param_t mask;
            lv_draw_mask_line_points_init(&mask,px,py,x,y,LV_DRAW_MASK_LINE_SIDE_BOTTOM);
            int id=lv_draw_mask_add(&mask,NULL);
            if(id>=0) {
                lv_draw_mask_fade_param_t fade;
                lv_area_t area={px,y<py?y:py,x-1,PLOT_BOTTOM-1};
                lv_draw_mask_fade_init(&fade,&area,90,PLOT_TOP,3,PLOT_BOTTOM);
                int fade_id=lv_draw_mask_add(&fade,NULL);
                lv_draw_rect_dsc_t fill;
                lv_draw_rect_dsc_init(&fill);
                fill.bg_color=lv_color_hex(0x6eaefb); fill.bg_opa=fade_id<0?36:LV_OPA_COVER;
                lv_draw_rect(ctx,&fill,&area);
                if(fade_id>=0) lv_draw_mask_remove_id(fade_id);
                lv_draw_mask_free_param(&fade);
                lv_draw_mask_remove_id(id);
            }
            lv_draw_mask_free_param(&mask);
        }
        shot_line(ctx,px,py,x,y,3,GOLD,false);
    }
    if(s->phase==SHOT_COMPLETE && isfinite(s->grams)) {
        if(s->count) shot_dot(ctx,x,y,4,GOLD,255);
        x=shot_x(s->seconds); y=shot_y(s->grams);
        shot_dot(ctx,x,y,10,GOLD,48);
        shot_dot(ctx,x,y,6,TEXT,255);
        shot_dot(ctx,x,y,4,BG,255);
    } else if(s->count && isfinite(s->grams)) {
        shot_dot(ctx,x,y,12,GOLD,44);
        shot_dot(ctx,x,y,6,TEXT,255);
        shot_dot(ctx,x,y,4,GOLD,255);
    }
}

static void shot_plot(lv_draw_ctx_t *ctx)
{
    const gbs_shot_t *s=&dial.shot;
    char text[32];
    int tx=shot_x(s->goal_s), ty=shot_y(s->goal_g);
    const lv_font_t *axis_font=COMPACT?&gbs_font_10:&gbs_number_16;
    const lv_font_t *guide=COMPACT?&gbs_font_12:&gbs_font_16;
    shot_text(ctx,PLOT_LEFT-(COMPACT?11:20),PLOT_TOP-2,"g",GOLD,axis_font);
    for(int g=0;g<dial.max_g;g+=dial.step_g) {
        int y=shot_y(g);
        if(g && (!s->goal_g || abs(y-ty)>2)) shot_line(ctx,PLOT_LEFT,y,PLOT_RIGHT,y,1,SHOT_GRID,false);
        shot_line(ctx,PLOT_LEFT-4,y,PLOT_LEFT,y,1,SHOT_AXIS,false);
        snprintf(text,sizeof(text),"%d",g);
        const lv_font_t *axis=g>=1000?&gbs_font_10:axis_font;
        shot_text(ctx,PLOT_LEFT-(COMPACT?6:12)-shot_width(text,axis,0)/2,y,text,SHOT_AXIS,axis);
    }
    for(int t=0;t<=dial.max_s;t+=dial.step_s) {
        int x=shot_x(t);
        bool target=s->goal_s>0 && abs(x-tx)<=2;
        if(t && !target) shot_line(ctx,x,PLOT_TOP+5,x,PLOT_BOTTOM,1,SHOT_GRID,false);
        shot_line(ctx,x,PLOT_BOTTOM,x,PLOT_BOTTOM+4,1,SHOT_AXIS,false);
        snprintf(text,sizeof(text),"%d%s",t,t==dial.max_s?" s":"");
        if(!NARROW || t==dial.max_s || (!((t/dial.step_s)%2) && x<PLOT_RIGHT-28))
            shot_text(ctx,x,PLOT_BOTTOM+(COMPACT?13:21),text,target?TEXT:SHOT_AXIS,axis_font);
    }
    shot_line(ctx,PLOT_LEFT,PLOT_TOP+3,PLOT_LEFT,PLOT_BOTTOM,1,SHOT_AXIS,false);
    shot_line(ctx,PLOT_LEFT,PLOT_BOTTOM,PLOT_RIGHT,PLOT_BOTTOM,1,SHOT_AXIS,false);
    if(s->goal_g>0) shot_line(ctx,PLOT_LEFT,ty,PLOT_RIGHT,ty,2,GOLD,true);
    if(s->goal_s>0) shot_line(ctx,tx,PLOT_TOP+(NARROW?20:2),tx,PLOT_BOTTOM,2,TEXT,true);
    if(s->goal_g>0 && s->goal_s>0) {
        shot_dot(ctx,tx,ty,4,TEXT,255);
        shot_dot(ctx,tx,ty,2,BG,255);
    }
    shot_trace(ctx);
    if(s->goal_g>0) {
        snprintf(text,sizeof(text),"目标 %.*f g",s->goal_g==floor(s->goal_g)?0:1,s->goal_g);
        shot_text(ctx,PLOT_LEFT+6+shot_width(text,guide,0)/2,PLOT_TOP+8,text,GOLD,guide);
    }
    if(s->goal_s>0) {
        snprintf(text,sizeof(text),"目标 %.*f s",s->goal_s==floor(s->goal_s)?0:1,s->goal_s);
        int offset=shot_width(text,guide,0)/2+6;
        int x=NARROW ? PLOT_RIGHT-offset : tx<260 ? LV_MAX(tx,158)+offset : tx-offset;
        shot_text(ctx,x,PLOT_TOP+8,text,TEXT,guide);
    }
}

static void shot_draw(lv_event_t *event)
{
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(event);
    if(ctx->clip_area->y1<STATUS_Y+16) shot_arc(ctx);
    if(NARROW) {
        shot_line(ctx,CENTER,READING_Y-(COMPACT?22:35),CENTER,READING_Y,1,LINE,false);
        if(ctx->clip_area->y2>=PLOT_TOP-12) shot_plot(ctx);
        return;
    }
    if(ctx->clip_area->y2>=218 && ctx->clip_area->y1<=260) {
        shot_line(ctx,240,221,240,256,1,LINE,false);
        shot_dot(ctx,39,241,12,MUTED,255);
        shot_dot(ctx,39,241,10,BG,255);
        shot_line(ctx,39,241,43,236,2,MUTED,false);
        shot_line(ctx,36,226,42,226,2,MUTED,false);
        shot_line(ctx,39,226,39,229,2,MUTED,false);
        shot_line(ctx,47,233,50,230,2,MUTED,false);
        lv_draw_rect_dsc_t scale;
        lv_draw_rect_dsc_init(&scale);
        scale.bg_opa=LV_OPA_TRANSP; scale.radius=6; scale.border_width=2;
        scale.border_color=lv_color_hex(GOLD);
        lv_draw_rect(ctx,&scale,&(lv_area_t){271,227,296,252});
        shot_line(ctx,278,237,282,235,2,GOLD,false);
        shot_line(ctx,282,235,286,235,2,GOLD,false);
        shot_line(ctx,286,235,290,237,2,GOLD,false);
        shot_line(ctx,284,240,286,235,2,GOLD,false);
    }
    if(ctx->clip_area->y2>=272) shot_plot(ctx);
}

static void shot_open(void)
{
    dial.layer=box(lv_layer_top(),0,0,2*CENTER,COMPACT?280:2*CENTER,BG);
    lv_obj_set_style_radius(dial.layer,0,0);
    lv_obj_add_flag(dial.layer,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(dial.layer,shot_draw,LV_EVENT_DRAW_MAIN,NULL);
    if(!NARROW) icon(dial.layer,GBS_ICON_FLOW_DROP,193,83,20,WARN);
    dial.caption=label(dial.layer,"",NARROW?CENTER-45:216,COMPACT?34:NARROW?71:84,90,&gbs_shot_caption,WARN);
    if(NARROW) centered(dial.caption);
    dial.status=label(dial.layer,"",CENTER-(NARROW?52:40),STATUS_Y-(COMPACT?8:11),104,
                      COMPACT?&gbs_font_14:&gbs_font_17,MUTED);
    centered(dial.status);
    for(int i=0;i<3;i++) {
        dial.number[i]=label(dial.layer,"",0,0,200,&gbs_number_48,i==2?GOLD:TEXT);
        if(!i) lv_obj_set_style_text_letter_space(dial.number[i],2,0);
        dial.unit[i]=label(dial.layer,i==0?"g/s":i==1?"s":"g",0,0,52,
            COMPACT?&gbs_number_16:i==0?&gbs_number_27:&gbs_number_24,i==0?WARN:i==1?MUTED:GOLD);
    }
}

static void shot_number_label(int i, double value)
{
    char text[24]="—";
    if(isfinite(value)) snprintf(text,sizeof(text),"%.1f",value);
    const lv_font_t *font=COMPACT?(i==0?&gbs_number_40:&gbs_number_28):i==0?(NARROW?&gbs_number_70:&gbs_shot_number):&gbs_number_48;
    const lv_font_t *unit=COMPACT?&gbs_number_16:i==0?&gbs_number_27:&gbs_number_24;
    int max_width=COMPACT?(i==0?99:88):i==0?181:128;
    if(shot_width(text,font,0)>max_width) font=COMPACT?&gbs_number_24:i==0?&gbs_number_70:&gbs_number_40;
    if(shot_width(text,font,0)>max_width) font=COMPACT?&gbs_number_18:&gbs_number_32;
    int tracking=i==0?2:0;
    int width=shot_width(text,font,tracking), gap=i==0?8:4;
    int x=(i==0?CENTER:NARROW?(i==1?CENTER/2:CENTER*3/2):i==1?136:379)-(width+gap+shot_width(lv_label_get_text(dial.unit[i]),unit,0))/2;
    int baseline=i==0?DIAL_Y+(font->line_height-font->base_line)/2:READING_Y;
    refresh_font(dial.number[i],font,0);
    refresh_label(dial.number[i],text);
    lv_obj_set_width(dial.number[i],width+2);
    lv_obj_set_pos(dial.number[i],x,baseline-font->line_height+font->base_line);
    lv_obj_set_width(dial.unit[i],shot_width(lv_label_get_text(dial.unit[i]),unit,0)+2);
    lv_obj_set_pos(dial.unit[i],x+width+gap,baseline-unit->line_height+unit->base_line);
}

static void shot_ranges(void)
{
    const gbs_shot_t *s=&dial.shot;
    dial.max_rate=3;
    if(s->peak>3) dial.max_rate=3*(int)ceil(s->peak/3);
    double seconds=fmax(s->seconds,s->goal_s+5);
    dial.step_s=seconds<=40?5:seconds<=80?10:seconds<=160?20:seconds<=400?50:100;
    dial.max_s=dial.step_s*(int)ceil(fmax(seconds,35)/dial.step_s);
    // Preserve the scale as the final drops take a shot slightly past its target.
    double grams=fmax(fmax(s->max_g,s->grams)/1.06,s->goal_g);
    dial.step_g=grams<=20?5:grams<=50?10:grams<=100?20:grams<=250?50:grams<=500?100:grams<=1000?200:1000;
    int ticks=(int)ceil(grams/dial.step_g);
    dial.max_g=(ticks<4?4:ticks)*dial.step_g*6/5;
}

static float shot_ease(float t)
{
    t=fminf(1,fmaxf(0,t));
    return t*t*(3-2*t);
}

bool gbs_ui_shot_step(const gbs_shot_event_t *event, int64_t now)
{
    gbs_shot_t *s=&dial.shot;
    if(!event && (!dial.layer || now<dial.next_ms)) return dial.layer!=NULL;
    int64_t previous=s->last_ms;
    gbs_shot_phase_t phase=s->phase;
    if(event) {
        double grams=NAN, seconds=NAN;
        if(event->kind==SHOT_START) {
            if(ui.machine.available && !ui.machine.stale && !ui.machine.scale_disabled)
                grams=event->dose==1?ui.machine.dose1:event->dose==2?ui.machine.dose2:ui.machine.weight;
            if(ui.bridge.job && !ui.bridge.pending && !ui.bridge.canceling) {
                seconds=ui.bridge.target_seconds;
                if(!(grams>0)) grams=ui.bridge.target_grams;
            }
            dial.angle=0;
            dial.tenths=-1;
        }
        gbs_shot_accept(s,event,grams,seconds);
    }
    double time=gbs_shot_clock(s,now);
    if(s->phase==SHOT_HIDDEN || s->phase==SHOT_PENDING) {
        if(dial.layer) { lv_obj_del(dial.layer); dial.layer=NULL; }
        return false;
    }
    bool changed=!dial.layer || previous!=s->last_ms || phase!=s->phase || (event && event->kind==SHOT_START);
    if(!dial.layer) shot_open();
    if(changed) {
        dial.angle_from=dial.angle;
        shot_ranges();
        bool done=s->phase==SHOT_COMPLETE, wait=s->phase==SHOT_SETTLING;
        refresh_label(dial.caption,done?"峰值流速":wait?"末段流速":"实时流速");
        refresh_label(dial.status,done?"萃取完成":wait?"确认重量":"萃取中");
        shot_number_label(0,done?s->peak:s->rate);
        shot_number_label(2,s->grams);
    }
    int tenths=(int)lround(time*10);
    if(dial.tenths!=tenths) {
        dial.tenths=tenths;
        shot_number_label(1,tenths/10.);
    }
    float age=(float)(now-s->last_ms);
    float rate=s->phase==SHOT_COMPLETE?s->peak:s->rate;
    float end=isfinite(rate)?rate/dial.max_rate:0;
    float angle=dial.angle_from+(end-dial.angle_from)*shot_ease(age/(s->phase==SHOT_COMPLETE?400:320));
    float fraction=s->phase==SHOT_RUNNING?shot_ease(age/190):1;
    if(changed || angle!=dial.angle)
        lv_obj_invalidate_area(dial.layer,&(lv_area_t){CENTER-RADIUS-14,0,CENTER+RADIUS+14,STATUS_Y+12});
    if(changed || fraction!=dial.fraction)
        lv_obj_invalidate_area(dial.layer,&(lv_area_t){0,PLOT_TOP-12,2*CENTER-1,PLOT_BOTTOM+34});
    dial.angle=angle;
    dial.fraction=fraction;
    dial.next_ms=now+32;
    return true;
}
