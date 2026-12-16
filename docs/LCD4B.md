# Waveshare ESP32-S3-Touch-LCD-4B

Select **LCD-4B** in the [USB installer](WEB_INSTALLER.md). Use the
ESP32-S3 USB data port (connector 10). The following build command targets
`main`. The default headless build is incompatible with this screen.
An earlier user installation completed setup and grinder feedback. A later
report of a display going dark after power-on is still open. Use USB diagnostics
to capture an event before changing the configuration. The current build retains the fixed RGB layout and adds
[Mini R live flow](LIVE_SHOTS.md). It passed compilation and simulator checks.
The dark-screen report still needs a hardware diagnosis.
Do not flash the AMOLED 2.16 image onto this board.

```sh
sh firmware/integrated/tools/build-integrated.sh lcd4b
```

| Fixed RGB home | Shot display |
| :---: | :---: |
| ![4B home](images/lcd4b-home.png) | ![4B flow dial](images/lcd4b-shot.png) |

These are simulator renders. The board uses the same S31-derived 480 × 480 UI, account setup, grinder/pairing workflow,
feature controls, recipe logic and configurable steam policy. The shared board
services reuse AXP2101/QMI8658 and ES8311 code with board-specific wiring.
ST7701 uses RGB DMA with a PSRAM framebuffer; tiles remain RGB565 little endian
and are acknowledged after synchronous copying. GT911 is polled through I2C.

| Interface | Pins |
| --- | --- |
| I2C SDA / SCL | 47 / 48 |
| RGB VSYNC / HSYNC / DE / PCLK | 3 / 46 / 17 / 9 |
| RGB data 0–15 | 40, 41, 42, 2, 1, 21, 8, 18, 45, 38, 39, 10, 11, 12, 13, 14 |
| Backlight | 4, active low |
| Panel control CS / SCL / SDA | TCA9554 bits 0 / 2 / 1 |
| GT911 reset / interrupt | TCA9554 bits 5 / 6 |
| Audio MCLK / BCLK / LRCK / data | 5 / 16 / 7 / 6 |
| Amplifier enable | TCA9554 bit 3 |

Source: [official board documentation](https://docs.waveshare.net/ESP32-S3-Touch-LCD-4B/)
and Waveshare BSP 2.0.0, source blob
`c96f345de6c32994a380b4cbe27af3de637f00e1` in
[`esp32_s3_touch_lcd_4b.c`](https://github.com/waveshareteam/Waveshare-ESP32-components/blob/master/bsp/esp32_s3_touch_lcd_4b/esp32_s3_touch_lcd_4b.c).
The initialization table and board wiring are adapted under Apache-2.0;
see `firmware/integrated/integrated/display/LICENSE-Waveshare`.
The full BSP's LVGL 9 owner is not imported into the existing LVGL 8 UI.

Physical acceptance must check boot from erased application NVS, RGB colors and
stability with Wi-Fi/BLE active, all four touch corners, brightness polarity,
USB connector selection, battery readings and audio. Rotation is deliberately
fixed until the board's actual IMU axes and touch coordinates are calibrated.
BOOT is handled after boot; PWR remains the PMU power key. Microphone/RTC features
are not used by the coffee workflow.
