# Experimental ESP-Mosaico / ESP32-S31 profile

[Project overview](../README.md) · [Integrated application](INTEGRATED.md) · [AMOLED workflow](AMOLED216.md)

**Source:** `manes/s31`. Select that branch before following this
guide. The earlier S3 AMOLED work remains on `manes/amoled-216`;
the LCD and headless profiles are also available on `main`.

The `mosaico` profile runs the integrated Hub, grinder worker and 480 × 480
AMOLED interface on ESP-Mosaico. It shares the existing coffee controls, recipe
following, scale-state history, quick weights, local preferences and LAN OTA.
The board driver handles CO5300 display output, CST9220 touch, BMI270 rotation,
BQ27220 battery readings, ES8311 sound and USB CDC. Hardware support remains
experimental. Build `96c43cd7` completed one sleep/wake and new-cup return;
repeatability and endurance remain open as detailed below.

## Mini R shot observation

[How to read the dial](LIVE_SHOTS.md) · [Screen gallery](GALLERY.md) · [Build and toolchain](#hardware-and-toolchain)

| Subscription active | Live view | Subscription unavailable |
| :---: | :---: | :---: |
| ![Ready](images/s31-wake-ready.png) | ![Flow dial](images/s31-shot-running.png) | ![Subscription failed](images/s31-subscription-failed.png) |

These synthetic examples illustrate the S31 branch. Other integrated boards share the observer. The field results below apply to S31 only.

The `manes/s31` firmware reuses an authenticated machine connection
after a successful routine read. It enables notifications on the verified
adjacent 0x2902 descriptor of `0e0b7847-e12b-09a8-b04b-8e0922a9abab`.
Setup can occupy the BLE worker for up to five seconds per attempt, with
at most three attempts per connection. It defers setup during grinder work or
interactive commands. The observer never connects to the scale, starts a
shot, changes a dose, sends a tare or changes the grinder response. It adds
no Cloud polling.

On December 16, 2026, local build `e549faf2` booted from the inactive OTA
slot. Two consecutive ready checks confirmed connectivity, retained pairing,
settings and receipt, with no new job accepted. The authenticated endpoint
returned the previous Cloud result before BLE connected, and refused an
unauthenticated request. In range, the machine connection worked but the
600 ms notification setup timed out three times (NimBLE error 13).

Build `cf6dd51c` first checks the observed characteristic declaration range
33–34, with full UUID discovery on retries. Both paths verify the UUID,
notify property and adjacent CCCD before subscribing. After OTA, the paired
Mini R and scale were online and the first subscription succeeded. An
initial notification and a separate previous-cup baseline were recorded.

One normal factory brew-by-weight cup on this build produced a start with
`BrewingStartedGroup1DoseIndex`, 18 updates and one valve-off update.
`BrewingUpdateGroup1Mass` changed in grams alongside `BrewingUpdateGroup1Time`
roughly once per second. When `BrewingUpdateGroup1Ev` went false, the reported
time was already final. The subsequent automatic mass-stop message supplied
`BrewingStoppedGroup1MassTarget`, `BrewingStoppedGroup1Mass` and the same
`BrewingStoppedGroup1Time`. The stop message arrived 4.301 seconds after
the valve-off message. Do not count that interval as extraction time.

All four successful Cloud reads during extraction still showed the prior cup.
The first observed current Cloud row arrived 15.862 seconds after the BLE
stop message. The mass and duration agreed with the acknowledged grinder
result. One observed shot establishes field availability on this setup.
Repeatability on other machines, profiles or firmware remains untested.

For a repeat measurement, keep the other observer off, leave the
factory scale pairing and learning enabled, and use only normal coffee
extractions. Never run an empty shot with the scale connected. Wait for
`state=subscribed` before grinding. Read the authenticated LAN endpoint
`GET /diagnostics/ble/shots?after=0` and then use the last returned `seq` as
`after` until the snapshot's `last` is reached. Export before power-off or
deep sleep. RAM holds 1,024 records and returns up to 24 per page. Check
`oldest`, `dropped`, link changes and any unparsed frames for gaps.

- Compare `ms` on the board clock within one boot. The first frame after
  subscribing can replay an old event. Keep it separate from a fresh start.
- BLE fields include selected top-level numeric candidates. Test each
  against the scale display at several points between start and stop.
  Volume, a constant target or a stop-only value cannot establish live mass.
- Each existing LAST_COFFEE poll records a `recent` sample or `recentError`.
  Cloud samples before the first BLE link have `link=0`.
  Check `sourceMs` against the prior cup. A `doseValue` may repeat the old
  result. Keep provisional rows even when duration is missing or valid is
  false. Sample timing only bounds what this client observed.
- `job`, `result` and `ack` mark the existing grinder workflow. A result can
  contain measured `finalMg` or time-mode `recipeMg`. Neither drives the
  observer. An unsuccessful job ends with `jobEnded`.

### Home screen subscription status

The machine icon still shows control readiness. The adjacent Bluetooth
icon uses the shot observer on the same connection. It reads local state
only. No extra BLE commands, scale connections or Cloud reads are needed.

| Bluetooth icon | Idle home message |
| --- | --- |
| Green | Notifications enabled. The normal ready message returns. |
| Amber | Subscription pending, including the interval between retries. |
| Red | All three attempts failed on this connection. The flow dial is unavailable. |
| Gray | BLE disconnected or its status is missing or at least 15 seconds old. |

An active job, manual action or higher-priority connection error keeps
its own message. A green icon confirms notification setup only. Scale
availability and live mass depend on the machine and scale.

Build `d161d160` booted on the S31 in `ota_0`. The home screen showed
a green Bluetooth icon and the ready heading after subscription on the
first attempt. The previous receipt and settings were retained. Pending,
failed, stale and disconnected UI states were exercised in the simulator.

### Full-screen flow dial

The first Group 1 start for a new grinder job immediately opens a
read-only layer over the current page. The job number is captured when
the notification arrives. Further starts for the same job, or starts
without a job, collect samples in the background. A continuing update
at five or more machine seconds reveals that trace. Valve-off or stop
before confirmation discards it. This filters short rinses, including
those before a grinder receipt. Long rinses or a rinse at the start of a
new job can still look like brewing until the machine reports a flush.

A job alone, replayed subscription baselines, history rows and updates
without a start cannot open the layer. The display reads its own cursor
from the notification ring. The BLE callback does not parse JSON or draw.

- Seconds come from the machine. The running clock extrapolates at most
  1.1 seconds between notifications. A delayed valve-off message can
  correct the counter back to the reported extraction time.
- The timer advances while waiting for tare. The first 3.5 seconds
  require a zero before plotting a positive weight. A reading at or
  above a known target cannot establish the baseline or enter the trace
  during startup. If a zero was missed, a later plausible mass can
  start the trace without an invented zero or flow estimate. A new
  startup zero clears earlier points, range and peak. Raw logs are unchanged.
- The blue trace plots reported mass against those timestamps. The orange
  dial estimates g/s from up to three mass readings, normally spanning
  about two seconds. A missing reading stays unavailable. Neither target,
  volume nor the settled weight contributes to the flow estimate.
- The horizontal guide uses the selected machine dose when available,
  otherwise the current grinder job's target. The vertical guide uses
  that job's target duration. Unknown guides are omitted. The final
  machine message can correct the weight target.
- Valve-off freezes the timer. The stop message shows settled grams as a
  separate hollow marker and changes the dial to peak flow. The original
  page resumes after five seconds. With no stop message, the settling
  view expires after ten seconds without claiming a final weight.
  A disconnect, flush, buffer overrun or 3.5 seconds of silence during
  extraction dismisses the overlay.

On December 16, build `d15ad194` booted on the S31 in `ota_1`.
A normal brew finished at 30.123 s and 34.2 g. The grinder acknowledged
the same result. This build plotted the pre-tare cup weight and opened
the dial during a subsequent short rinse. The rinse began with the same
dose and a false backflush flag. Only the final flush message identified it.

Build `f550ed5b` booted in `ota_0` after the S31 build, host checks and native
LVGL replay of both recorded brews. The 3.651 s rinse never opened a
layer. Five synthetic dial states matched the headless sanitizer render
pixel-for-pixel. Verification of tare and rinse behavior on a real shot is pending.
On the next normal brew, verify immediate entry, the first
plotted weight, the scale, the grinder receipt and the usual short rinse.

## Recipe-weight field comparison

One ESP-Mosaico and one Linea Mini R were used for the December 8, 2026
comparison. All three named firmware images ran on that same S31. The earlier grinder log had
matched the correct 35 g target. Failed commands included a Dashboard read
that prevented any write and HTTP 412 responses on selection or dose writes.
The empty responses gave no reason for the rejection.

The field comparison used the S31's guarded weight controls. The grinder and
scale stayed off and no shot was pulled. Separate host tests exercise the
automatic entry from two successive grinder jobs with different targets,
including cancellation, a changed machine and a stale preset display.

With the machine online, each run requested **35, 30, 30, 38, 38, 34, 35 and
35 g**, beginning with A at 35 g and B at 30 g. Each target needed a positive
command result and a fresh Dashboard read showing the requested weight with B
preserved. A slot selection was recorded from its command result. With the
scale off, none of the eight requests on the first revision finished with a
Dashboard read alone.

| Installed build and test path | Targets verified | Recovery |
| --- | ---: | --- |
| `58d8731b` · original guarded controls | 5/8 | Two initial reads returned 412 and one selection returned 412. |
| `1da653f3` · guarded controls with a short preflight retry | 4/8 | Both reads could reject a request. Selection and paired-weight writes also returned 412. |
| `94049cc6` · production recipe scheduler on the test host, guarded controls on the S31 and independent online readback | 8/8 | Six targets took one round. Two recovered in the second round, after 16.0 s and 13.0 s. |

The third run used synthetic grinder notifications to drive the same C scheduler
compiled into the device. Each round went through the S31's normal LAN control
entry. This entry has its own short preflight retry and the test host supplied
the grinder event. Real grinder-triggered timing and daily reliability remain
unmeasured on this build. The median time through command completion in this
run was 7.68 s, before the separate verification read.

A successful write could initially read back the previous weight. The fixture
allowed a second verification read and distinguished that lag from a failed
write. During the intermediate run two verification reads also returned 412.
A fresh read before any restore write supplied the seventh result. The prior
preset was reinstated before the eighth request. After the final run a fresh
online read showed A at 35 g and B at 30 g.

With the machine powered off, manual Cloud requests alternating
30, 35, 38 and 34 g received a positive first result on 3 of 8 attempts with
the older build and 7 of 8 with the newer one. Repeating 35 g gave 7 of 8 and
6 of 8, respectively. When the machine subsequently came online, its Dashboard
showed A at 34 g even though the last offline command had acknowledged 35 g.
An offline acknowledgement alone cannot establish the stored weight. Automatic
grinder jobs require the machine to be online.

These are short runs on one machine. The field images used the installation's existing
packaging. Public source builds use the standard audio configuration.

## Hardware and toolchain

Espressif specifies **16 MB PSRAM**, **16 MB SPI NOR flash** and a separate
**128 MB SPI NAND flash** for ESP-Mosaico. PSRAM is working memory; NOR holds
this firmware and its NVS configuration. The NAND is neither initialized nor
modified by this profile. See the [official ESP-Mosaico hardware guide](https://docs.espressif.com/projects/esp-dev-kits/zh_CN/latest/esp32s31/esp-mosaico/user_guide.html).

The BSP reads the CoreBoard revision from eFuse and selects the V1.0 or V1.2
pin mapping. That selection is implemented in source; it is not a claim that
both revisions have completed field acceptance. Matching resolution does not
make the S31 and S3 drivers or firmware images interchangeable.

| Dependency | Version used for this port |
| --- | --- |
| ESP-IDF | 6.2 development preview, revision [`4d80c1b29aeabc8e735ffc6e1be9bb23e95d1d5d`](https://github.com/espressif/esp-idf/commit/4d80c1b29aeabc8e735ffc6e1be9bb23e95d1d5d) |
| ESP-Mosaico BSP | 0.2.0, pinned revision [`7cbfb390638dcb93522fc3cde094b2d43cf907c2`](https://github.com/esp-mosaico/esp-mosaico-bsp/tree/7cbfb390638dcb93522fc3cde094b2d43cf907c2) |
| USB HS console | `esp-mosaico-claw` component, pinned revision [`2654a4a9f76f5d7ea108e4dff7ade7b1df4c1c5c`](https://github.com/esp-mosaico/esp-mosaico-claw/tree/2654a4a9f76f5d7ea108e4dff7ade7b1df4c1c5c/boards/esp_mosaico/components/usb_hs_console) |
| Application LVGL | 8.4.0; the BSP's LVGL integration is disabled |

Keep a separate ESP-IDF checkout and shell environment for S31. Select the
listed IDF revision, initialize its submodules, install its S31 tools and source
that checkout's `export.sh`. Existing S3 profiles continue to use ESP-IDF 5.5.4.
The S31 manifest accepts `>=6.2,<6.3`; the revision above is the validated
toolchain, not a promise that every newer development commit works.

Use separate source checkouts or worktrees for S3 and S31 builds as well.
`firmware/integrated/dependencies.lock` and `managed_components` are shared by
profiles within one source checkout; separate build directories do not isolate
them. Switching SDK/target can normally resolve and rewrite that shared
dependency state. **Do not build with both SDKs concurrently in the same source
checkout.**

## Build before running host checks

From `firmware/integrated`, with the S31 SDK exported:

```sh
sh tools/build-integrated.sh mosaico
sh tools/check-integrated.sh
sh tools/check-crypto.sh
sh ../../tools/check.sh
git diff --check
```

The wrapper passes `--preview`, selects `esp32s31` and `sdkconfig.mosaico`, and
uses `build-integrated-mosaico`. **Run the first build before host checks**:
IDF 6 supplies cJSON through a managed component, and the checks need the
sources downloaded by the build. These commands do not contact hardware.

Host checks need a C compiler, CMake and OpenSSL; the root checks also use
Node.js. `check-crypto.sh` builds the exported SDK's real Mbed TLS libraries in
a temporary directory, verifies the production identity and Cloud signing
paths, and removes that directory afterward. Run it under each SDK to cover
both the S3 and S31 implementations.

The application is generated as
`build-integrated-mosaico/lamabuddy_esp32_s3_hub.bin`. The inherited filename
does not identify the target: always select the Mosaico build directory and
verify the target in its build metadata. **Never flash or OTA an S3 image to
S31, or an S31 image to S3.** Keep their build directories and SDK environments
separate.

Public builds use the synthesized milestone cues. The existing
`GBS_CUE_PCM_HEADER` option also supports a local PCM header; custom sound data
is not required to build and is not included in this repository. Each new
worktree or clean build directory needs its own `-DGBS_CUE_PCM_HEADER=...`
when building for a device with custom cues. Verify both PCM arrays in the
finished application before OTA. Successful cue counters only identify which
events played. The tested
application's digest below identifies that exact artifact, not every rebuild
from the same source.

## First USB installation and partition layout

Before changing the intended board, save a private backup of its complete
16 MiB NOR flash and record the backup's size and SHA-256. Retain the backup,
previous firmware and exported configuration outside Git. Do not assume that
a factory image or another board's NVS is a usable rollback for this device.

[`partitions.mosaico.csv`](../firmware/integrated/partitions.mosaico.csv) reserves
three **5 MiB** application slots. The previous S3 layout cannot accommodate
the validated S31 application.

| Partition | Offset | Size |
| --- | --- | --- |
| `nvs` | `0x9000` | `0x15000` |
| `otadata` | `0x1e000` | `0x2000` |
| `phy_init` | `0x20000` | `0x1000` |
| `factory` | `0x30000` | 5 MiB |
| `ota_0` | `0x530000` | 5 MiB |
| `ota_1` | `0xa30000` | 5 MiB |
| `nvs_keys` | `0xf30000` | `0x1000` |

The [USB installer](WEB_INSTALLER.md) supplies the matching S31 bootloader at
`0x2000`, partition table, OTA metadata and application. Power off, hold BOOT
while powering on, then select the download port. After verification, release
BOOT and power-cycle normally before connecting to the application CDC port.
The wizard provisions new devices over USB. A private NVS import is optional
for migration. For a manual build use that build's `flash_args` with IDF. Application-only OTA cannot install or change this partition layout.
The development profile is not a certified Secure Boot / Flash Encryption
deployment.

The onboard Type-C port uses USB HS OTG. This application includes CDC logging
and automatic download support. If no usable CDC console is running, follow
Espressif's BOOT/power procedure to enter ROM download mode. A reset can briefly
disconnect USB. See the [official USB instructions](https://docs.espressif.com/projects/esp-dev-kits/zh_CN/latest/esp32s31/esp-mosaico/user_guide.html)
for the board procedure.

## Retiring an existing bridge

One grinder pairing must have **one active owner**. Stop the old bridge before
the new device uses its Cloud installation or grinder identity, and keep the
old bridge off after handover. Do not resume a cup that was in progress during
the move.

The [integrated first-install workflow](INTEGRATED.md#first-installation-and-identity-handover)
applies with `prepare-integrated-nvs.py --profile mosaico`. The importer prepares
private files without flashing. Its Cloud/grinder options preserve the selected
machine, Cloud installation and grinder pairing, create a fresh local API token,
and start the grinder worker in **monitor** mode. The grinder's paired
`brew_device_id` is distinct from the new Hub's identity: leave `hub_id`,
`tls_key`, `tls_cert` and `tls_schema` absent together so the new Hub generates
its own complete identity.

The importer does not automatically migrate every setting. A complete handover
must separately restore or configure the machine's BLE authentication/pairing,
recipe owner password and recipe-follow preference, and desired display
brightness, rotation, volume and variable-weight preference. Keep those values
private. Do not substitute diagnostic counters or cached screen values for a
saved configuration or journal.

Wait for network/authentication readiness and a fresh grinder task baseline
before explicitly enabling active mode. Existing tasks in the initial list are
recorded as seen, not brewed again. A new task obtains a fresh coffee-record
baseline before accepting a result. Pending execution state and ambiguous
outcomes must not be replayed. If no current persistent journal was available
for migration, old success counts/history are not reconstructed and historical
task IDs outside the new baseline cannot be claimed as permanently deduplicated.
Validate the handover with a genuinely new cup.

LamaBuddy App/Watch integration has not been field-validated on S31. During
App setup, select the Mosaico Bonjour entry or configure the correct endpoint
at `lamabuddy-mosaico.local`; do not retain the older `lamabuddy-hub.local`
default when connecting to this board.

## Application OTA

After the correct layout is installed, use the integrated authenticated
[LAN OTA workflow](INTEGRATED.md#lan-updates-and-observation) with the Mosaico
application and the new device's current token. The default model is
`lamabuddy-esp32s31-mosaico`, and the default hostname is `lamabuddy-mosaico`.
Always verify the selected target before uploading.

Application OTA updates an application slot and preserves NVS configuration,
identity and journal. **Do not rerun the first-install NVS import for an
update.** Wait for idle admission; after restart, verify the running partition,
build ID and health. If an upload response is lost, reconcile device status
before retrying. Keep a known previous application and private configuration
backup available.

## Display, input, battery and sound

With USB on the right, the screen reads upright. The S31 driver applies its own
quarter-turn calibration to display and touch while retaining the physical USB
direction for the UI and BMI270 policy. Automatic rotation waits for stable
gravity; a held touch, motion or flat placement retains the current direction.
The AI button provides home on a short press while awake. Holding it for about
1.5 seconds immediately blanks the screen and plays the existing failure cue
as sleep feedback; releasing the button is not required to enter deep sleep.
A separate short press wakes the screen, plays the existing success cue once,
and restores the saved bridge mode. Both cues respect the saved volume/mute.
If the sleep press is still held, deep sleep first arms for release; that
release is consumed silently before display/network/worker startup and rearms
for the next press. BOOT toggles rotation while awake but
cannot wake deep sleep (GPIO61 is not an RTC IO). POWER remains the board's
physical power control.

Manual sleep is rejected during a grinder job, queued/running control or a
known active brew. Unsaved edits retain the existing discard confirmation.
Admission reserves both the grinder and command coordinator, preventing a new
job or control from starting during shutdown. Sensor polling and sound finish
before the panel enters standby, the controllable peripheral rails turn off,
and the MCU enters deep sleep. Wi-Fi, BLE and automatic linking are unavailable
until a short wake restarts the normal boot path. Automatic display
dimming remains display-only; it does not put the bridge to sleep.

Fresh display preferences are 60% brightness, automatic dimming off, automatic
rotation off, sound muted and a 40 g variable preset alongside 20 / 30 / 36 g.
Saved preferences take precedence. The shared AMOLED workflow describes the
coffee and scale-state UI, but its AXP2101/QMI8658 hardware details belong to
the S3 board.

Mosaico reads BQ27220 presence, current, operation status and state of charge.
The gauge's unconfigured ROM profile has a **3000 mAh** design capacity, which
must not be treated as a calibrated Mosaico battery. At boot, that default is
replaced using the pinned BSP's battery initializer. The BSP's 80 mAh profile
is verified again on subsequent boots: matching parameters skip rewriting and
retain the learned full-charge capacity; an interrupted update is repaired.
Other existing board-specific design capacities are preserved. Initialization
failure leaves the displayed percentage unknown.

The pinned BSP describes its profile as an interim characterization of two
80 mAh cells at 25 C; the public hardware guide lists a nominal 65 mAh battery.
This corrects the 3000 mAh mismatch, but it is not a per-device capacity
calibration or a guarantee of percentage accuracy across a full discharge.
Only the gauge's RAM configuration is changed; OTP is not programmed and the
TP4057 charging circuit is not reconfigured. See the
[BQ27220 reference manual](https://www.ti.com/lit/ug/sluubd4a/sluubd4a.pdf) and
[pinned BSP profile](https://github.com/esp-mosaico/esp-mosaico-bsp/blob/7cbfb390638dcb93522fc3cde094b2d43cf907c2/components/esp-mosaico-bsp/onboard/battery.c).

Unknown or unready readings remain unknown. A charging indication
requires positive measured current and consistent gauge status; USB power alone
does not establish charging. Failed reads retain a valid observation for at
most five seconds. The coffee scale's battery state is a separate Cloud-derived
observation.

The authenticated display diagnostics include voltage, instantaneous/average
current, remaining/full/design capacity, raw operation status and wake causes.
These are cached sensor observations, not external-power detection or a
measurement of current while the MCU is asleep.

ES8311 audio runs in its own worker with the existing edge-triggered milestone
policy. A 0–100% setting controls PCM amplitude; mute suppresses queued cues.
After a cue, the driver drains playback, mutes and closes the codec, and turns
off the PA while retaining the BSP-owned handles for reuse. Microphone capture
is not enabled. A success cue reports the existing command/receipt outcome; it
does not independently prove physical machine or grinder action.

## Wake-clock regression found on 2026-11-01

Read-only capture of `73db8eca` preserved the actual timeout screen and a
`canceled` job outcome before restarting or updating. Grinder and Cloud were
connected, recipe following had reached `applied`, and the measured coffee
(29.6 g / 37.422 s) was already present. The device clock was about 1,606 seconds
ahead of the host. The live state therefore distinguishes a missing result
match from a failed feedback transport; no successful result was acknowledged
for that job. Earlier user-reported failures did not retain separate captures.

The Cloud startup path previously treated any RTC year >= 2025 as synchronized,
skipping SNTP initialization entirely after a retained-clock wake. Job acceptance
then stored the fast local time as a persistent coffee watermark, rejecting a
newly measured cup as older than that boundary until the job timed out. ESP-IDF
documents RTC retention and sleep-clock drift in its
[S31 system-time guide](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s31/api-reference/system/system_time.html).
The exact hardware cause of the accumulated RTC offset was not measured.

The repair requires an actual SNTP completion on each boot before Cloud startup
can succeed. Only a fresh job with a successful current Cloud baseline may
rebase a stored watermark ahead of synchronized time, including offsets below
two minutes. The new boundary is still at least the freshly read Cloud coffee
timestamp and current synchronized time. Seen job
IDs remain intact, baseline cups are excluded, and old failed jobs are not
replayed. The cached grinder diagnostics now include `watermark_ms`. Offline
tests reproduce both the skipped sync and retained-future-watermark failures,
and cover sync timeout/init failure, same-boot reuse and old-job/result dedup.

The clock-only precursor `7fc6f84b` was OTA-installed to `ota_0`. Its authenticated
readback had a host-aligned clock (within the cached snapshot age), while the
preserved watermark was still about twelve minutes in the future. This directly
confirmed the persisted bad boundary without clearing the journal or replaying
the canceled job. New-cup validation remains pending.

### Battery percentage hidden after an initialization failure

The same preserved `73db8eca` screen showed `-` for device battery. Cached gauge
reads were valid: 4,026 mV, +61 mA, 61/80 mAh and SOC 77%, but
`pmuPercentKnown` was false. The one-shot profile check had failed and left the
percentage disabled for the entire boot, even after ordinary reads recovered.
Restarting the clock-only precursor recovered verified/sealed profile state and
85% without changing the battery code. The precise initial I2C/profile-check
failure was not retained in the live serial capture.

Profile verification now makes at most three attempts, with a one-second pause
between failures. Successful full verification still preserves the BSP's
learned-capacity behavior; persistent failure keeps the percentage unknown.
The cached `batteryProfileReady` and `batteryProfileAttempts` fields distinguish
startup verification failure from stale or failed ordinary samples. Offline
tests cover a transient profile failure, a transient register read, bounded
permanent failure and preservation of a pre-existing 65 mAh profile.

The combined application was OTA-installed to `ota_1`:

| Artifact field | Value |
| --- | --- |
| Build ID | `5a4ad188` |
| Application size | 4,453,520 bytes |
| SHA-256 | `023c85bfb1f5e3b4d9d18405d4ef4e13a89c02fe6dcb9e20d30aeaf56b9e00d5` |

The S31 build, full integrated host suite and diff check passed; root host
checks passed during the clock repair and root application code is unchanged.
At 30 seconds after OTA restart, Cloud authentication, grinder readiness and
baseline completion were confirmed. The cached clock was within 0.02 seconds
of the host sample; battery showed 92%, a verified profile on attempt 1 and
sealed operation status 166. This was an ordinary restart; wake/cup acceptance
was checked separately below.

The user then held AI to sleep, released it, waited about ten seconds and
short-pressed AI to wake while keeping USB connected. The capture observed
online -> offline -> `resetReason: deepSleep` with EXT1 wake cause 8. Serial
evidence recorded a new SNTP completion at 6.6 seconds, full battery profile
verification without rewriting learned capacity, and grinder baseline
completion at 16.6 seconds. The ready readback showed 94%, attempt 1, sealed
status 166, one success cue and no audio output errors. This physical cycle
did not force a battery initialization failure; retry recovery remains an
offline fault-injection result.

The new-cup check on `5a4ad188` **failed**: a new grinder job was accepted, its
30 g recipe was applied, and Cloud supplied 30.0 g / 24.664 s. Its persisted
pre-upgrade watermark was still about 87.7 seconds ahead at admission. The
precursor only rebased offsets exceeding two minutes, so the actual cup was
ignored and the job timed out. The success counter stayed at 10. This is not
recorded as successful cup acceptance.

At the user's explicit request, the ESP result writer was moved to monitor
mode before one manual `brewDone` attempt with that job's measured result.
The grinder returned HTTP 400 / `ClientErrorOngoingJobNotExisting`; a subsequent
read-only `brewJobs` query returned no jobs. The manual delivery was refused,
not ambiguous or successful, and did not trigger a confirmed adjustment. The
expired job was not recreated or replayed against another grind.

The follow-up removes the inherited-watermark tolerance and adds regression
cases at 1 ms, 60 s, the observed 87.67 s, 120 s, 120.001 s and 1,606 s. A
future cup present in the fresh Cloud baseline remains excluded, and old job
IDs remain in the no-replay journal. The S31 build and full integrated host
checks passed for the follow-up:

| Artifact field | Value |
| --- | --- |
| Build ID | `400a0f33` |
| Application size | 4,453,520 bytes |
| SHA-256 | `6e75e1be99b98996881af5c4bc3c411b314ae807402612b987b1c14186835017` |

Protected application OTA installed `400a0f33` to `ota_0`; health recovered in
2.197 seconds after the three-second restart settle. At 45 seconds uptime,
readback verified this build, authenticated Cloud, restored `active` mode,
completed grinder baseline, no pending job/result and a clock within 0.09 s of
the host sample. Battery was known at 100%, profile attempt 1 and sealed status
166. The success counter remained 10; neither the failed cup nor the rejected
manual delivery was converted into success. Exact-build new-cup acceptance is
still pending. The user chose to defer it to the next normal cup and will notify
the operator before grinding. Before that cup, verify build identity, synchronized
time, completed Cloud/grinder baselines and battery readiness, then start the
read-only capture. Check the new job, recipe application, measured Cloud result
and explicit grinder acknowledgement separately; do not use either earlier
failed cup as success evidence.

## Smart steam at startup

The S31 profile adds an opt-in **Settings -> Smart steam** switch. The timezone
is fixed to Beijing (UTC+8): 07:00 inclusive to 12:00 exclusive disables steam;
14:00 inclusive to 20:00 exclusive enables steam without changing its level.
Other hours keep the existing setting. The smart plug continues to supply power
to the machine/grinder; this feature does not operate the plug, power on the
machine, start brewing, or change the grinder.

After wake/startup, automatic control waits for a completed SNTP synchronization
and a dated, powered-on observation of the selected machine. A connected BLE
observation younger than 15 seconds is preferred; without it, a successful Cloud
dashboard observation younger than 90 seconds supplies the machine mode and the
steam widget's explicit `enabled` boolean. Bluetooth range is not required.
The existing command coordinator gives manual controls priority;
grinder jobs and known brewing postpone the setting. Bluetooth writes and the
existing conditional Cloud fallback recheck the automatic permission before a
side effect. Unknown outcomes are never automatically replayed. Command acceptance
alone is not confirmation: the home steam area waits for a fresh matching boiler
observation before showing the applied mode.

While enabled in a configured time window and without fresh BLE, the feature
requests an existing state-keeper refresh at most every 30 seconds. While waiting
for a write's confirmation, reads can run every five seconds, for up to 60 seconds
on the Cloud path. These are state reads, not retries of the steam command; Wi-Fi
loss, foreground controls and active cups defer background work. The Cloud read
completion time is local evidence of a new response, not a guarantee of immediate
vendor-side propagation. A missing matching read shows an unknown outcome after
the confirmation timeout. Ordinary reads continue, and a later fresh, online
observation matching the current window clears the warning without another
steam command. This also repairs an unknown journal restored after a restart.
Observations preceding this boot's command cannot confirm it, and manual
choices remain manual even when their value matches the automatic target.

Dashboard refresh uses the shared read-only IO admission path, waiting up to
three seconds for brief grinder/statistics IO instead of immediately falling
into the keeper's 30-second contention backoff. Foreground commands retain
priority before and after acquiring the lock; longer contention still uses the
existing bounded retry cadence.

The selected machine/date/window and outcome are journaled in NVS before queueing
a write. This also preserves manual choices across deep sleep and short network
interruptions. Manual steam commands through the Hub cancel pending automation;
a different observed steam setting after confirmation is treated as manual.
The whole current morning/afternoon window then stays manual, including another
power cycle within that window. A later window/day can apply its own rule at a
new startup/wake. Toggling the feature off/on does not erase an unknown or manual
outcome; the ordinary steam control remains available.

Crossing a time boundary during one continuously observed session does not
switch the boiler. A gap of at least 60 seconds without a fresh online machine
observation, while the S31's Wi-Fi remains up, allows the next observation to
start a session; the per-window journal still prevents replay. There is no
vendor boot counter or Mi Home event subscription, so this is observation-based
session detection, not proof of a physical power cycle. The time used is the
first synchronized online observation, not the instant the smart plug switches.

The S31 must be awake. Deep sleep suspends automation until the AI button wakes
it; a Mi Home plug event cannot wake the current firmware. The steam setting
may therefore remain at its old value briefly while the machine connects.
Cloud control only needs the S31 and machine to be online; keeping them within
Bluetooth range is optional. A disconnected or stale machine stays visibly
waiting instead of receiving a blind write.

Configuration is off by default on new installs and is persisted separately from
machine credentials. Authenticated `GET /controls/steam-policy` reports enabled,
timezone, fixed windows, phase and target. `POST` accepts only
`{"enabled":true}` or `{"enabled":false}`. The home area and settings distinguish
waiting, applying, confirmed, manual override, failed, unknown and storage failure.

Offline validation covers both window boundaries, missing clock/boiler evidence,
busy-machine deferral, BLE-free Cloud control and bounded refreshes, readback after
an ACK, storage-before-send failure, manual
priority/cancellation, reboot persistence, and the native 480 x 480 screens.
Hardware power-on/steam switching is a separate acceptance step after installation.

### Post-feedback spacing on the S31

The home screen acknowledges a successful cup immediately. After that, a
healthy idle job-list poll can admit one read-only Owner export. The S31
uses the existing pinned connection settings and saved Owner access. It
does not send another coffee result or make any grinder setting changes.
A busy command, a new cup or unavailable Owner access can prevent this
optional check. The check expires after 18 seconds and stays in RAM only.

The E65W export must contain exactly one matching grind and brew event.
The linked IDs, validity, protocol duration and mass must agree with the
receipt. The last grind must still be this cup and the active recipe must
still reference the same data and CPR. The inspector accepts a bounded
UTF-8 SQLite snapshot with 4 KiB pages and the supported table layout.
It reads the current grind spacing and saved recipe target in tenths of a
micrometre. A larger target means coarser, a smaller one means finer.
The detail screen shows both values. The next physical grind can differ
slightly from the saved target.

A missing, stale, ambiguous or unsupported snapshot leaves spacing
unconfirmed. This has no effect on the prior acknowledgement, success
counter, deduplication journal or delivery policy. The focused offline
fixtures run through `sh tools/check-integrated.sh`. For a field check,
record the first natural cup after installation and compare its matching
receipt and the two spacing values. Keep raw exports and identifiers private.

### Grinder-follow standby

Open **Settings → Display & Sound → Follow grinder** (`跟随磨豆机`) on the
S31 to choose whether the display follows the paired grinder. When the grinder
is confirmed offline and the coffee workflow is idle, the panel turns off and
Wi-Fi uses modem sleep. The hub keeps checking grinder presence. On return, it
restores display brightness and orientation and resumes Bluetooth and Cloud
state updates. Disabling Follow grinder makes the normal auto-dim setting
available in the same menu.

Steam observations pause in grinder-follow standby. An overnight standby could
leave the evening session in memory and skip the morning steam-off command.
After a pause of at least 60 seconds, the S31 now
waits for a new Bluetooth or Cloud machine observation and evaluates the
current window. Short pauses keep the existing session. A recorded manual
choice still takes priority for its window.

On December 11, the local S31 OTA build `3aa2e66e` applied the morning rule
after its restart. The Mini R reported the steam boiler disabled through Cloud
readback, and the live S31 screen showed **Steam off**. The regression replays
the afternoon-to-morning standby transition, rejects old observations and
checks manual priority. A physical overnight run on this revision remains
pending.

### Installation check, 2026-11-02

Application build `e49a44c8` was installed on the S31 by USB into the existing
`ota_0` slot. The 4,477,376-byte image passed the programmer's data verification;
its SHA-256 is
`32412beb319826be2e072d193e301b95d77b03784ff3fea7756c4c666f9eab69`.
The installed partition table and active OTA metadata were read before repair;
neither they nor the NVS partitions or the previous `ota_1` application were
written. The USB reset disconnected the programmer after verification, and the
running `/health` response independently confirmed the new build.

Startup checks observed the display/data task ready, `ESP_OK`, authenticated
Cloud, completed SNTP synchronization and a valid 100% battery reading. The
feature was enabled and read back while the machine was off. Its actual 480 x
480 home frame showed the waiting-for-machine state. These checks do not prove
a physical boiler transition or battery endurance.

The preceding candidate `d807caf8` failed at startup: its 58 S31 routes exceeded
the previous capacity of 57, before USB CDC was initialized. The repaired build
uses capacity 60 and a compile-time assertion against the actual route array.
That failed candidate is not a hardware acceptance result.

The `e49a44c8` precursor required BLE for automation. Its startup checks passed,
but the user's Mac position was outside the machine's Bluetooth range, so it did
not pass the steam scenario. The subsequent Cloud-capable revision parses the
dashboard's steam boolean and machine mode and can confirm the setting without
a BLE session.

### Cloud-only steam validation, 2026-11-02

Build `e1fbb5b5` supersedes that precursor. Application-only OTA wrote 4,478,672
bytes to `ota_1`, restarted successfully and returned the matching running build
ID. The image SHA-256 is
`369ea12067153ccf6eb66b84f456cc0dbea636257fd10a7cee7b28c8b965446e`.
The integrated offline suite and S31 build passed, including explicit Cloud
boolean/mode parsing, selected-machine isolation, stale observations, bounded
reads, post-command confirmation, manual precedence and no replay.

The user powered the machine and grinder through the smart plug while the S31
remained connected to the Mac, outside machine Bluetooth range. Bluetooth stayed
disconnected throughout the captured validation. After installing this revision,
the disabled policy's Cloud baseline showed `BrewingMode`, steam enabled and
steam level 3. Enabling the policy during the Beijing morning window produced
one `steamEnabled` command through Cloud: `ok=true`, `upstreamAttempts=1`,
duration 3,471 ms. Its command response did not itself claim device readback.

A later dashboard read showed steam disabled with level 3 unchanged. The policy
became confirmed about 41.7 seconds after the baseline and remained confirmed
across eight observations. The actual home frame displayed linkage ready and
the Americano/steam-disabled state; startup health, display data, SNTP and the
100% battery reading remained valid. No brew, grinder action or manual steam
command was sent for this check.

This validates one Cloud-only morning transition after firmware startup. It does
not yet validate afternoon enablement on hardware, another physical plug cycle
on this exact build, repeated-day stability or battery endurance. Deep sleep
still suspends automation.

### Two consecutive cups on the same build, 2026-11-02

After the Cloud-only steam check, the user moved the still-running S31 beside
the machine and enabled the scale. The scale reported connected with 96%
battery. One read-only BLE validation restored the session and observed a
93 C coffee boiler against a 92 C target, with steam disabled. Clock, Cloud,
grinder, storage and recipe-follow readiness passed before grinding.

The user then made two consecutive cups on build `e1fbb5b5`, observed between
10:07 and 10:11 Beijing time:

| Cup | Recipe target | Target time | Measured liquid | Measured time | Success counter |
| --- | --- | --- | --- | --- | --- |
| 1 | 30 g | 30 s | 30.1 g | 26.476 s | 11 -> 12 |
| 2 | 30 g | 30 s | 30.2 g | 32.762 s | 12 -> 13 |

Both distinct jobs progressed through recipe waiting, applying and applied.
Recipe synchronization reported 2,361 ms and 2,592 ms respectively. Each result
returned the worker to ready with no pending delivery. The persisted success
counter increments only after `brewDone` returns `Ok`; both increments and their
corresponding result values were captured. The user also confirmed both cups
were normal. No manual result replay or device restart was needed.

The read-only capture ended cleanly with 335 samples, two jobs and zero failed
reads. Final health still reported `e1fbb5b5`, synchronized time, healthy
Cloud/grinder/storage, no active or pending job, steam disabled and the morning
policy confirmed. This is a two-cup regression result, not proof of a causal
grind adjustment, afternoon steam enablement, repeated-day stability or battery
endurance.

### Late steam confirmation recovery, 2026-11-03

On build `e1fbb5b5`, the morning steam-off command completed in 4,309 ms with
one upstream attempt, but the policy remained unknown after its confirmation
timeout. Later fresh Cloud snapshots already showed steam disabled. The saved
unknown outcome prevented those observations from clearing the warning.

Build `a8ec00d5` repairs that reconciliation and reuses the bounded read-only IO
admission path for dashboard refresh. Application-only OTA wrote 4,478,560 bytes
to `ota_0`; the restarted device reported the matching build ID. The image
SHA-256 is
`a4db6b913c9bee2bd93f782a379af5eb3ff1c1bc88a5be8c4599750a3946c2a2`.
The integrated and root offline suites, focused policy/runtime checks and S31
build passed. Synthetic contention checks cover short lock waits, timeout
mapping, foreground priority and balanced unlocks; they do not measure a
hardware latency improvement.

The existing unknown journal was preserved. Fresh Cloud readback confirmed
steam disabled, without sending another steam command. Across 34 startup
samples and five follow-up samples, completed and in-flight command counts
remained zero. The five follow-up samples spanned about 30 seconds: the policy
stayed confirmed, steam level stayed at 3, clock/Cloud/grinder/storage were
ready, and no active or pending grinder job remained. The success counter
stayed at 15. The actual 480 x 480 home frame showed linkage ready and
Americano / steam disabled; the previous warning was gone.

This startup separately waited about 80 seconds for network time: clock status
was still syncing at uptime 78 seconds and was first observed synchronized at
83 seconds. Cloud authentication completed at 83,151 ms, and the first observed
steam confirmation was at uptime 90 seconds. The clock strategy was unchanged;
this result does not establish a fast wake-up time. No new cup, physical smart
plug cycle, afternoon enablement or long-duration run was tested on this build.

## Wake readiness on the home screen

The native 480 x 480 home now uses its main status area for boot/wake recovery
until the first new cup. It shows clock synchronization, Cloud/grinder recovery
and a green linkage-ready state from actual runtime evidence. A failed SNTP
attempt remains visibly incomplete while the existing refresh path retries.
The diagnostic `clock_status` is `syncing`, `failed` or `synchronized`; a
plausible retained RTC date is not sufficient for the last state.

Readiness requires the current boot's completed clock synchronization, active
mode, Wi-Fi, Cloud and grinder health, successful storage and completed task
baselines. Pairing/storage errors and monitor mode do not become ready. The
old cup's outcome stays in the ledger and detail view; a current-boot job or
completed result takes precedence over the recovery display. No result is
changed into success by reconnecting. Steam preheat and Bluetooth remain
independent indicators, and no additional machine commands are sent by this UI.

The implementation reuses the existing status area, icons and body font. Only
the 28/30 px headline subsets gain the new characters. Offline checks cover
clock failure/retry evidence, readiness prerequisites, preservation of earlier
outcomes, new-cup precedence, glyph coverage and two-line layout above the
weight buttons. The integrated host suite, native AMOLED UI suite and S31
build passed. Hardware wake/cup acceptance is recorded separately below.

| Artifact field | Value |
| --- | --- |
| Build ID | `96c43cd7` |
| Application size | 4,460,352 bytes |
| SHA-256 | `51e784b5f23028b233857b44f46f6e92b3e39a04734af1324fc0e897270a7058` |

Application-only OTA to `ota_1` completed with the exact byte count in 37.047 s.
Health recovered in 4.171 s after the three-second restart settle, and the
running build ID matched. Root host checks and `git diff --check` also passed.
The actual screen showed the green readiness message without replacing the
preserved ledger outcome or incrementing the success counter.

On this exact build, the user then held AI to sleep, released it, waited ten
seconds and short-pressed AI to wake. Read-only capture observed offline ->
`resetReason: deepSleep`, EXT1 wake cause 8, clock `syncing` at four seconds and
`synchronized` by seven seconds. Real frames captured network recovery, linkage
recovery and green readiness; the separate clock-in-progress/error layouts were
checked in the native simulator, not induced as physical network faults. By
27 seconds, Cloud/grinder baselines were complete, active mode had returned,
the cached clock was within 0.2 s of the host, battery was known at 100% with
profile attempt 1, and one wake success cue with zero audio errors was recorded.
The user confirmed the final readiness screen. No cup had started during the
installation/wake check, and the success counter remained 10.

The subsequent real cup on this same build/wake completed the full return
workflow. One new job was observed with a 30-second target; its matching recipe
specified 20 g and reached `applied`, and the machine's scale was connected.
The actual home switched from readiness to the cup's five-step progress view.
Cloud supplied a new measured result of **19.4 g / 38.148 s**, timestamped
89.347 seconds after the job's admission watermark. The explicit grinder `Ok`
receipt path set `last_outcome: success`, cleared the pending job and advanced
the success counter from 10 to 11. The first captured success was about 11.7 s
after the Cloud record's timestamp; this is the observed Cloud/return latency,
not an isolated network round-trip measurement.

The retained result identity matched the new job. A real framebuffer showed
all five steps complete and the returned **19.4 g / 38.1 s** values, and the
user confirmed the success screen. No manual return or replay was performed;
the prior failed cups were not counted. This proves one exact-build sleep/wake
and new-cup return, not multi-day repeatability, physical burr adjustment or
battery endurance. Private captures were stopped after verification.

### Official app check after Cloud access rejection

Publication check on 2026-11-09: integrated/root host checks, crypto checks,
all three native AMOLED CTest checks and the S31 build passed for the combined
pending smart-steam/recovery/reminder source. No new device installation or
cup test was performed for this publication.

The 2026-11-06 source adds an exact-code path based on
[upstream PR #73](https://github.com/Skamba/gbs-anywhere/pull/73). A complete
authenticated 4xx response with the top-level JSON string
`code: "USER_MUST_ACCEPT_POLICY"` shows **请确认用户协议** and
**请打开官方 App / 确认协议后自动恢复**. Unlike the heuristic below, one such
response is sufficient. Only a complete JSON error body of at most 1 KiB is
parsed; an unknown code, invalid body or oversized response cannot assert this
specific cause. No raw body or provider message is retained in diagnostics.

The observation must follow the latest successful login and be at most two
minutes old. Wi-Fi and synchronized time remain required. Another complete
authenticated response without that code, or a new authentication result,
clears the exact-code state. Login responses and incomplete transport/body
reads cannot establish it. Existing retries continue after the user confirms
the policy in the official app; this does not promise an immediate recovery or
recover an expired cup. The firmware neither accepts agreements nor adds
requests or retries for this hint.

`policyAcceptanceRequired` on `/diagnostics/cloud` and
`cloud_policy_required` on `/diagnostics/grinder` distinguish the explicit
reason from the generic suggestion. Active-cup and delivery outcomes retain
priority over both messages. This revision is not yet installed or validated
against a fresh real vendor-policy rejection.

Local validation on 2026-11-06 passed the integrated and root host checks,
three native AMOLED CTest checks, and the S31 build. The real LVGL renderer
was inspected with synthetic policy and generic-access-rejection scenarios;
the new heading fits, contains every required glyph and leaves cup outcomes
in control. HTTP harnesses cover the complete-response/authentication gate,
malformed and unrelated errors, expiry, recovery and unchanged request/retry
behavior. The application is 4,486,512 bytes, with 14% of its 5 MiB slot free;
its binary SHA-256 is
`447aab1d5368dcc6c03b11a694f3d968a65cf58698cf009fa00b6920c9236841`.
These are local build/render results, not new physical-device acceptance.

When no explicit policy code is known, the existing fallback applies:

The home recovery area shows an amber **Cloud access blocked** message with
instructions to open the official La Marzocco app, check application updates
and confirm its agreement when all of the following evidence is present:

- Wi-Fi has an IP, this boot completed network time synchronization and Cloud
  login succeeded.
- Both the device-list and dashboard endpoints have at least two consecutive
  403/412 responses, with at least one endpoint's latest response being 403.
- Both observations follow the latest successful login and are no more than
  two minutes old. A gap longer than two minutes resets the rejection count.

An ordinary transport failure, a 5xx response, a single 412 or a successfully
reported powered-off machine does not trigger this hint. A normal response
from either endpoint clears its rejection count; a new authentication result
clears both. Wi-Fi loss or incomplete clock synchronization suppresses the
hint in favor of the corresponding recovery state. Active cups and their
delivery outcomes retain their existing priority.

This is a suggested troubleshooting step, not a diagnosis of a particular
agreement version: these HTTP codes can have other causes. The firmware does
not accept agreements, change authentication or add requests for this feature.
The existing cached diagnostics expose `officialAppCheckSuggested` on
`/diagnostics/cloud` and `cloud_app_check` on `/diagnostics/grinder`.

The motivating field incident on build `a8ec00d5` had successful login at
uptime 9,452 ms, working Wi-Fi/clock/grinder and repeated 403/412 observations,
with no machine snapshot after several minutes. After the user updated the
official app and accepted its agreement, the same S31 boot and login session
recovered. One automatic afternoon steam command completed in 2,533 ms with
one upstream attempt; fresh Cloud state confirmed steam enabled at level 3.
The home then showed linkage ready and steam preheating. The app-update and
agreement effects were not isolated, and the provider response text was not
captured. This field incident predates the hint itself; no new cup was tested.

The hint revision `a8cbc2db` passed the integrated and root offline checks,
native AMOLED UI tests and the S31 build. The synthetic classifier exercises
paired repeated rejection, unrelated errors, login/clock/Wi-Fi prerequisites,
expiry, bounded counters and recovery. The actual LVGL renderer verifies the
warning text, glyph coverage, two-line layout, clearing, recovery priorities
and current-cup precedence.

Application-only OTA installed 4,483,360 bytes in `ota_1`; the running build
matched. Image SHA-256:
`d6ec1d11b98723845eb3dfffae46d296a06eeac0513f1ded8b9b7188061a05f8`.
At observed uptimes 34, 39 and 44 seconds, clock/Cloud/grinder/storage were
ready, both diagnostic hint flags were false, the afternoon steam policy was
confirmed at level 3, and no active/pending job or control command existed.
The success count stayed at 18. A real home frame showed linkage ready and
the normal latte/steam control. The account prerequisite had already been
resolved, so the new rejection prompt was not induced on hardware. No new
cup or long-duration run was tested on this revision.

## Earlier field evidence as of 2026-10-31

The preceding power-management application was:

| Artifact field | Value |
| --- | --- |
| Build ID | `73db8eca` |
| Application size | 4,453,184 bytes |
| SHA-256 | `1651aa2aa16981cf152e2f8dc587eaf468fd79b7bd71233df64144aa9a9cee2a` |

On **`73db8eca`**, application OTA to `ota_1`, restart, the S31 build and the
full integrated host checks passed. The post-boot gauge reported 100%, 4,188 mV,
zero battery current and 80 mAh design/full/remaining capacity. Ordinary OTA
restart remained silent (zero played-cue counters), preserving the saved 53%
volume. Offline tests cover sleep before button release, silent release
rearming, short-press wake, cue selection, mute, playback failure and busy/failed
sleep admission. The user confirmed all three physical checks: screen-off and
failure cue before releasing a held AI press; continued screen-off after
release; short-press screen-on with the success cue. Readback confirmed
`resetReason: deepSleep`, EXT1 wake cause, one success cue and zero audio
errors. Cloud authentication and the saved `active` mode returned, with battery
still at 100%. The grinder baseline was still pending at the final readback;
this does not establish a completed grinder reconnection or new-cup workflow.

Before the repair, read-only instrumentation (`31da9dac`) reproduced **11%**
with 4,171 mV, 322 mAh remaining and 3,000 mAh design/full capacity. After the
repair, `d83287f8` read **100%**, 4,200 mV and 80 mAh design/full/remaining
capacity. The two instantaneous charging-current samples were +61 and +34 mA.
These readings verify the default-profile mismatch and its correction; they do
not measure full-cycle capacity or deep-sleep current.

On **`d83287f8`**, application OTA to `ota_0`, reboot, the S31 build, integrated host checks and
root host checks passed. Offline tests exercise profile read/update failure,
preservation of an existing 65 mAh profile, short/long wake, busy admission,
shutdown ordering and peripheral timeout/failure. The user confirmed long-press
screen-off and subsequent long-press wake. Readback reported `resetReason:
deepSleep`, EXT1 wake cause, restored Cloud authentication and 100% battery.
This predecessor used long-press wake and release-to-sleep; the current build's
revised timing and feedback require separate acceptance. Extended battery
runtime remains unmeasured.

The preceding history-repair application was:

| Artifact field | Value |
| --- | --- |
| Build ID | `2c3f4497` |
| Application size | 4,412,800 bytes |
| SHA-256 | `e329d61c4f094b6587b2b0303b142fb008090b20555ff6b8c8e9e19cfc00dca2` |

On **`2c3f4497`**, LAN OTA and restart succeeded with the expected image running
in `ota_0`. The first history refresh completed in 13.4 seconds and returned
15 Cloud records. The actual framebuffer showed the three-row list and page
`1 / 5`; the user also confirmed the records were visible on the device.
This validates existing-record display, not a new extraction or grinder result.

The repair preserves the local adapter's `202` loading state, retries transient
Cloud IO lock contention within the existing attempt limit, and retains valid
coffee records with `trend: null` when the chart cannot be read completely.
The integrated and root host suites and S31 build passed. Offline production-code
tests cover trend timeout/malformed responses, missing records, bounded lock
retry and foreground priority. All three statistics endpoints succeeded in the
hardware run; forced trend failure was tested offline only.

On the preceding **`8d4984d3`**, LAN OTA, restart and health recovery succeeded; Cloud
authentication and paired-grinder readiness were observed. A 100-second
observation captured **four automatic BLE temperature updates**; coffee and
steam current temperatures remained present with fresh cached data. This
version resumes the normal 30-second poll after a successful BLE worker
recovery; it retains the 45-second cache validity limit.

On the preceding **`0436954d`** application, the user confirmed four physical
screen orientations and touch behavior. Audible sound was confirmed during an
earlier installation stage. Those drivers did not change in the final BLE
recovery revision, but these earlier checks are not reported as repeated manual
acceptance of `8d4984d3`.

Still open on S31: repeated cup workflows, end-to-end BLE writes, prolonged
stability, battery runtime and full power-loss recovery. One real new-cup
workflow through grinder feedback passed on `96c43cd7` as recorded above.
More PSRAM increases capacity; it does not establish twice the speed.
The current display still uses a single eight-row DMA buffer and 40 MHz QSPI.
Comparable control latency, frame rate, sustained load and endurance have not
been measured. Build/host checks and earlier S3 cup evidence do not close these
S31 hardware gates.
