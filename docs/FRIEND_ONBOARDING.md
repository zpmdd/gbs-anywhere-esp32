# Friend onboarding (experimental)

The ESP-Mosaico S31 functionality is the shared baseline. Board profiles change
display, touch, audio and power wiring; coffee protocols and the setup wizard are
shared. A generic ESP32-S3 description is not sufficient to choose a firmware.

## Installation and configuration

Use the [local package or protected HTTPS service](WEB_INSTALLER.md). Desktop Chrome or Edge uses Web Serial. Wi-Fi and account credentials
travel through USB to the device, which contacts La Marzocco directly. The site
does not upload these credentials or store them in browser local storage.

1. Select the exact board, make a backup and use a data-capable cable.
   Follow the board-specific download procedure in the installer.
2. Install the checked package. Reconnect after a normal reboot to check
   the model and digest. A compatible existing device can skip flashing.
3. Connect the wizard, save 2.4 GHz Wi-Fi, reconnect after reboot, and wait for
   the connected status. USB opening can itself restart a development board.
4. Sign in with the existing official La Marzocco App account and explicitly
   select the coffee machine. Accept vendor policy changes in the official App.
5. Choose the optional Connected Scale, E65W GbS and feedback mode manually.
6. Pair the grinder, enter its Owner password and verify log access.
7. Configure steam windows and complete setup. Steam rule edits wait until the
   device observes the machine powered off for a minute, then its next startup;
   restarting the Hub does not bypass that deferral.

New devices open a ten-minute USB setup window. Configured devices reopen it
from Settings > USB setup on the physical screen. For the headless profile,
hold BOOT on the running board and click the window button in the wizard. A successful interactive step
renews it; background status reads never do. The page explains an expired window
without asking the user to erase saved settings. Outside that window USB only
returns non-secret basic status. Factory reset uses a durable marker and erases
all application configuration and journals on boot, preserving unrelated NVS
namespaces. Never include a personal NVS image in distributed firmware.

## Optional features

- Only the Acaia × La Marzocco Connected Scale is supported. Disabling it stops
  scale refreshes, weight controls and automatic brew-by-weight recipe writes.
- Time-only feedback uses the real extraction duration. The required protocol
  mass comes from this job's target or a log matched to the same job UUID. It is
  never presented as measured cup weight. Missing targets stop feedback.
- Disabling the grinder leaves coffee-machine controls available. An active
  new-job baseline is taken when feedback is enabled; old results are not replayed.
- Steam has two optional non-overlapping same-day windows with configurable
  target and fixed UTC offset. Midnight is an end-of-day boundary. DST and
  overnight windows are not implemented. Manual operations retain priority.

## Pairing recovery

Only one GbS client may contact the grinder during acceptance. Turn off the
other ESP companion and stop native/Docker clients. Keep the grinder idle.
Enable Machine To Machine > GBS COFFEE MACHINES > Local WiFi; select group 1
or All. Accept only the current displayed code.

The device waits 30 seconds after explicit acceptance, or 40 seconds before
checking an unanswered prompt. An unanswered result check starts a 180-second
quiet period: no pairing, jobs, health checks or log requests. The identity and
open application survive restart; a protected wait restarts conservatively.
If the firmware does not return the Pairing ID, enter the ID already shown in
Configuration/Diagnosis. Restart the grinder manually only when guided, without
deleting a valid pairing. A read-only jobs request validates a manually entered ID.

Reviewed against Skamba/gbs-anywhere `d31eda5fe4f22486697869848743ac526d4edb38`,
including PRs [57](https://github.com/Skamba/gbs-anywhere/pull/57),
[79](https://github.com/Skamba/gbs-anywhere/pull/79) and
[80](https://github.com/Skamba/gbs-anywhere/pull/80). Recovery changes after v0.4.0
were still unreleased at review time. Successful pairing is not evidence that a
particular grinder firmware supports unattended first-time pairing.

## Check the first brew

After reconnecting, verify the [board and USB version](PROGRESS.md#usb-firmware-set).
Wait for the normal ready heading and the green Bluetooth icon. A subscription
warning means live observation is unavailable or still starting. Check the scale
on the machine and brew a normal coffee. Avoid empty shots with a connected
scale. The [shot guide](LIVE_SHOTS.md) explains the dial, rinse delay and
the difference between measured grams and a confirmed grinder receipt.

## What the evidence covers

The S31 workflow is the reference. Earlier testing on AMOLED 2.16 covered
account setup, grinder pairing, a real cup and an audible cue. An earlier 4B
installation reported successful feedback and a later black screen. Collect
a filtered USB diagnostic report locally before changing the pairing.
These observations do not validate the newly packaged images. See the
[compatibility matrix](COMPATIBILITY.md), [packaging and tests](../installer/README.md)
and [hosted access guide](SITE_ACCESS.md).
