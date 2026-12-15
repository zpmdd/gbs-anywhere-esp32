/* Display wiring and initialization adapted from Waveshare BSP 2.0.0 (Apache-2.0).
 * Modified to use the application's LVGL 8 owner and bounded error handling.
 * Source blob c96f345de6c32994a380b4cbe27af3de637f00e1; see docs/LCD4B.md. */
#include "driver/ledc.h"
#include "esp_lcd_st7701.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_lcd_panel_io_additions.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_io_expander_tca9554.h"

static esp_io_expander_handle_t expander;
static const st7701_lcd_init_cmd_t lcd_init_cmds[] = {
//  {cmd, { data }, data_size, delay_ms}
    {0x11, (uint8_t[]){0x00}, 0, 120},
    {0xFF, (uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x10}, 5, 0},
    {0xC0, (uint8_t[]){0x3B, 0x00}, 2, 0},
    {0xC1, (uint8_t[]){0x0D, 0x02}, 2, 0},
    {0xC2, (uint8_t[]){0x21, 0x08}, 2, 0},
    {0xCD, (uint8_t[]){0x08}, 1, 0},
    {0xB0, (uint8_t[]){0x00, 0x11, 0x18, 0x0E, 0x11, 0x06, 0x07, 0x08, 0x07, 0x22, 0x04, 0x12, 0x0F, 0xAA, 0x31, 0x18}, 16, 0},
    {0xB1, (uint8_t[]){0x00, 0x11, 0x19, 0x0E, 0x12, 0x07, 0x08, 0x08, 0x08, 0x22, 0x04, 0x11, 0x11, 0xA9, 0x32, 0x18}, 16, 0},
    {0xFF, (uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x11}, 5, 0},
    {0xB0, (uint8_t[]){0x60}, 1, 0},
    {0xB1, (uint8_t[]){0x30}, 1, 0},
    {0xB2, (uint8_t[]){0x87}, 1, 0},
    {0xB3, (uint8_t[]){0x80}, 1, 0},
    {0xB5, (uint8_t[]){0x49}, 1, 0},
    {0xB7, (uint8_t[]){0x85}, 1, 0},
    {0xB8, (uint8_t[]){0x21}, 1, 0},
    {0xC1, (uint8_t[]){0x78}, 1, 0},
    {0xC2, (uint8_t[]){0x78}, 1, 20},
    {0xE0, (uint8_t[]){0x00, 0x1B, 0x02}, 3, 0},
    {0xE1, (uint8_t[]){0x08, 0xA0, 0x00, 0x00, 0x07, 0xA0, 0x00, 0x00, 0x00, 0x44, 0x44}, 11, 0},
    {0xE2, (uint8_t[]){0x11, 0x11, 0x44, 0x44, 0xED, 0xA0, 0x00, 0x00, 0xEC, 0xA0, 0x00, 0x00}, 12, 0},
    {0xE3, (uint8_t[]){0x00, 0x00, 0x11, 0x11}, 4, 0},
    {0xE4, (uint8_t[]){0x44, 0x44}, 2, 0},
    {0xE5, (uint8_t[]){0x0A, 0xE9, 0xD8, 0xA0, 0x0C, 0xEB, 0xD8, 0xA0, 0x0E, 0xED, 0xD8, 0xA0, 0x10, 0xEF, 0xD8, 0xA0}, 16, 0},
    {0xE6, (uint8_t[]){0x00, 0x00, 0x11, 0x11}, 4, 0},
    {0xE7, (uint8_t[]){0x44, 0x44}, 2, 0},
    {0xE8, (uint8_t[]){0x09, 0xE8, 0xD8, 0xA0, 0x0B, 0xEA, 0xD8, 0xA0, 0x0D, 0xEC, 0xD8, 0xA0, 0x0F, 0xEE, 0xD8, 0xA0}, 16, 0},
    {0xEB, (uint8_t[]){0x02, 0x00, 0xE4, 0xE4, 0x88, 0x00, 0x40}, 7, 0},
    {0xEC, (uint8_t[]){0x3C, 0x00}, 2, 0},
    {0xED, (uint8_t[]){0xAB, 0x89, 0x76, 0x54, 0x02, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x20, 0x45, 0x67, 0x98, 0xBA}, 16, 0},
    {0xFF, (uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x00}, 5, 0},
    {0x36, (uint8_t[]){0x00}, 1, 0},
    {0x3A, (uint8_t[]){0x66}, 1, 0},
    {0x21, (uint8_t[]){0x00}, 0, 120},
    {0x29, (uint8_t[]){0x00}, 0, 0},
};

static esp_err_t lcd4b_amplifier(bool enabled)
{
    return expander ? esp_io_expander_set_level(expander, IO_EXPANDER_PIN_NUM_3, enabled) : ESP_ERR_INVALID_STATE;
}

static esp_err_t lcd4b_brightness(unsigned percent)
{
    if (percent > 100) return ESP_ERR_INVALID_ARG;
    ESP_RETURN_ON_ERROR(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 1023*(100-percent)/100), TAG, "backlight duty");
    return ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

static esp_err_t lcd4b_init(esp_lcd_panel_handle_t *out_panel, esp_lcd_touch_handle_t *out_touch)
{
    esp_err_t ret;
    const gpio_config_t key={.pin_bit_mask=1ULL<<0,.mode=GPIO_MODE_INPUT,.pull_up_en=GPIO_PULLUP_ENABLE};
    ESP_RETURN_ON_ERROR(gpio_config(&key),TAG,"BOOT key");
    const i2c_master_bus_config_t i2c={.i2c_port=I2C_NUM_0,.sda_io_num=47,.scl_io_num=48,
        .clk_source=I2C_CLK_SRC_DEFAULT,.glitch_ignore_cnt=7,.flags.enable_internal_pullup=true};
    ESP_GOTO_ON_ERROR(i2c_new_master_bus(&i2c,&bus),failed,TAG,"I2C");
    if (!add_sensor(0x34,&pmu)) ESP_LOGW(TAG,"PMU interface unavailable");
    ESP_GOTO_ON_ERROR(esp_io_expander_new_i2c_tca9554(bus,ESP_IO_EXPANDER_I2C_TCA9554_ADDRESS_000,&expander),failed,TAG,"TCA9554");
    ESP_GOTO_ON_ERROR(esp_io_expander_set_dir(expander,IO_EXPANDER_PIN_NUM_3|IO_EXPANDER_PIN_NUM_5|IO_EXPANDER_PIN_NUM_6,IO_EXPANDER_OUTPUT),failed,TAG,"expander outputs");
    ESP_GOTO_ON_ERROR(lcd4b_amplifier(false),failed,TAG,"amplifier");
    ESP_GOTO_ON_ERROR(esp_io_expander_set_level(expander,IO_EXPANDER_PIN_NUM_6,0),failed,TAG,"touch address");
    vTaskDelay(pdMS_TO_TICKS(200));
    ESP_GOTO_ON_ERROR(esp_io_expander_set_level(expander,IO_EXPANDER_PIN_NUM_5,0),failed,TAG,"touch reset");
    vTaskDelay(pdMS_TO_TICKS(200));
    ESP_GOTO_ON_ERROR(esp_io_expander_set_level(expander,IO_EXPANDER_PIN_NUM_5,1),failed,TAG,"touch release");
    vTaskDelay(pdMS_TO_TICKS(200));
    ESP_GOTO_ON_ERROR(esp_io_expander_set_dir(expander,IO_EXPANDER_PIN_NUM_6,IO_EXPANDER_INPUT),failed,TAG,"touch interrupt");
    const ledc_timer_config_t timer={.speed_mode=LEDC_LOW_SPEED_MODE,.duty_resolution=LEDC_TIMER_10_BIT,
        .timer_num=LEDC_TIMER_1,.freq_hz=5000,.clk_cfg=LEDC_AUTO_CLK};
    const ledc_channel_config_t backlight={.gpio_num=4,.speed_mode=LEDC_LOW_SPEED_MODE,.channel=LEDC_CHANNEL_0,
        .timer_sel=LEDC_TIMER_1,.duty=1023};
    ESP_GOTO_ON_ERROR(ledc_timer_config(&timer),failed,TAG,"backlight timer");
    ESP_GOTO_ON_ERROR(ledc_channel_config(&backlight),failed,TAG,"backlight");

    spi_line_config_t pins={.cs_io_type=IO_TYPE_EXPANDER,.cs_expander_pin=IO_EXPANDER_PIN_NUM_0,
        .scl_io_type=IO_TYPE_EXPANDER,.scl_expander_pin=IO_EXPANDER_PIN_NUM_2,
        .sda_io_type=IO_TYPE_EXPANDER,.sda_expander_pin=IO_EXPANDER_PIN_NUM_1,.io_expander=expander};
    const esp_lcd_panel_io_3wire_spi_config_t io=ST7701_PANEL_IO_3WIRE_SPI_CONFIG(pins,0);
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_io_3wire_spi(&io,&lcd_io),failed,TAG,"panel IO");
    esp_lcd_rgb_panel_config_t rgb={.clk_src=LCD_CLK_SRC_DEFAULT,.psram_trans_align=64,
        .data_width=16,.bits_per_pixel=16,.de_gpio_num=17,.pclk_gpio_num=9,
        .vsync_gpio_num=3,.hsync_gpio_num=46,.disp_gpio_num=-1,
        .data_gpio_nums={40,41,42,2,1,21,8,18,45,38,39,10,11,12,13,14},
        .timings=ST7701_480_480_PANEL_60HZ_RGB_TIMING(),.flags.fb_in_psram=1,
        .num_fbs=1,.bounce_buffer_size_px=480*4};
    const st7701_vendor_config_t vendor={.rgb_config=&rgb,.init_cmds=lcd_init_cmds,
        .init_cmds_size=sizeof(lcd_init_cmds)/sizeof(lcd_init_cmds[0]),.flags.mirror_by_cmd=0};
    const esp_lcd_panel_dev_config_t config={.reset_gpio_num=-1,.rgb_ele_order=LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel=18,.vendor_config=&vendor};
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_st7701(lcd_io,&config,&panel),failed,TAG,"ST7701");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_init(panel),failed,TAG,"panel init");
    esp_lcd_panel_io_i2c_config_t ti=ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    ti.scl_speed_hz=400000;
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_io_i2c(bus,&ti,&touch_io),failed,TAG,"touch IO");
    const esp_lcd_touch_config_t tc={.x_max=480,.y_max=480,.rst_gpio_num=-1,.int_gpio_num=-1};
    ESP_GOTO_ON_ERROR(esp_lcd_touch_new_i2c_gt911(touch_io,&tc,&touch),failed,TAG,"GT911");
    *out_panel=panel; *out_touch=touch;
    return ESP_OK;
failed:
    gbs_board_amoled216_deinit();
    return ret;
}
