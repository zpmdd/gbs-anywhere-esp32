# Hardware and feature compatibility

[Overview](../README.md) · [中文](../README.zh-CN.md) · [Deutsch](../README.de.md)

Updated 2026-12-16. **Implemented**, **build-checked** and **field-tested** are
separate claims. Field results apply to a named board and binary, not every
variant of a product family. The [Web Serial package](WEB_INSTALLER.md) contains six experimental integrated builds.

## Boards and source locations

| Board | Build entry | Flash / PSRAM | Display | Source / evidence |
| --- | --- | --- | --- | --- |
| Waveshare ESP32-S3-Touch-LCD-1.69, integrated | `firmware/integrated`: `sh tools/build-integrated.sh touchscreen` | 16 MB / 8 MB octal | 240 × 280, ST7789 / CST816 | [`manes/lcd-169`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/lcd-169). Physical touch, two recipe-follow cups and a separate OTA/scale-state cycle. |
| Waveshare ESP32-S3-Touch-AMOLED-1.75, integrated | `sh tools/build-device.sh` on `manes/amoled-175` | 16 MB / 8 MB octal | 466 × 466 round | [Round panel guide](https://github.com/zpmdd/gbs-anywhere-esp32/blob/manes/amoled-175/docs/AMOLED175.md). Build and simulator checks, physical validation pending. |
| Waveshare ESP32-S3-Touch-LCD-4B, integrated | `sh firmware/integrated/tools/build-integrated.sh lcd4b` on `main` | 16 MB / 8 MB octal | 480 × 480 RGB, ST7701 / GT911 | [LCD 4B guide](https://github.com/zpmdd/gbs-anywhere-esp32/blob/main/docs/LCD4B.md). Earlier field feedback, unresolved black screen. |
| Waveshare ESP32-S3-Touch-AMOLED-2.16, integrated | `firmware/integrated`: `sh tools/build-integrated.sh amoled216` | 16 MB / 8 MB octal | 480 × 480, CO5300 / CST9220 | [AMOLED branch](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/amoled-216). Earlier S3 builds have rotation/touch, battery and cup evidence; an earlier source revision passed an isolated S3 build regression. See [exact-build scope](AMOLED216.md). |
| ESP-Mosaico, ESP32-S31, integrated | `firmware/integrated`: `sh tools/build-integrated.sh mosaico` | 16 MB NOR / 16 MB PSRAM | 480 × 480, CO5300 / CST9220 | [S31 branch](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/s31). `96c43cd7` passed sleep/wake readiness and one recipe-follow cup with acknowledged feedback. [Exact-build evidence; repeatability/endurance pending](MOSAICO.md). |
| ESP32-S3, lightweight companion | Root: `idf.py build` | 8 MB / 8 MB octal | None | `main`. Historical feedback/boot evidence has [build-specific limits](UPSTREAM.md#validation). |
| ESP32-S3, integrated headless | `firmware/integrated`: `sh tools/build-integrated.sh headless` | 8 MB / 8 MB octal | None | `main`. Local build checks; dedicated hardware acceptance pending. |
| Waveshare 1.69-inch, external-Hub preview | Root: `GBS_TOUCHSCREEN=ON` | 16 MB / 8 MB octal | 240 × 280 | [`manes/lcd-169`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/lcd-169). Synthetic UI/client checks; separate Hub required. See [guide](TOUCHSCREEN.md). |

The LCD 1.69 orientation places USB-C on the right. AMOLED automatic rotation
also maps touch to the chosen orientation. This is a board-specific adaptation;
matching a chip name or resolution alone does not establish pin or display
compatibility. Build the square S3 AMOLED profile from
[`manes/amoled-216`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/amoled-216);
use the [device guide](DEVICE_PROFILES.md) for the other boards. Other boards, pinouts and
memory layouts need separate work. S3 and S31 firmware images are not interchangeable.

### Toolchains

- S3 integrated builds: **ESP-IDF 5.5.4**, as pinned in CI. A generic 5.5.0 install
  lacks an API needed by the pinned WebSocket component.
- ESP-Mosaico: a separate **ESP-IDF 6.2 preview** checkout at the revision in
  [MOSAICO.md](MOSAICO.md), with the `esp32s31` toolchain. Build once before host
  checks so IDF downloads the managed cJSON dependency.
- Root companion: ESP-IDF 5.5, native USB Serial/JTAG, host C compiler, Python
  environment and Node.js 18+ for offline tests.
- Native simulators: SDL2, CMake and cJSON from the IDF environment. They use
  synthetic data and do not establish physical display acceptance.

## Grinders

| Model / protocol | Implemented path | Field evidence |
| --- | --- | --- |
| **Mahlkönig E65W GbS** | E65/E80 Generic WiFi client | Actual feedback and integrated recipe-follow cups on the recorded V01.36 setup. |
| **E65T / E80W / E80T GbS** | Same Generic WiFi family | Not physically verified by this port. Confirm the matching menu, firmware and pairing flow before testing. |
| **E64 WS** | Different Xenia-style server protocol | Not implemented in this ESP32 port. The upstream desktop has a separate E64 WS path. |
| Other grinders | None claimed | No compatibility claim. |

The family distinction comes from the
[upstream setup documentation](https://github.com/Skamba/gbs-anywhere#readme).
Upstream model support is not transferred as field acceptance of this C port.
The integrated [USB wizard](WEB_INSTALLER.md) supports pairing. The lightweight root companion imports an existing identity.

## Espresso machines and scales

| Device / feature | Scope |
| --- | --- |
| **La Marzocco Linea Mini R** | The field-tested coffee-machine setup for controls, Cloud results and Brew-by-Weight. |
| Other La Marzocco models | Not independently accepted. Controls depend on the selected machine's capabilities and available Cloud fields. |
| Other brands / manual shot entry | No implementation claimed here. The upstream desktop has a broader integration surface. |
| Machine-paired Brew-by-Weight scale | The machine/Cloud provides measured time and beverage weight. The ESP does not pair directly with the scale. |
| Scale status and battery | Existing dashboard/accessory observations; not continuous power detection. On AMOLED, a gray percentage is history, not evidence that the scale is currently connected. |
| Scale off | Does not gate quick-weight commands. The normal measured-cup workflow still needs actual time and beverage weight; recipe targets are never substituted as measurements. |

Internet, working Cloud authentication, valid time and a selected machine are
required. The local screen and LAN diagnostics do not make the workflow
Cloud-independent.

## Feature matrix

The LCD column covers 1.69 and the S3 AMOLED column covers 2.16. The 1.75
adapts the coffee workflow to a round panel. LCD 4B uses a fixed RGB layout
without camera motion. Both have their own hardware validation gates. All six
integrated profiles use the USB setup wizard, including optional scale and
grinder switches, direct pairing, time-only feedback and steam windows.

| Feature | Lightweight | Integrated LCD | S3 AMOLED | ESP-Mosaico | Integrated headless |
| --- | --- | --- | --- | --- | --- |
| [Mini R notification stream](LIVE_SHOTS.md) | No | Yes | Yes | Yes | LAN API |
| Flow, time, grams and target guides | No | 240 × 280 | 480 × 480 | 480 × 480 | No display |
| Generic WiFi feedback | Yes | Yes | Yes | Yes | Yes |
| Persistent task journal / startup baseline | Yes | Yes | Yes | Yes | Yes |
| Browser status in 8 languages | Yes | Not this UI | Not this UI | Not this UI | Not this UI |
| Coffee-machine controls | No | Yes | Yes | Yes | API; hardware pending |
| Recipe target following | No | Yes | Yes | Yes | Code path; hardware pending |
| Native LVGL controls, history and existing-plan editing | No | Yes | Yes | Yes | No display |
| Authenticated application OTA | No | Yes | Yes | Yes | Yes |
| Framebuffer preview | No | 240 × 280 | 480 × 480 | 480 × 480 | No display |
| Scale battery retained across ESP shutdown | No | Yes | Yes | Yes | API |
| Follow grinder and smart steam policy | No | Yes | Yes | Yes | API |
| Read back spacing after confirmed feedback | No | Yes | Yes | Yes | API |
| Night home, animated equipment and five cup stages | No | 240 × 280 | 480 × 480 | 480 × 480 | No display |
| Device battery, automatic rotation, physical keys and node cues | No | No | Yes | Yes | No board-specific UI |

“Yes” identifies an implemented feature, not acceptance on every board or build.
S3 AMOLED and Mosaico entries refer to their device branches, and the S31
port shares the workflow while using its own board driver. The earlier external-Hub
preview is a separate root application and is intentionally not grouped with
integrated LCD support; see its [scope](TOUCHSCREEN.md).

## Field evidence and open checks

- [Mini R notifications](MOSAICO.md#mini-r-shot-observation) supplied live mass and time on S31. The observer uses the machine connection. It never pairs to the scale. Tare and short-rinse filtering passed offline replay. See the [current builds](PROGRESS.md#usb-firmware-set) for what still needs physical checks.

- LCD recipe following: [one cup in each direction](RECIPE_FOLLOW_ACCEPTANCE.md)
  on `c88791b2`; the reverse cup's physical adjustment was not separately confirmed.
- LCD scale-state update: [off/on/off cycle](SCALE_STATE_ACCEPTANCE.md) on
  `b923fa91`, without a new cup on that binary.
- AMOLED: [power, battery and cup evidence](AMOLED216.md#validation-status-2026-10-23),
  including accepted node cues on `f8b54b1a`; subsequent `211d2963` has local
  UI and startup checks, with the physical cross-cup check still open.
- ESP-Mosaico: `96c43cd7` passed one sleep/wake and new-cup return as detailed
  in [MOSAICO.md](MOSAICO.md#wake-readiness-on-the-home-screen).
  Earlier build `8d4984d3` passed four automatic BLE
  temperature refreshes over 100 seconds with Cloud and grinder ready. USB
  installation and LAN OTA were exercised during the port. Four-direction
  rotation/touch passed on `0436954d`; sound was confirmed on an earlier S31
  build. These precursor results do not establish a complete cup on `8d4984d3`.

Long-duration use, real outages, battery runtime/charging transitions, further
models and production security gates remain open. A completed control, a
measured cup and an acknowledged grinder delivery are different observations.
