# Reproducing the gallery

[Gallery](../GALLERY.md) · [Build profiles](../DEVICE_PROFILES.md) · [Validation](../PROGRESS.md)

The December 16, 2026 refresh uses compiled native screens and synthetic fixtures. No private framebuffer, machine identifier, account, network configuration or raw shot recording is published. The covers and contact sheets arrange the frames for documentation. Their outer frames are decorative.

## Sources

| Files | Renderer and fixture |
| --- | --- |
| `project-cover`, `project-cover-mobile` | Original layouts with the S31 running dial and, on desktop, the 2.16 home screen. |
| `s31-shot-*` | `manes/s31`, source `45e219e`. The approved review renders running, settling, done and missing-mass states. |
| `s31-wake-*`, `s31-subscribing`, `s31-subscription-failed`, `s31-ble-offline` | S31 self-test frames from the same UI. Recovery uses `wake-cloud`. |
| `amoled-home`, `amoled-result`, `amoled175-home`, `amoled175-workflow`, `lcd-home`, `lcd-steam` | Shared S3 source `6875bbf`, workflow frames 1, 3, 7 and 9 on the respective profiles. |
| `amoled-shot`, `amoled175-shot`, `lcd-shot`, `lcd4b-shot`, `lcd4b-home` | S3 shot review, `flow` and `ready` frames. Each uses its own dimensions and palette. |
| `amoled-history`, `amoled-link`, `amoled-settings`, `amoled-warmup` | Square 2.16 review frames `history`, `link-accepted`, `settings` and self-test `boiler-warming-both`. |
| `touchscreen-preview`, `daily-controls-preview`, `schedule-history-preview` | Root simulator, external-Hub client. Rebuilt from its 240 × 280 self-test frames. |
| `web-status-en.jpg`, `web-status-de.jpg` | Original Chrome captures from `a2d9ea6`, using a local read-only demo fixture. The root HTML matches that revision. The file extensions now reflect the original JPEG encoding. |

## Native builds

Use the matching branch, SDL2, CMake, pkg-config and the ESP-IDF 5.5.4 host environment for the simulator's cJSON. This host environment is separate from the S31 firmware SDK. Start in the repository root.

```sh
cmake -S firmware/integrated/integrated/simulator -B build-gallery-square \
  -DCMAKE_BUILD_TYPE=Debug -DHUB_AMOLED_216=ON
cmake --build build-gallery-square
ctest --test-dir build-gallery-square --output-on-failure
mkdir -p build-gallery-square/review build-gallery-square/tests
export SDL_VIDEODRIVER=dummy
build-gallery-square/gbs_touch_simulator --review build-gallery-square/review
build-gallery-square/gbs_touch_simulator --self-test build-gallery-square/tests
```

On `main`, use a fresh build directory per profile. Omit the board option for LCD 1.69, use `-DHUB_AMOLED_175=ON` for the round panel or `-DHUB_LCD4B=ON` for 4B. CTest generates `shot-snapshots` and, on the animated layouts, `workflow-snapshots`. On `manes/s31` use `-DHUB_MOSAICO=ON` in place of the square option and the `approved-snapshots` output. For the root client follow the [external-Hub instructions](../TOUCHSCREEN.md).

Convert an individual frame without resizing it.

```sh
ffmpeg -i build-gallery-square/shot-snapshots/flow.bmp -frames:v 1 -pix_fmt rgb24 -update 1 amoled-shot.png
```

Check phone and desktop covers, chart labels, round edges and Chinese glyphs before publishing. Keep the [license](../../LICENSE) and [third-party notices](../../NOTICE) for LVGL, Noto Sans CJK, Inter, Tabler Icons and other components.
