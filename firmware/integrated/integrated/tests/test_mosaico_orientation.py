#!/usr/bin/env python3
"""Exercise the S31 display's orientation and touch paths with simulated hardware."""
from pathlib import Path
import re
import subprocess
import tempfile


display = Path(__file__).resolve().parents[1] / "display"
source = (display / "gbs_board_mosaico.c").read_text()
display_source = (display / "gbs_display.c").read_text()


def function(name, code=source):
    match = re.search(r"^(?:static )?(?:gbs_orientation_t|esp_err_t|bool|void) " + name +
                      r"\([^)]*\)\s*\{", code, re.M)
    assert match, name
    depth = 1
    end = match.end()
    while depth:
        depth += (code[end] == "{") - (code[end] == "}")
        end += 1
    return code[match.start():end]


# Cover both startup and later rotation: the first frame must be calibrated too.
assert "ESP_GOTO_ON_ERROR(set_panel_orientation(rotation.current)" in source
assert "if (set_panel_orientation(next)==ESP_OK)" in source

test = r'''
#include "gbs_device_policy.h"
#include <assert.h>
#include <stdatomic.h>
#include <stddef.h>
#define HUB_MOSAICO 1
#define HUB_AMOLED_216 1
enum { ESP_OK, ESP_ERR_NOT_FINISHED, ESP_ERR_INVALID_RESPONSE, ESP_ERR_TIMEOUT };
typedef int esp_err_t;
static gbs_rotation_policy_t rotation;
static atomic_bool panel_off;
static uint8_t command_reg,command_value;
static int command_result, power_on_result, power_off_result;
static bool powered=true;
static esp_err_t bsp_display_on(void)
{
    if (power_on_result==ESP_OK) { powered=true; command_value=0; }
    return power_on_result;
}
static esp_err_t bsp_display_off(void)
{
    if (power_off_result==ESP_OK) powered=false;
    return power_off_result;
}
static esp_err_t command(uint8_t reg,uint8_t value)
{
    assert(powered);
    command_reg=reg; command_value=value; return command_result;
}
'''
test += "\n".join(function(name) for name in
                  ("render_orientation", "set_panel_orientation",
                   "gbs_board_amoled216_orientation", "gbs_board_mosaico_panel_power",
                   "gbs_board_mosaico_panel_is_off"))
test += r'''
static void test_panel(void)
{
    const uint8_t expected_madctl[]={0x60,0x00,0xA0,0xC0};
    const gbs_orientation_t expected_render[]={3,0,1,2};
    const uint16_t points[][2]={{0,0},{479,0},{479,479},{0,479},{123,317}};
    gbs_rotation_policy_init(&rotation);
    assert(rotation.current==GBS_ORIENTATION_USB_RIGHT);
    assert(set_panel_orientation(rotation.current)==0 && command_value==0x60);
    for(unsigned physical=0;physical<4;physical++) {
        rotation.current=(gbs_orientation_t)physical;
        gbs_orientation_t render=gbs_board_amoled216_orientation();
        assert(render==expected_render[physical]);
        assert(rotation.current==(gbs_orientation_t)physical);
        assert(set_panel_orientation(rotation.current)==0);
        assert(gbs_board_mosaico_panel_power(false)==ESP_OK && !powered);
        assert(gbs_board_mosaico_panel_is_off());
        command_reg=0;
        assert(gbs_board_mosaico_panel_power(true)==ESP_OK && powered);
        assert(!gbs_board_mosaico_panel_is_off());
        assert(command_reg==0x36 && command_value==expected_madctl[physical]);
        for(unsigned p=0;p<sizeof(points)/sizeof(points[0]);p++) {
            uint16_t x=points[p][0],y=points[p][1],raw_x=x,raw_y=y,sx,sy;
            /* CO5300 address transform, independent of the touch helper. */
            switch(command_value) {
            case 0x00: break;
            case 0xA0: raw_x=y; raw_y=479-x; break;
            case 0xC0: raw_x=479-x; raw_y=479-y; break;
            case 0x60: raw_x=479-y; raw_y=x; break;
            default: assert(0);
            }
            assert(gbs_device_map_touch(render,raw_x,raw_y,&sx,&sy));
            assert(sx==x && sy==y);
        }
    }
    power_off_result=ESP_ERR_TIMEOUT;
    assert(gbs_board_mosaico_panel_power(false)==ESP_ERR_TIMEOUT && powered);
    assert(!gbs_board_mosaico_panel_is_off());
    power_off_result=ESP_OK;
    assert(gbs_board_mosaico_panel_power(false)==ESP_OK && !powered);
    power_on_result=ESP_ERR_TIMEOUT;
    assert(gbs_board_mosaico_panel_power(true)==ESP_ERR_TIMEOUT && !powered);
    power_on_result=ESP_OK;
    command_result=ESP_ERR_TIMEOUT;
    assert(gbs_board_mosaico_panel_power(true)==ESP_ERR_TIMEOUT && !powered);
    assert(gbs_board_mosaico_panel_is_off());
    command_result=ESP_OK;
    assert(gbs_board_mosaico_panel_power(true)==ESP_OK && powered);
    assert(!gbs_board_mosaico_panel_is_off() && command_value==expected_madctl[rotation.current]);
}

typedef struct { int16_t x,y; } lv_point_t;
typedef struct { lv_point_t point; int state; } lv_indev_data_t;
typedef struct { uint16_t x,y; } esp_lcd_touch_point_data_t;
typedef int lv_indev_drv_t;
enum { WIDTH=480, HEIGHT=480, LV_INDEV_STATE_RELEASED, LV_INDEV_STATE_PRESSED, PERF_TOUCH };
static int touch, read_result;
static unsigned get_calls, backlight=60;
static uint8_t contacts;
static bool irq_low, touch_down, manual_sleep;
static gbs_touch_policy_t touch_policy;
static atomic_int touch_last_error;
static atomic_bool physical_touch_down;
static atomic_uint touch_idle_reports,touch_errors,touch_max_gap,touch_raw,touch_position,touch_presses;
static int64_t clock_us,last_input;
static int64_t esp_timer_get_time(void) { return clock_us; }
static unsigned gbs_ui_brightness(void) { return 60; }
static bool gbs_board_amoled216_touch_active(void) { return irq_low; }
static void record_performance(int kind,int64_t us) { (void)kind; (void)us; }
static esp_err_t esp_lcd_touch_read_data(int handle) { (void)handle; return read_result; }
static esp_err_t esp_lcd_touch_get_data(int handle,esp_lcd_touch_point_data_t *point,uint8_t *count,int max)
{
    (void)handle; assert(max==1 && read_result==ESP_OK);
    ++get_calls; *count=contacts; point->x=111; point->y=222; return ESP_OK;
}
'''
test += "\n".join(function(name, display_source) for name in ("map_touch", "read_touch"))
test += r'''
static void poll(int result,bool interrupt,uint8_t cached_contacts)
{
    lv_indev_data_t data={0};
    read_result=result; irq_low=interrupt; contacts=cached_contacts; clock_us+=50000;
    read_touch(NULL,&data);
    assert((data.state==LV_INDEV_STATE_PRESSED)==touch_policy.visible_down);
    gbs_rotation_policy_update(&rotation,true,touch_down || irq_low,true,0,1,0,clock_us/1000);
}
static void test_touch(void)
{
    gbs_rotation_policy_init(&rotation);
    /* Repeated ACK-only frames while released must let the board rotate. */
    for (int i=0;i<20;i++) poll(ESP_ERR_NOT_FINISHED,false,1);
    assert(atomic_load(&touch_idle_reports)==20 && !touch_down && get_calls==0);
    assert(rotation.current==GBS_ORIENTATION_USB_BOTTOM);
    poll(ESP_ERR_NOT_FINISHED,true,1);
    assert(touch_down && !touch_policy.physical_down && get_calls==0);
    poll(ESP_OK,true,1);
    assert(touch_down && touch_policy.visible_down && atomic_load(&touch_presses)==1);
    for (int i=0;i<20;i++) poll(ESP_ERR_NOT_FINISHED,false,0);
    assert(touch_down && touch_policy.visible_down && get_calls==1);
    assert(!rotation.candidate_valid && atomic_load(&touch_errors)==0 && atomic_load(&touch_last_error)==ESP_OK);
    poll(ESP_ERR_TIMEOUT,false,0);
    assert(touch_down && touch_policy.visible_down && atomic_load(&touch_errors)==1);
    assert(atomic_load(&touch_last_error)==ESP_ERR_TIMEOUT);
    poll(ESP_OK,false,0);
    assert(!touch_down && !touch_policy.physical_down && !touch_policy.visible_down && get_calls==2);
    poll(ESP_ERR_INVALID_RESPONSE,false,1);
    assert(!touch_down && atomic_load(&touch_errors)==1 && get_calls==2);
}
int main(void)
{
    test_panel();
    test_touch();
    return 0;
}
'''

with tempfile.TemporaryDirectory(prefix="gbs-mosaico-orientation-") as directory:
    root = Path(directory)
    (root / "test.c").write_text(test)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-g", "-I", str(display),
                    str(root / "test.c"), str(display / "gbs_device_policy.c"),
                    "-lm", "-o", str(root / "test")], check=True)
    subprocess.run([str(root / "test")], check=True)
print("Mosaico rotation: four calibrated wakes, corner mapping, retry, idle/held touch and gravity passed")
