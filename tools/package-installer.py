#!/usr/bin/env python3
"""Prepare a six-board USB distribution from isolated integrated builds."""
import argparse
import hashlib
import io
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]
SITE = ROOT / 'installer'
BOARDS = json.loads((SITE / 'boards.json').read_text(encoding='utf-8'))
FILES = ['bootloader/bootloader.bin', 'partition_table/partition-table.bin',
         'ota_data_initial.bin', 'lamabuddy_esp32_s3_hub.bin']
ASSETS = ['index.html', 'style.css', 'app.js', 'flash.js', 'wizard.js', 'pairing-guide.js',
          'identity.js', 'serial.js', 'diagnostics.html', 'diagnostics.js', 'diagnostic-log.js',
          'boards.js', 'release.json']
VENDOR = {'esptool-js/bundle.js': 'esptool.js', 'esptool-js/LICENSE': 'LICENSE',
          'pako/LICENSE': 'LICENSE-pako', 'atob-lite/LICENSE.md': 'LICENSE-atob-lite'}
SHA = lambda data: hashlib.sha256(data).hexdigest()


def layout(key):
    return ([0x2000 if key == 'mosaico' else 0, 0x8000] +
            ([0xf000, 0x20000] if key == 'headless' else [0x1e000, 0x30000]))


def validate(key, contents):
    boot, table, ota, app = contents
    start, _, selector, factory = layout(key)
    slot = {'headless': 2, 'mosaico': 5}.get(key, 4) << 20
    keys = {'headless': 0x640000, 'mosaico': 0xf30000}.get(key, 0xc30000)
    entries = [(1, 2, 0x9000, selector - 0x9000, 'nvs', 0), (1, 0, selector, 8192, 'otadata', 0),
               (1, 1, selector + 8192, 4096, 'phy_init', 0), (0, 0, factory, slot, 'factory', 0),
               (0, 16, factory + slot, slot, 'ota_0', 0), (0, 17, factory + 2 * slot, slot, 'ota_1', 0),
               (1, 4, keys, 4096, 'nvs_keys', 1)]
    expected = b''.join(struct.pack('<HBBII16sI', 0x50aa, t, sub, off, size, name.encode(), flags)
                        for t, sub, off, size, name, flags in entries)
    expected += b'\xeb\xeb' + b'\xff' * 14 + hashlib.md5(expected).digest()
    if table != expected.ljust(3072, b'\xff') or ota != b'\xff' * 8192:
        raise ValueError(f'{key}: partition table or OTA selector mismatch')
    for image, limit in [(boot, 0x8000 - start), (app, slot)]:
        if (not 256 <= len(image) <= limit or len(image) % 4 or image[0] != 0xe9 or
                image[3] != (0x3f if key == 'headless' else 0x4f) or
                int.from_bytes(image[12:14], 'little') != (32 if key == 'mosaico' else 9) or
                image[23] != 1 or hashlib.sha256(image[:-32]).digest() != image[-32:]):
            raise ValueError(f'{key}: wrong chip, flash size, length or image hash')
        if any(x in image for x in (b'/Users/', b'/home/', b'.private/', b'/private/tmp/')):
            raise ValueError(f'{key}: local paths in firmware')
    info = BOARDS[key]
    if (app[48:80].split(b'\0')[0] != info['commit'][:7].encode() or
            info['model'].encode() + b'\0' not in app or b'@GBS ' not in app):
        raise ValueError(f'{key}: wrong model, firmware revision or missing USB setup')


def build_parts(key, build):
    flash = json.loads((build / 'flasher_args.json').read_text(encoding='utf-8'))
    if (flash['extra_esptool_args']['chip'] != ('esp32s31' if key == 'mosaico' else 'esp32s3') or
            flash['flash_settings']['flash_size'] != ('8MB' if key == 'headless' else '16MB') or
            len(flash['flash_files']) != 4 or
            {int(k, 0): v for k, v in flash['flash_files'].items()} != dict(zip(layout(key), FILES))):
        raise ValueError(f'{key}: unexpected flash files, target or offsets')
    cache = (build / 'CMakeCache.txt').read_text(encoding='utf-8')
    flags = set(re.findall(r'^HUB_(\w+):BOOL=ON$', cache, re.M))
    expected = {'headless': {'GRINDER'}, 'touchscreen': {'TOUCHSCREEN'}, 'lcd4b': {'LCD4B'},
                'amoled175': {'AMOLED_175', 'TOUCHSCREEN'}, 'amoled216': {'AMOLED_216', 'TOUCHSCREEN'},
                'mosaico': {'MOSAICO'}}
    console = 'USB_HS_CONSOLE_USB_CDC_AUTO_INIT' if key == 'mosaico' else 'ESP_CONSOLE_USB_SERIAL_JTAG'
    if (flags != expected[key] or re.search(r'^GBS_CUE_PCM_HEADER:[^=]+=.+', cache, re.M) or
            f'CONFIG_{console}=y' not in (build / 'sdkconfig').read_text(encoding='utf-8').splitlines()):
        raise ValueError(f'{key}: check profile, USB console and public sound defaults')
    contents = [(build / name).read_bytes() for name in FILES]
    validate(key, contents)
    if SHA((build / FILES[-1]).with_suffix('.elf').read_bytes()) != contents[-1][176:208].hex():
        raise ValueError(f'{key}: app and ELF differ')
    return contents


def manifest(key, contents):
    entries = [dict(path=Path(name).name, offset=offset, size=len(data), sha256=SHA(data),
                    md5=hashlib.md5(data).hexdigest()) for offset, name, data in zip(layout(key), FILES, contents)]
    return dict(**BOARDS[key], chip='ESP32-S31' if key == 'mosaico' else 'ESP32-S3',
                flash='8MB' if key == 'headless' else '16MB', elfSha256=contents[-1][176:208].hex(), parts=entries)


def encode(obj):
    return (json.dumps(obj, indent=2, ensure_ascii=False) + '\n').encode()


def package(builds):
    release = {}
    for key in BOARDS:
        suffix = '' if key == 'touchscreen' else '-' + key
        build = builds / key / 'firmware/integrated' / ('build-integrated' + suffix)
        contents = build_parts(key, build)
        image = manifest(key, contents)
        folder = SITE / key
        folder.mkdir(exist_ok=True)
        for part, data in zip(image['parts'], contents):
            (folder / part['path']).write_bytes(data)
        (folder / 'manifest.json').write_bytes(encode(image))
        release[key] = dict(manifest=f'{key}/manifest.json', installable=True, sha256=SHA(encode(image)),
                            version=image['elfSha256'][:8], commit=image['commit'])
    (SITE / 'release.json').write_bytes(encode(dict(version=SHA(encode(release))[:12], boards=release)))
    (SITE / 'vendor').mkdir(exist_ok=True)
    for source, name in VENDOR.items():
        shutil.copyfile(SITE / 'node_modules' / source, SITE / 'vendor' / name)


def checked_files():
    release = json.loads((SITE / 'release.json').read_text(encoding='utf-8'))
    if set(release['boards']) != set(BOARDS) or release['version'] != SHA(encode(release['boards']))[:12]:
        raise ValueError('Incomplete release')
    paths = ASSETS + ['vendor/' + name for name in VENDOR.values()]
    for key, info in release['boards'].items():
        names = [key + '/' + Path(p).name for p in FILES]
        data = [(SITE / name).read_bytes() for name in names]
        validate(key, data)
        path = key + '/manifest.json'
        expected = manifest(key, data)
        if ((SITE / path).read_bytes() != encode(expected) or info != dict(manifest=path, installable=True,
                sha256=SHA(encode(expected)), version=expected['elfSha256'][:8], commit=BOARDS[key]['commit'])):
            raise ValueError(f'{key}: release mismatch')
        paths += names + [path]
    for name in paths:
        path = SITE / name
        if not path.is_file() or path.is_symlink() or path.parent.is_symlink():
            raise ValueError(f'Unexpected or missing asset: {name}')
    return paths


def sources(output):
    # Only committed project files. Exclude binary delivery copies and generated artifacts.
    with zipfile.ZipFile(output, 'w', zipfile.ZIP_DEFLATED) as out:
        for rev in ['HEAD'] + sorted({b['commit'] for b in BOARDS.values()}):
            args = ['git', 'archive', '--format=zip', rev]
            if rev != 'HEAD':
                args += ['firmware', 'LICENSE', 'NOTICE', 'docs', 'tools', 'README.md']
            else:
                args += ['installer', 'start-installer.command', 'start-installer.cmd', 'LICENSE', 'NOTICE', 'tools', 'docs', 'README.md', 'README.zh-CN.md', 'README.de.md']
            src = subprocess.check_output(args, cwd=ROOT)
            with zipfile.ZipFile(io.BytesIO(src)) as tree:
                for name in tree.namelist():
                    if name.endswith('/') or name.endswith('.bin'):
                        continue
                    if re.search(r'(^|/)(\.private|node_modules|\.env|__pycache__)(/|$)|\.(pem|key|sqlite3|db)$', name):
                        raise ValueError(f'Unexpected source entry: {name}')
                    out.writestr(('web' if rev == 'HEAD' else rev) + '/' + name, tree.read(name))
            if rev != 'HEAD':
                out.writestr(rev + '/firmware/integrated/version.txt', rev[:7] + '\n')


def deploy(output):
    files = checked_files()
    if any(subprocess.check_output(['git', 'status', '--porcelain'], cwd=ROOT)):
        raise ValueError('Commit installer changes before exporting corresponding source')
    output.mkdir(parents=True, exist_ok=False)
    for name in files:
        target = output / name
        target.parent.mkdir(exist_ok=True)
        shutil.copyfile(SITE / name, target)
    sources(output / 'source.zip')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--builds', type=Path, help='Import six separate source trees with public builds')
    parser.add_argument('--output', type=Path, help='Export a new hosted directory from a clean commit')
    args = parser.parse_args()
    if args.builds:
        package(args.builds)
    if args.output:
        deploy(args.output)
    print(f'Validated {len(BOARDS)} USB profiles, {len(checked_files())} static files')
