/* Secondary pages share the 480-design grid. Fit the live widget tree to
 * the inner circle once, keeping native font rasterization, scroll and input.
 * The home page has its own arc and full-width layout. */
static int round_span(int n) { return (n*3+2)/4; }
static int round_pos(int n) { return 53+round_span(n); }

static const lv_font_t *round_font(const lv_font_t *font)
{
    if(font==&gbs_font_34_bold) return &gbs_font_25_bold;
    if(font==&gbs_font_32) return &gbs_font_24;
    if(font==&gbs_font_28_bold||font==&gbs_font_25_bold||font==&gbs_font_24_bold) return &gbs_font_20;
    if(font==&gbs_font_23_semibold||font==&gbs_font_20_bold) return &gbs_font_16;
    if(font==&gbs_font_23||font==&gbs_font_24) return &gbs_font_18;
    if(font==&gbs_font_19||font==&gbs_font_20) return &gbs_font_15;
    if(font==&gbs_font_18||font==&gbs_font_17||font==&gbs_font_16) return &gbs_font_15;
    if(font==&gbs_spacing_18) return &gbs_spacing_16;
    if(font==&gbs_number_76) return &gbs_number_56;
    if(font==&gbs_number_72||font==&gbs_number_70||font==&gbs_number_68) return &gbs_number_52;
    if(font==&gbs_number_64||font==&gbs_number_60) return &gbs_number_45;
    if(font==&gbs_number_56||font==&gbs_number_55||font==&gbs_number_52) return &gbs_number_40;
    if(font==&gbs_number_48) return &gbs_number_36;
    if(font==&gbs_number_40) return &gbs_number_30;
    if(font==&gbs_number_34) return &gbs_number_27;
    if(font==&gbs_number_31||font==&gbs_number_30) return &gbs_number_24;
    if(font==&gbs_number_28) return &gbs_number_20;
    if(font==&gbs_battery_18) return &gbs_battery_13;
    return font;
}

static void round_layout(lv_obj_t *parent)
{
    int offset=parent==lv_scr_act()?53:0;
    for(unsigned i=0;i<lv_obj_get_child_cnt(parent);i++) {
        lv_obj_t *obj=lv_obj_get_child(parent,i);
        int x=lv_obj_get_x(obj),y=lv_obj_get_y(obj),w=lv_obj_get_width(obj),h=lv_obj_get_height(obj);
        round_layout(obj);
        lv_obj_set_align(obj,LV_ALIGN_TOP_LEFT);
        lv_obj_set_pos(obj,offset+round_span(x),offset+round_span(y));
        if(lv_obj_check_type(obj,&lv_img_class)) {
            struct icon_mask *mask=lv_obj_get_user_data(obj);
            if(mask) icon_source(obj,mask->name,round_span(mask->width));
        } else if(lv_obj_check_type(obj,&lv_label_class)) {
            const lv_font_t *font=round_font(lv_obj_get_style_text_font(obj,0));
            lv_obj_set_style_text_font(obj,font,0);
            lv_obj_set_width(obj,LV_MAX(1,round_span(w)));
            lv_obj_set_height(obj,LV_SIZE_CONTENT);
        } else {
            lv_obj_set_size(obj,LV_MAX(1,round_span(w)),LV_MAX(1,round_span(h)));
            if(lv_obj_has_flag(obj,LV_OBJ_FLAG_CLICKABLE) && !lv_obj_check_type(obj,&lv_slider_class))
                lv_obj_set_ext_click_area(obj,LV_MAX(0,(44-round_span(LV_MIN(w,h)))/2));
        }
    }
}
