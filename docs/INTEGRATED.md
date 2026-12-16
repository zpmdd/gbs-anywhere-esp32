# One ESP32: Hub, grinder and native touchscreen

The application in [`firmware/integrated`](../firmware/integrated) runs coffee
controls, Generic WiFi feedback, the native display and LAN OTA on one board.
The display calls the local Hub in-process. Wi-Fi, Cloud authentication, machine
selection and command admission have one owner; no external Hub, phone or
always-on computer is needed at runtime. La Marzocco Cloud is still required.

Start with [guided USB installation](WEB_INSTALLER.md) for a new device.
The manual build and migration sections below are for developers and existing
owners transferring a private identity.

## Before your first shot

[Choose your board](DEVICE_PROFILES.md) · [Read the shot display](LIVE_SHOTS.md) · [Compare screens](GALLERY.md) · [Check the installed build](PROGRESS.md#usb-firmware-set)

| LCD 1.69 · ready | Live flow | Smart steam |
| :---: | :---: | :---: |
| ![Compact controls](images/lcd-home.png) | ![Flow in g/s](images/lcd-shot.png) | ![Steam policy](images/lcd-steam.png) |

The screens above use synthetic data. Confirm the selected machine, Bluetooth
subscription and machine-paired scale before a normal cup. The live display
uses local notifications. Cloud and grinder feedback can arrive later.

## Board profiles

| Profile | Flash / PSRAM | Build directory | NVS partition size |
| --- | --- | --- | --- |
| `touchscreen` | Waveshare ESP32-S3-Touch-LCD-1.69, 16 MB / 8 MB octal | `build-integrated` | `0x15000` |
| `headless` | ESP32-S3, 8 MB / 8 MB octal | `build-integrated-headless` | `0x6000` |
| `amoled175` (experimental) | Waveshare ESP32-S3-Touch-AMOLED-1.75, 16 MB / 8 MB octal | `build-integrated-amoled175` | `0x15000` |
| `lcd4b` (experimental) | Waveshare ESP32-S3-Touch-LCD-4B, 16 MB / 8 MB octal | `build-integrated-lcd4b` | `0x15000` |
| `amoled216` (experimental) | Waveshare ESP32-S3-Touch-AMOLED-2.16, 16 MB / 8 MB octal | `build-integrated-amoled216` | `0x15000` |
| `mosaico` (experimental) | ESP-Mosaico ESP32-S31, 16 MB NOR / 16 MB PSRAM | `build-integrated-mosaico` | `0x15000` |

Check the [branch and profile table](DEVICE_PROFILES.md) first. The default
`main` build uses native USB Serial/JTAG with GPIO0 for reopening headless
setup. LCD 4B requires an explicit `lcd4b` build on `main`. The round panel
uses `manes/amoled-175`.

The 2.16 AMOLED profile is a separate 480 x 480 adaptation with CO5300/CST9220,
AXP2101 power telemetry, QMI8658 orientation and optional short audio cues.
See [AMOLED local validation and hardware boundaries](AMOLED216.md). Its
device model is `lamabuddy-esp32s3-amoled216`; it is not a drop-in image for
the LCD or headless board. Field validation covers rotation/touch, power cycles,
scale battery retention and real cups; the latest display fix has separate
local and startup evidence. See the profile's exact-build validation status.

ESP-Mosaico shares the 480 x 480 interface and workflow with its own board
driver, BMI270, read-only BQ27220 and ES8311 audio. Its model is
`lamabuddy-esp32s31-mosaico`. It requires its S31 SDK and partition table;
equal screen resolution does not make the S3 binary compatible. See
[Mosaico installation and validation](MOSAICO.md).

The touchscreen is 240 x 280, with **USB-C on the right**. ST7789 pins are
DC4/CS5/SCLK6/MOSI7/RST8/BL15; CST816 pins are SDA11/SCL10/RST13/INT14.
Other boards need a verified wiring/memory profile. Within the touchscreen
profile, a failed touch-controller probe leaves Hub/grinder services running
without starting display tasks; this does not make arbitrary boards compatible.

Home has four weight presets, boiler temperature, a large steam level 1/2/3
with current/target steam temperatures below, and a direct grinder-linkage card.
Settings, BBW, prebrew, power/standby, existing schedule editing and multi-cup
history share the native UI. Persistent confirmed dose selection prevents an
older Cloud snapshot from silently clearing the selected weight.

## Build and local checks

For the S3 profiles, install ESP-IDF **5.5.4** with the ESP32-S3 toolchain,
matching the pinned public CI image. The field binary used a local 5.5.4-based checkout; public rebuilding
is separate from that exact-binary acceptance. ESP-IDF 5.5.0 lacks a transport API used by
the pinned WebSocket component and cannot build this application. Host checks need a C compiler,
Python from the IDF environment and zlib development headers (`zlib1g-dev` on
Debian/Ubuntu). From the repository root:

```sh
. "$HOME/esp/esp-idf/export.sh"
cd firmware/integrated
sh tools/check-integrated.sh
sh tools/build-integrated.sh touchscreen
# Use this instead for the integrated headless board:
sh tools/build-integrated.sh headless
# Compile the new AMOLED board without contacting hardware:
sh tools/build-integrated.sh amoled216
```

For `mosaico`, select the S31 branch and export its separate **ESP-IDF 6.2 preview**
checkout, at the revision documented in [MOSAICO.md](MOSAICO.md). From
`firmware/integrated`, run:

```sh
sh tools/build-integrated.sh mosaico
sh tools/check-integrated.sh
```

The first S31 build downloads the managed cJSON sources needed by the host
checks. Use separate shells for the two SDK environments. Build directories
have separate configuration, but `managed_components` and the dependency lock
belong to the source checkout: do not build S3 and S31 concurrently there.
Use separate source copies for parallel cross-target regression builds.

`sdkconfig` is scoped to each build directory. The dependency lock is included;
no private checkout, asset cache or pre-generated local build directory is
needed. Generated C fonts/icons are checked in with their licenses. The
optional `integrated/simulator` uses SDL2 and `--self-test` with synthetic data.

The root `idf.py build` still builds the lightweight companion. It does not
select this integrated application.

## First installation and identity handover

For a fresh installation use the [USB wizard](WEB_INSTALLER.md) to register
an identity and pair directly. Choose the manual route below only when
importing an existing identity. Stop the old client before the new board
takes over, and keep all clients idle during the pairing quiet period.

### Optional desktop identity migration

Follow the [pairing and export instructions](COMPANION.md#migrating-from-docker)
with a desktop version that includes pairing recovery.

The root `tools/provision.py` prepares ignored `.private/config.json` from the
saved desktop integration, pairing and pinned grinder certificate. It does not
flash hardware. The integrated importer consumes that configuration and
requires the selected machine's serial explicitly; it does not guess a machine
when the serial is absent. Cloud login field limits are 96/128 bytes here, and
the importer rejects configurations exceeding those Hub capacities.

Example, from the repository root, for a **new touchscreen installation**:

```sh
python firmware/integrated/tools/prepare-integrated-nvs.py \
  .private/config.json .private/integrated-touch-first-install \
  --profile touchscreen --include-cloud --include-grinder
```

For another board, use its matching `--profile headless`, `--profile amoled216`
or `--profile mosaico` and a different output directory. The generator creates
a fresh Hub token and imports the retired Cloud/pairing identity, with grinder
mode initially **monitor**. It writes a
0700 directory with 0600 files and never opens a serial port. Do not import the
identity while another client is still using it.

The generated `nvs.bin` belongs at offset `0x9000` in the selected integrated
partition table. After backing up the intended board, install its matching
bootloader/partition/application through USB using `idf.py -B <build-directory>
-p <port> flash` (add `--preview` for Mosaico), then write that profile's
generated NVS at `0x9000` and reboot.
The lightweight companion's NVS image and partition layout are different.
The touchscreen application slots start at `0x30000`, `0x430000`, `0x830000`;
the headless slots start at `0x20000`, `0x220000`, `0x420000`. Mosaico uses
three 5 MB slots at `0x30000`, `0x530000`, `0xa30000`; follow its
[initial-install guide](MOSAICO.md). Application-only OTA cannot change a chip
target or partition layout.

Never use this initial NVS import for an application update: it would replace
configuration and journal state. The public development profiles do not arm
Secure Boot/Flash Encryption provisioning. Release security gates and HTTPS-v2
identity provisioning are separate; this source publication is not a certified
production security configuration. The default operational API is authenticated
LAN HTTP, not a public internet service.

## Confirm setup and enable recipe following

The touchscreen advertises `lamabuddy-touch.local:8787`; headless advertises
`lamabuddy-integrated.local:8787`, S3 AMOLED `lamabuddy-amoled216.local:8787`
and Mosaico `lamabuddy-mosaico.local:8787`. Authenticate with the generated
token using the existing `Authorization: Bearer` API. Verify the model and selected machine
before enabling controls. Configuration requests should be made from a private
client that does not print tokens or passwords.

| Endpoint | Purpose |
| --- | --- |
| `GET /health` | Model, firmware/build identity and resource state. |
| `GET /machine/binding` and `GET /machine/state` | Selected machine identity and cached state. |
| `GET /diagnostics/grinder` | Connection, current task, last feedback, recipe-follow stage and target. |
| `POST /controls/grinder-mode` | Set `active` and explicit `confirm: true`; verify the requested mode in diagnostics. |
| `POST /controls/grinder-recipe` | Set `enabled` and, on first enable, `ownerPassword` for the grinder's ordinary web export. Stored in NVS; never returned in diagnostics. |
| `POST /diagnostics/grinder/recipe-probe` | Read-only historical log match by `grindUuid`, while idle; does not set machine weight or prove a new-cup flow. |
| `GET /diagnostics/display` and `GET /diagnostics/display/frame` | Touch/display diagnostics and actual RGB565 framebuffer; no remote touch injection. |

### Scale observations

`/machine/state` exposes optional `scaleConnected`, `thingScaleConnected`,
`scaleBatteryLevel`, `scaleCalibrationRequired` and `scaleName` alongside
`scaleObservedMs`. The timestamp is milliseconds since **this ESP boot**, not
Unix time; zero means no valid connection observation. Compare it with the same
device's uptime and never carry it across reboot or machine selection.

The LCD/headless keeper retains its original full-refresh and token-renewal schedule;
there is no additional periodic scale GET. Existing successful Dashboard reads
and control preflight reads publish scale fields, with control preflight
publication leaving temperature and preset freshness unchanged. The touchscreen
still offers a coalesced manual refresh through the existing Cloud owner.
GET `/machine/state` itself does no Cloud IO. An idle observation can expire
before the next existing refresh; the UI then shows unavailable or expired data.

LCD/headless observations expire at 60 seconds. Missing/invalid connection fields, an offline
machine or expired observations produce `null` scale values instead of a stale
online/offline claim. Battery and calibration are shown only for a fresh connected
scale; battery must be finite and within 0..100. The two connection fields retain
their separate upstream meanings, with BBW connection taking precedence for
battery availability. This is Cloud-observed state, not direct scale telemetry.

The standalone `hub_cloud_refresh_scale()` API has no automatic LCD/headless
caller. Its optional one-GET path still uses the shared IO owner and foreground
admission checks. Removing the extra scale cadence restores the existing
scheduling boundary; it does not establish control latency or scale power-state
acceptance on the current board. Record those results against the installed build.

S3 AMOLED and Mosaico use the shared AMOLED policy: five-minute connection
freshness, retained battery history and bounded idle accessory reads. See
[AMOLED scale observations](AMOLED216.md#interface-and-device-state) for that
policy; the S3 board's battery-session results are not S31 acceptance.

Recipe following is opt-in. After successful `brewAccept` of a fresh grind,
the worker performs one Owner-authenticated ordinary log export. It validates
ZIP sizes/CRC, streams the CSV and uniquely matches the task's `grind_uuid`,
successful grind and GbS-enabled row before using `recipe_brew_weight` (mg).
It does not use the last row, a hardcoded handle map or an external database.

The recipe target may change on every grind. The bridge accepts whole grams
from 1 to 200. After matching the grind, it reads the selected machine's
Dashboard under the same command lock it uses for the write. It selects Dose A
or B when its stored weight matches the target. If both match, an explicitly
active dose takes priority. If neither matches, it selects A and updates its
weight, carrying B's exact value into the paired write. An explicit, fresh
online reading of the active dose can save the selection write. If that dose
already holds the target, one read can finish the operation. A generic or
missing mode still requires a selection write.

The first attempt starts as soon as the grinder log matches. After a complete
HTTP 412 with an empty body, the automatic worker can wait four seconds for a
second attempt, then eight seconds for a third. The waits release the command
queue and Cloud lock. Each attempt reads both presets again and uses the
original grind's target. The total window is 45 seconds from the start of the
task, with at most 12 seconds per command. The grinder log is downloaded once.

A rejected selection or dose write first triggers an online readback. The
operation can finish immediately if the machine reports the requested active
slot and both expected weights. A further attempt is allowed after a confirmed
empty 412 if the readback shows the expected starting or target weights, or if
that read also returns an empty 412. Conflicting weights, explicit service
errors, and a lost response after sending a write stop automatic recovery.
Manual weight control, a replacement grind, a changed machine binding or
observed extraction cancels the old operation. Manual guarded weight controls
retain one short retry on an empty preflight 412. Diagnostics report
`recipe_follow.weight_attempts` and the HTTP status and response size per step.
[S31 field comparison](MOSAICO.md#recipe-weight-field-comparison)

Touchscreen smart weights and automatic recipe weights explicitly request the
12-second network margin and return as soon as they finish. Clients that omit
`clientTtlMs` retain the 8-second default. Fresh-read validation, absolute expiry
and the no-replay rule remain unchanged.

There is not yet a reliable live extraction-start signal. **Wait for the target
weight to be highlighted and the recipe command to complete before pulling
the lever.** A completed successful Cloud command displays `已同步`; it does not
add an operator verification step or require the scale to be online. A failed or
unconfirmed sync still needs the operator to check the weight.
Shot history keeps the measured time. For successful `brewDone` feedback, the
bridge caps the duration at 65,535 ms because the E65W wraps longer values.
This limit applies to every recipe. The weight follows the usual feedback path.
When the cap applies, the AMOLED receipt shows both the measured time and the
time sent to the grinder.

### Cloud control connections and timing

Guarded BBW mode, dose and paired prebrew settings reuse one HTTPS client for
their fresh Dashboard read and following write, within the existing command
lock. Each request has a new signature and the existing deadline; the client
is released before unlocking. Background reads, authentication and unrelated
controls retain their existing connection policy. Scoped requests use one
authenticated session. A connection failure before sending a write retains its
existing retry. A transport failure after sending a write leaves delivery unknown. Scale connection state
remains independent of manual Cloud weight settings.

Periodic idle coffee-record reads yield while interactive commands are pending
and for ten seconds after a manual interactive command finishes. The original
due time is retained, so an overdue read resumes after the window; deferral is
not a Cloud failure. Startup and new-job baselines, active-job polling,
authentication and result delivery keep their existing behavior. This window
does not interrupt a GET that has already started, so an initial interaction
can still wait for an in-flight background read.

The protected `/diagnostics/slow-cloud-reads` response includes the last
executed coordinator command's `cloudHttp.commandTiming`, correlated by
`requestId` with `/diagnostics/commands?id=...`. It records lock, cooldown,
heap wait, context, signing, HTTP and local-save timings. Missing stages are
`null`; at most four HTTP records are retained, with explicit truncation.
`connectMs`, `headersSentMs` and `firstResponseMs` are milestones measured from
the start of `perform`, not additive durations. `connectMs` includes DNS/TCP/TLS.
`reusedHandle` alone does not prove connection reuse: check `connectionEvents`
and response completion too. Timing does not change terminal command status,
extend the deadline or establish independent machine-state confirmation.

## LAN updates and observation

Use the integrated application's own OTA tool and the target's current token:

```sh
cd firmware/integrated
python tools/run_ota_update.py \
  --base-url http://lamabuddy-touch.local:8787 \
  --token-file /private/path/hub-token.txt \
  --image build-integrated/lamabuddy_esp32_s3_hub.bin \
  --restart --wait-health
```

Choose the headless URL/image only for that board. OTA admission rejects an
active job and blocks new acceptance while an image is staged. Check running
versus boot partition and the build ID after a restart. A lost upload response
must be reconciled through status, rather than blindly uploading again.

`tools/display_preview.py` reads actual screen pixels and serves a local preview;
`tools/record_grinder_recipe.py` captures bounded, redacted cached-state samples.
The recorder retains both scale connection fields, battery percentage and
`scaleObservedMs` so a stale observation can be distinguished from a fresh
disconnect. Recording does not trigger a Cloud refresh.
Use `--help` for their local arguments. Captures and credentials stay outside
Git. No test or build step invokes these tools against a real device.

## Acceptance and remaining work

One source-build cup passed automatic 20 g -> 30 g following before the lever,
30.2 g / 27.696 s feedback and observed grinder adjustment. Read the
[exact-build field report](RECIPE_FOLLOW_ACCEPTANCE.md) before treating a new
binary as accepted. Reverse 20 g following, headless integrated hardware, E80,
network faults, endurance and reliable extraction-start protection remain open.
