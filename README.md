<p align="center">
  <a href="README.md">English</a> · <a href="README.zh-CN.md">简体中文</a> · <a href="README.de.md">Deutsch</a>
</p>

# LamaBuddy · USB installer

**Installer branch.** Extract the entire ZIP. Start the wizard from the repository root. [USB](installer/README.md) · [Pairing](docs/FRIEND_ONBOARDING.md) · [Hosting](docs/SITE_ACCESS.md)

Run `python3 installer/serve.py` · Windows `py -3 installer/serve.py` · [Chrome / Edge](http://127.0.0.1:8765/)

Bring a Mahlkönig GbS grinder and a La Marzocco Linea Mini R together on one ESP32. Follow the grinder recipe, watch the shot and check the grinder’s receipt. The board runs without an always-on computer. La Marzocco Cloud still requires internet access.

[![CI · main](https://github.com/zpmdd/gbs-anywhere-esp32/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/zpmdd/gbs-anywhere-esp32/actions/workflows/ci.yml) [![AGPL-3.0-or-later](https://img.shields.io/badge/license-AGPL--3.0--or--later-456487)](LICENSE) [![Experimental](https://img.shields.io/badge/status-experimental-c58039)](docs/PROGRESS.md)

<picture>
  <source media="(max-width: 640px)" srcset="docs/images/project-cover-mobile.png">
  <img src="docs/images/project-cover.png" width="100%" alt="LamaBuddy home and Mini R flow dial">
</picture>

[**Download USB installer**](https://github.com/zpmdd/gbs-anywhere-esp32/archive/refs/heads/manes/web-installer.zip) · [Setup guide](docs/WEB_INSTALLER.md) · [Screens](docs/GALLERY.md) · [Compatibility](docs/COMPATIBILITY.md) · [Changelog](CHANGELOG.md)

## One cup, three checkpoints

| Recipe target | Flow in g/s | Grinder receipt |
| :---: | :---: | :---: |
| ![Recipe target](docs/images/amoled-link.png) | ![Flow in g/s](docs/images/s31-shot-running.png) | ![Grinder receipt](docs/images/amoled-result.png) |

*Native simulator examples with independent demo values.*

1. **Grind.** Check the target on the machine after the ESP matches the recipe. The home heading warns if the shot subscription is pending or unavailable.
2. **Brew.** The Mini R sends time and, with its paired scale, live grams via Bluetooth. The dial estimates g/s. The curve plots weight over time with dashed target guides. The observer leaves the machine in charge of stopping the shot.
3. **Check the result.** The timer freezes when the valve closes. The machine reports settled grams later. The grinder acknowledgement and any spacing adjustment appear separately.

[Read the dial and troubleshoot Bluetooth](docs/LIVE_SHOTS.md) · [S31 field observations](docs/MOSAICO.md#mini-r-shot-observation)

## Choose the board

| Integrated board | Pixels | Source branch | Build profile |
| --- | --- | --- | --- |
| [ESP32-S3 N8R8](docs/DEVICE_PROFILES.md) | — | [`main`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/main) | `headless` |
| [Waveshare LCD 1.69](docs/INTEGRATED.md) | 240 × 280 | [`manes/lcd-169`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/lcd-169) | `touchscreen` |
| [Waveshare AMOLED 1.75](docs/AMOLED175.md) | 466 × 466 | [`manes/amoled-175`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/amoled-175) | `amoled175` |
| [Waveshare AMOLED 2.16](docs/AMOLED216.md) | 480 × 480 | [`manes/amoled-216`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/amoled-216) | `amoled216` |
| [Waveshare LCD 4B](docs/LCD4B.md) | 480 × 480 | [`main`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/main) | `lcd4b` |
| [ESP-Mosaico S31](docs/MOSAICO.md) | 480 × 480 | [`manes/s31`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/s31) | `mosaico` |

**Check the model printed on the board.** USB cannot distinguish S3 panels. The round 1.75 awaits hardware testing. The 4B has an open dark-screen report. Headless provides authenticated LAN diagnostics. Only the S31 has real-cup evidence for this flow display on an earlier build.

## Install over USB

1. Extract the complete ZIP. With Python 3.9+ installed, launch `start-installer.cmd` on Windows or `start-installer.command` on macOS. On Linux run `python3 installer/serve.py`.
2. Open [the local wizard](http://127.0.0.1:8765/) in desktop Chrome or Edge. Back up the board, connect one device and select its exact profile. Restart and reconnect to verify the installed version.
3. Configure Wi-Fi, account, machine and optional accessories. Stop other GbS clients before pairing. Keep the scale paired to the machine. Use a normal coffee shot to test.

The USB wizard and native displays use Simplified Chinese. The separate lightweight browser page supports eight languages. Use a trusted LAN and protect your backups.

## Build and verify

Use ESP-IDF **5.5.4** for S3 and the [pinned 6.2 preview](docs/MOSAICO.md#hardware-and-toolchain) for S31. Run the branch helper from the project root. For 4B on `main`, run `sh firmware/integrated/tools/build-integrated.sh lcd4b`. A root `idf.py build` selects the lightweight companion.

[Build profiles](docs/DEVICE_PROFILES.md) · [Setup and OTA](docs/INTEGRATED.md) · [USB sources](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/web-installer) · [Build evidence](docs/PROGRESS.md) · [Contributing](CONTRIBUTING.md)

[Lightweight bridge](docs/COMPANION.md) · [External Hub](docs/TOUCHSCREEN.md) · [Desktop alternative](https://github.com/zpmdd/gbs-anywhere/blob/codex/desktop-recipe-follow/RECIPE-FOLLOW.md)

Experimental firmware. The E65W GbS and Linea Mini R have field evidence. Compatibility with other models, unattended operation and production security remain unverified.

## Credits and license

Independent C / ESP-IDF companion to [Skamba/gbs-anywhere](https://github.com/Skamba/gbs-anywhere), with protocol work by Skamba, erikp152 and contributors. No affiliation with Mahlkönig, Hemro, La Marzocco or Waveshare.

[AGPL-3.0-or-later](LICENSE) · [NOTICE](NOTICE) · [Upstream](docs/UPSTREAM.md) · LVGL · Noto Sans CJK · Inter · Tabler Icons
