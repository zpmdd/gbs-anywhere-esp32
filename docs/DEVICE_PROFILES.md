# Integrated device builds

For prebuilt images and guided pairing, use the [USB installer](WEB_INSTALLER.md).
For source builds, check out the branch for your board. Activate ESP-IDF 5.5.4 for S3 or the
[pinned S31 preview](MOSAICO.md) in a separate shell. Run this from the repository root.

```sh
sh tools/build-device.sh
```

The helper builds the default integrated application for that branch.
For **LCD 4B** run `sh firmware/integrated/tools/build-integrated.sh lcd4b`
on `main` instead. The default `main` helper selects headless. It never flashes
or provisions a board. The output directories below are under `firmware/integrated/`.

| Board | Branch | Profile | Output directory |
| --- | --- | --- | --- |
| ESP32-S3 · Headless | [`main`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/main) | `headless` | `build-integrated-headless` |
| LCD 1.69 | [`manes/lcd-169`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/lcd-169) | `touchscreen` | `build-integrated` |
| [AMOLED 1.75 round](https://github.com/zpmdd/gbs-anywhere-esp32/blob/manes/amoled-175/docs/AMOLED175.md) | [`manes/amoled-175`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/amoled-175) | `amoled175` | `build-integrated-amoled175` |
| AMOLED 2.16 | [`manes/amoled-216`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/amoled-216) | `amoled216` | `build-integrated-amoled216` |
| ESP-Mosaico S31 | [`manes/s31`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/s31) | `mosaico` | `build-integrated-mosaico` |
| [LCD 4B](https://github.com/zpmdd/gbs-anywhere-esp32/blob/main/docs/LCD4B.md) | [`main`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/main) | `lcd4b` | `build-integrated-lcd4b` |

The S3 branches share the same workflow. Each S3 device branch selects its default build from the shared S3 source. The S31 branch retains its
own SDK, board support and reference firmware. A plain root `idf.py build`
selects the separate lightweight companion. Choose the integrated headless
profile for the full coffee-machine workflow. See [Integrated setup](INTEGRATED.md)
and [AMOLED setup](AMOLED216.md). Use only the matching board image and existing
partition layout. Keep a single active grinder client.

## Mini R live display

Five panels show the [shot dial and subscription state](LIVE_SHOTS.md). The
headless build records the same machine events. See [native layouts](GALLERY.md)
and [firmware versions](PROGRESS.md#usb-firmware-set). This feature is
separate from the lightweight root app and the external-Hub preview.

## Cup workflow

The six integrated profiles use the same sequence for recipe matching,
target confirmation, measured shot data and feedback. After a matching
acknowledgement, a bounded read checks the grinder spacing. A timeout can
retry that read once. The feedback is never replayed by the spacing check.
A missing reading leaves the adjustment unknown while preserving the receipt.

LCD 1.69, both S3 AMOLED panels and ESP-Mosaico place device status above the cup and equipment view.
Five workflow nodes, the four weight controls and the two boiler controls
follow in that order. The camera follows the confirmed workflow state.
Waiting for a result does not indicate an observed extraction start.

- These four screens offer 20, 30 and 36 g plus an adjustable fourth key. Hold the
  fourth key to edit it. LCD users can save 35 g there. The LCD uses native
  240 × 280 text, touch targets and a Wi-Fi indicator in the battery position.
- LCD 4B retains its fixed-orientation RGB layout without camera motion.
- The animated S3 panels reuse the native-resolution equipment cutouts for every move.
  The extra S31 zoom assets are omitted to keep the existing 4 MiB OTA slots.
  Tight close-ups can look softer. Battery telemetry, sound, rotation, physical
  buttons and sleep behavior depend on the board and available drivers.
- The headless build uses the authenticated local API. It has no display or
  graphics renderer. Follow-grinder mode keeps network observation available.

## Local API on integrated S3

Use existing LAN authentication. Keep credentials and device data private.

| Method and path | Purpose |
| --- | --- |
| `GET /diagnostics/ble/shots?after=0` | Subscription state and paged machine events on all integrated builds, including S31. |
| `GET /diagnostics/grinder` | Read the receipt and its matching adjustment. Check the state before interpreting the numbers. |
| `GET /controls/steam-policy` and `POST /controls/steam-policy` | Read and configure the local smart steam policy. |
| `POST /controls/grinder-follow` | Headless only. Save an `enabled` boolean when idle. |
| `GET /diagnostics/scale` | Headless only. Inspect the current reading and cached scale battery. |
| `POST /diagnostics/scale/refresh` | Headless only. Request a rate-limited refresh. |

For a confirmed S3 adjustment, `delta_um10` is the target spacing minus the
actual grind spacing in tenths of a micrometre. A positive value means
`coarser`, a negative value means `finer`, and zero means `unchanged`.
The reference S31 build derives the same direction from the two readings.

## Validation

Use `sh tools/check-integrated.sh` from `firmware/integrated/` after the
initial build. The S3 source tree also provides a simulator option
`--shot-review <existing-directory>` for [synthetic flow frames](images/README.md).
The animated layouts also support `--workflow-review <existing-directory>`. Build and simulated checks leave device acceptance
open. Verify actual sleep, reconnection, timing, touch, spacing and OTA on
the exact board and build before relying on them.
