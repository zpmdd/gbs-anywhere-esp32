# LamaBuddy Web Serial installer

[User instructions](../docs/WEB_INSTALLER.md) · [Pairing and feature guide](../docs/FRIEND_ONBOARDING.md) · [Optional private hosting](../docs/SITE_ACCESS.md)

From the **repository root** run `python3 installer/serve.py` (Windows `py -3 installer/serve.py`).
Open [127.0.0.1:8765](http://127.0.0.1:8765/) in desktop Chrome or Edge.
The server verifies all six manifests and 24 images, serves a fixed list of
assets, and accepts only the loopback host. Python 3.9+ is sufficient.
Use the full branch ZIP. A single copied HTML file cannot provide USB setup.

## Verify a newly installed device

Check the model and the ELF prefix against the [firmware table](../docs/PROGRESS.md#usb-firmware-set).
For a Mini R, check Bluetooth readiness and the machine's scale before a normal
brew. See the [shot checklist](../docs/LIVE_SHOTS.md) and [screens](../docs/GALLERY.md).
The local ZIP and any independently hosted export can have different versions.

## Distribution layout

- `boards.json` lists the exact source revisions and model IDs. Each revision
  is reachable from the corresponding device branch. Pinned versions can
  precede documentation-only updates to that branch.
- `release.json` pins one manifest per profile. Each manifest records its
  commit, chip, capacity, model, ELF digest, offsets, lengths and file checksums.
  The short version displayed is the first eight digits of the ELF SHA-256.
- `flash.js` verifies downloads with Web Crypto and queries the chip, security
  settings, flash capacity and partition table before writing. Four independent
  writes preserve gaps. For a matching board layout NVS and NVS keys are
  outside those writes. The last write resets OTA selection to factory.
  Readback uses the loader's on-device MD5. A rebooted board must report the
  selected model and full ELF SHA-256 over USB after a fresh installation.
  Integrity checks assume a trusted download and do not replace signed firmware.
- S3 uses the bundled serial stub with compression. ESP32-S31 uses ROM mode,
  1024-byte uncompressed blocks, no stub and a bootloader at 0x2000. BOOT and
  a normal power cycle are part of the S31 procedure.
- The normal server and wizard do not need a CDN, npm, Git, Python packages,
  an ESP-IDF installation or hosted access credentials.

## Maintainer checks

Use Python 3.9+, Node.js 22+ and npm. Run from a clean, full checkout.

```sh
npm ci --ignore-scripts --prefix installer
npm test --prefix installer
python3 tools/package-installer.py
```

The tests use synthetic data and a memory-backed serial command handler.
The latter checks the bundled loader's actual data packets against every
packaged binary, including compressed S3 and uncompressed S31. These tests
cannot establish real USB enumeration, touch, power or coffee behavior.
Use a spare board and explicit hardware authorization for field testing.

## Update the firmware set

1. Fetch all hardware branches, review their code and update the full commits
   in `installer/boards.json`. Use isolated source archives with no private
   NVS, user recordings or reused build configuration. Source the correct
   SDK in separate shells. S3 uses ESP-IDF v5.5.4 and S31 uses the
   [pinned preview](../docs/MOSAICO.md#hardware-and-toolchain).
2. Set `BUILDS` to the same fresh absolute directory in both shells. Run the
   following helper from the installer checkout, once for each profile, in
   its SDK environment. The version file pins the embedded Git prefix when
   building without a Git working tree.

```sh
build_installer_profile() (
    set -eu
    profile=$1
    revision=$(python3 -c 'import json,sys; print(json.load(open("installer/boards.json",encoding="utf-8"))[sys.argv[1]]["commit"])' "$profile")
    target="${BUILDS:?Choose an empty build directory}/$profile"
    mkdir "$target"
    git archive "$revision" | tar -xf - -C "$target"
    printf '%.7s\n' "$revision" > "$target/firmware/integrated/version.txt"
    sh "$target/firmware/integrated/tools/build-integrated.sh" "$profile"
)
# S3 shell
for profile in headless touchscreen amoled175 amoled216 lcd4b
do
    build_installer_profile "$profile" || break
done
# S31 shell, with the same helper and BUILDS
build_installer_profile mosaico
```

3. Import the isolated builds, rerun checks and commit the public files.

```sh
python3 tools/package-installer.py --builds "$BUILDS"
npm test --prefix installer
git diff --check
```

4. After committing, `python3 tools/package-installer.py --output /path/to/new-release`
   exports a new allowlisted directory with corresponding source in `source.zip`.
   Keep previous releases for rollback. Serve the directory behind the
   [authenticated gateway](../docs/SITE_ACCESS.md) for private hosting. Do not
   expose the loopback server, working tree or database on a network.

The vendored browser bundle comes from [esptool-js](https://github.com/espressif/esptool-js)
0.7.1. The npm lockfile pins package integrity and the vendor folder includes
its Apache-2.0 license and the licenses for pako and atob-lite. See [NOTICE](../NOTICE).
