# Waveshare ESP32-S3-Touch-AMOLED-1.75

Select **AMOLED 1.75** in the [USB installer](WEB_INSTALLER.md). Back up the board before its first physical test.

Experimental round profile for the ESP32-S3R8 with 16 MiB flash and 8 MiB
octal PSRAM. Confirm the board marking before installation. The 2.16-inch
square image and the ESP32-S31 Mosaico image are incompatible with this panel.
Hardware acceptance is pending.

| Ready | Live flow |
| :---: | :---: |
| ![Round home](images/amoled175-home.png) | ![Round shot dial](images/amoled175-shot.png) |

The [Mini R display](LIVE_SHOTS.md) keeps the gauge and axes inside the circular panel. The workflow below shows target application and a confirmed receipt. All examples use synthetic data.

![Ready, target application and confirmed spacing](images/amoled175-workflow.png)

## Build

Use ESP-IDF 5.5.4 for ESP32-S3. From branch `manes/amoled-175` at the repository root run

```sh
sh tools/build-device.sh
```

The build directory is `firmware/integrated/build-integrated-amoled175`.
Check `flash_args` for the bootloader, partition table, OTA data and application.
The 16 MiB layout reserves three 4 MiB application slots. Initial installation
requires USB and the matching partition table. An application binary alone is
insufficient. Check the installed board and partition layout before any OTA.
The integrated model string is `lamabuddy-esp32s3-amoled175` and the mDNS host
is `lamabuddy-amoled175.local`. Use `--profile amoled175` for private NVS
preparation if needed. Follow [integrated setup](INTEGRATED.md) and keep one
active grinder client. Never transfer an active identity to a second board.

## Display and controls

The 466 × 466 screen uses an arc for status and navigation. The cup workflow,
four target weights, long press on the fourth key, smart steam and feedback
checks use the integrated S3 implementation. Camera motion follows the
existing workflow states. The waiting view does not assert an extraction
start. The simulator images above use synthetic values.

| Interface | Wiring and behavior |
| --- | --- |
| CO5300 RGB565 | QSPI clock 38, data 4–7, CS 12, reset 39. Use columns 6–471 and rows 0–465. Rotate partial tiles before transfer to preserve the address window. |
| CST9217 | I²C SDA 15, SCL 14, reset 40, interrupt 11. Mirror both axes, reject points beyond the circle and undo the tile rotation. |
| Power | AXP2101 gauge. Read TCA9554 input P4 for a short power-key gesture. Leave long holds to hardware. GPIO18 stays available for expansion. |
| Orientation and sound | QMI8658, BOOT on GPIO0 and ES8311 with amplifier enable on GPIO46. Verify sensor axes and audio on the exact board revision. |

See the [Waveshare hardware reference](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75/blob/main/HARDWARE_REFERENCE.md)
and [Waveshare board support package](https://github.com/waveshareteam/Waveshare-ESP32-components/blob/master/bsp/esp32_s3_touch_amoled_1_75/esp32_s3_touch_amoled_1_75.c)
(source blob `9e78cd436c483b2f874575f9eaa4a3a117e1fc72`).

## Offline checks

With ESP-IDF exported, SDL2, pkg-config and CMake installed, run

```sh
cd firmware/integrated
sh tools/check-integrated.sh
cmake -S integrated/simulator -B build-simulator-round -DHUB_AMOLED_175=ON -DCMAKE_BUILD_TYPE=Debug
cmake --build build-simulator-round
ctest --test-dir build-simulator-round --output-on-failure
```

Use `build-simulator-round/gbs_touch_simulator --review <existing-directory>`
for page captures and `--workflow-review <existing-directory>` for the cup
sequence. Both run offline. Use `SDL_VIDEODRIVER=dummy` without a display.
These checks cover synthetic touch, glyphs, the four rotations and feedback
display. Validate physical color and alignment, touch near the rim, gravity,
wake gestures, battery, sound, sustained animation, OTA and a real cup on
the target board before relying on the firmware.
