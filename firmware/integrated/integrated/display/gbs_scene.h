#pragma once
#include "lvgl.h"

/* The display task owns this scene. No callbacks into the controller. */
typedef enum {
    SCENE_WIDE, SCENE_GRIND, SCENE_APPLY, SCENE_WAIT, SCENE_SENDING,
    SCENE_CHECKING, SCENE_CONFIRMED, SCENE_UNKNOWN
} gbs_scene_t;
void gbs_scene_open(lv_obj_t *screen);
void gbs_scene_close(void);
void gbs_scene_select(gbs_scene_t stage, int delta_um10);
bool gbs_scene_step(uint32_t now);
bool gbs_scene_active(void);
int32_t gbs_scene_wait_ms(void);
bool gbs_scene_segment_start(void);
