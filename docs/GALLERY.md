# LamaBuddy screen gallery

[Overview](../README.md) · [USB setup](WEB_INSTALLER.md) · [Live shot guide](LIVE_SHOTS.md) · [Image sources](images/README.md)

These are native simulator renders with synthetic data. They show what each layout can display. Physical panel behavior and real-cup results are tracked [by build](PROGRESS.md).

## Mini R · from start to finish

| Waiting for mass | Live flow |
| :---: | :---: |
| ![Timer running, no grams reported](images/s31-shot-no-scale.png) | ![Estimated flow with live weight trace](images/s31-shot-running.png) |
| **Valve closed** | **Peak flow and settled weight** |
| ![Clock frozen during settling](images/s31-shot-settling.png) | ![Final result with a separate weight marker](images/s31-shot-done.png) |

The dial estimates g/s. The trace shows cumulative weight. Dashed guides mark target grams and time when available. [How the timer, tare and rinse filter work](LIVE_SHOTS.md)

## Home · check the subscription before grinding

| Bluetooth offline | Subscribing | Subscription failed |
| :---: | :---: | :---: |
| ![Bluetooth disconnected](images/s31-ble-offline.png) | ![Waiting for notifications](images/s31-subscribing.png) | ![Subscription failed, dial unavailable](images/s31-subscription-failed.png) |
| **Clock sync** | **Cloud recovery** | **Ready** |
| ![Time sync after wake](images/s31-wake-clock.png) | ![Waiting for Cloud recovery](images/s31-wake-recovery.png) | ![S31 ready, subscription active](images/s31-wake-ready.png) |

Green means the machine accepted notifications. A connected scale is a separate requirement for live mass. The idle heading also explains a problem in words.

## Same workflow, different panels

| Board | At rest | In the cup |
| --- | :---: | :---: |
| [S3 LCD 1.69](INTEGRATED.md) <br>240 × 280 | ![Compact controls](images/lcd-home.png) | ![Compact mass plot](images/lcd-shot.png) |
| [S3 AMOLED 1.75](AMOLED175.md) <br>466 × 466 | ![Round controls](images/amoled175-home.png) | ![Round mass plot](images/amoled175-shot.png) |
| [S3 AMOLED 2.16](AMOLED216.md) <br>480 × 480 | ![Square controls](images/amoled-home.png) | ![Square mass plot](images/amoled-shot.png) |
| [S3 LCD 4B](LCD4B.md) <br>480 × 480 | ![Fixed RGB layout](images/lcd4b-home.png) | ![RGB mass plot](images/lcd4b-shot.png) |
| [ESP-Mosaico S31](MOSAICO.md) <br>480 × 480 | ![Mosaico home](images/s31-wake-ready.png) | ![Mosaico dial](images/s31-shot-running.png) |

The [integrated headless board](DEVICE_PROFILES.md) exposes the same observer through its authenticated LAN API. The 4B panel still has an open dark-screen report.

## Recipe, receipt and daily controls

![Round screen showing readiness, target application and grinder feedback](images/amoled175-workflow.png)

| Recipe applied | Grinder receipt | Cup history |
| :---: | :---: | :---: |
| ![Recipe and target](images/amoled-link.png) | ![Acknowledged result and adjustment](images/amoled-result.png) | ![Recorded cups](images/amoled-history.png) |
| **Warm-up estimates** | **Settings** | **Smart steam on LCD** |
| ![Independent boiler estimates](images/amoled-warmup.png) | ![AMOLED settings](images/amoled-settings.png) | ![Smart steam windows](images/lcd-steam.png) |

A target being applied, a measured cup and a grinder receipt are distinct states. A gray scale percentage is the last observed battery level.

## Separate root applications

<details>
<summary>Lightweight browser status · English and German</summary>

The [lightweight companion](COMPANION.md) includes eight languages. These two examples show the same read-only page using a local demo fixture.

| English | Deutsch |
| :---: | :---: |
| ![English status page](images/web-status-en.jpg) | ![German status page](images/web-status-de.jpg) |

</details>

<details>
<summary>External-Hub LCD preview · controls, schedule and history</summary>

This [separate 1.69-inch client](TOUCHSCREEN.md) requires a Hub. It is outside the six integrated USB images.

![Home, machine and settings](images/touchscreen-preview.png)
![Brew by Weight, steam and power controls](images/daily-controls-preview.png)
![Schedules and previous cups](images/schedule-history-preview.png)

</details>
