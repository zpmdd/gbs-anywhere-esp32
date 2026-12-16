# Interface gallery

[Round AMOLED simulator](https://github.com/zpmdd/gbs-anywhere-esp32/blob/manes/amoled-175/docs/AMOLED175.md) · [Board-specific controls](DEVICE_PROFILES.md) · [USB installer](WEB_INSTALLER.md)

[Project overview](../README.md) · [中文](../README.zh-CN.md) · [Deutsch](../README.de.md)

Every image below uses **synthetic demo data**. Native screens come from the
compiled LVGL renderer; the browser captures run the real status-page HTML
against a local fixture. None is a device photograph, live telemetry capture
or new hardware-acceptance result. Current native screen labels are Chinese.

## S31 wake recovery · 480 × 480

Source: `manes/s31`, the native renderer used by build `96c43cd7`.
These are **synthetic simulator frames**, separate from the physical sleep/wake
and cup evidence in the [Mosaico guide](MOSAICO.md#wake-readiness-on-the-home-screen).

<table>
  <tr>
    <td align="center"><img src="images/s31-wake-clock.png" width="300" alt="Native home synchronizing time after wake"><br><strong>Synchronize time</strong></td>
    <td align="center"><img src="images/s31-wake-recovery.png" width="300" alt="Time synchronized; waiting for Cloud linkage"><br><strong>Restore linkage</strong></td>
    <td align="center"><img src="images/s31-wake-ready.png" width="300" alt="Green linkage readiness while steam preheat remains separate"><br><strong>Linkage ready</strong></td>
  </tr>
</table>

The main status area follows actual startup evidence. Linkage readiness is
independent of boiler preheat and Bluetooth state. A new cup restores the
usual recipe/result/return progress view; previous outcomes remain in details.
On S31, hold AI about 1.5 seconds to sleep, release it, then use a separate
short press to wake. Wait for readiness before grinding.

## 2.16-inch AMOLED · 480 × 480

Source: the public [AMOLED adaptation branch](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/amoled-216).
See its [features, setup and exact-build status](AMOLED216.md).

<table>
  <tr>
    <td align="center"><img src="images/amoled-home.png" width="400" alt="AMOLED home: 20 gram target, quick presets, grinder readiness and separate scale/device battery"><br><strong>At a glance</strong><br>Grinder status, current target and separate batteries</td>
    <td align="center"><img src="images/amoled-result.png" width="400" alt="AMOLED cup result with 30.2 grams, 27.7 seconds and acknowledged feedback"><br><strong>Measured cup</strong><br>Weight, duration and acknowledged delivery</td>
  </tr>
  <tr>
    <td align="center"><img src="images/amoled-link.png" width="400" alt="Recipe detail showing target change from 20 to 30 grams and successful synchronization"><br><strong>Recipe following</strong><br>Previous target, recipe target and operation status</td>
    <td align="center"><img src="images/amoled-history.png" width="400" alt="Coffee history list with recorded weights, durations and timestamps"><br><strong>History</strong><br>Recorded cups in the native interface</td>
  </tr>
  <tr>
    <td align="center"><img src="images/amoled-warmup.png" width="400" alt="Independent boiler warm-up estimates with amber clocks: coffee about five minutes, steam about eight"><br><strong>Warm-up estimates</strong><br>Independent coffee and steam countdowns</td>
    <td align="center"><img src="images/amoled-settings.png" width="400" alt="Native settings list with machine, linkage, connections, display and system routes"><br><strong>Settings</strong><br>Machine, connectivity, display and system access</td>
  </tr>
</table>

An amber target outline means a setting is still being applied; a filled
preset marks the selected value. A gray scale percentage is the last observed
battery, not proof of a current connection. Warm-up times are Cloud estimates,
not a measured-ready assertion.

## 1.69-inch LCD · 240 × 280

The shared native renderer has a compact layout for the smaller display.
Integrated and external-Hub builds use different runtime connections; this
visual preview does not make their setup procedures interchangeable.

<table>
  <tr>
    <td align="center"><img src="images/lcd-home.png" width="300" alt="240 by 280 native home layout with coffee and steam readings and four weight presets"><br><strong>Compact home</strong></td>
    <td align="center"><img src="images/lcd-steam.png" width="300" alt="240 by 280 native steam control with level selection and an enable switch"><br><strong>Steam controls</strong></td>
  </tr>
</table>

[Daily control overview](images/daily-controls-preview.png) ·
[Schedule and history overview](images/schedule-history-preview.png)

## Lightweight browser status · 8 languages

The root companion serves a read-only browser page with connection status,
last delivered result and diagnostics. It selects the browser language or
remembers a manual choice. The eight translations are embedded in the firmware.

<table>
  <tr>
    <td align="center"><img src="images/web-status-en.png" width="360" alt="English browser status page with healthy demo connections and a delivered coffee result"><br><strong>English</strong></td>
    <td align="center"><img src="images/web-status-de.png" width="360" alt="German browser status page showing the same synthetic coffee and device data"><br><strong>Deutsch</strong></td>
  </tr>
</table>

Also available: Français, Italiano, 日本語, 한국어, 简体中文 and 繁體中文.
These web translations are separate from the Chinese native LCD/AMOLED labels.
[Browser setup guide →](COMPANION.md)

See [image sources and regeneration notes](images/README.md) for provenance.
