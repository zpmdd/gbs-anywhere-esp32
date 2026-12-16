# LamaBuddy USB installation

[Download the local installer ZIP](https://github.com/zpmdd/gbs-anywhere-esp32/archive/refs/heads/manes/web-installer.zip) · [Installer source](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/web-installer) · [Pinned firmware commits](https://github.com/zpmdd/gbs-anywhere-esp32/blob/manes/web-installer/installer/boards.json)

Use a **desktop Chrome or Edge** browser and one USB data cable. The step-by-step wizard is in Simplified Chinese. The ZIP bundles [six pinned experimental builds](PROGRESS.md#usb-firmware-set). A hosted copy can be on a different revision. Compare the version before installing. Only the hosted service requires its operator's access code. Devices have no activation limit.

## Open the installer

- **Hosted** — Open the HTTPS link supplied by the operator, enter the access code and leave the tab open during installation. If the code expires, reauthorize in a new tab and resume.
- **Local** — Extract the whole ZIP. With Python 3.9 or later installed, double-click `start-installer.cmd` on Windows or `start-installer.command` on macOS. If the default browser lacks USB support, copy the address into Chrome or Edge. Alternatively, open a terminal in the extracted folder and run one command below.

| System | Command |
| --- | --- |
| Windows | `py -3 installer/serve.py` |
| macOS or Linux | `python3 installer/serve.py` |

Open [the local page](http://127.0.0.1:8765/) on that computer. Keep the terminal running and press Ctrl+C when done. If the port is busy, append `--port 8766` and use the new printed address. Opening the HTML file directly will not work. The server checks the package on startup and only listens on loopback. Firmware and the serial library are bundled, so flashing can run offline. Device sign-in and Cloud coffee functions still require internet access.

## Verify the running firmware

After a normal reboot, reconnect and compare the detected model and eight-character version with the [package table](PROGRESS.md#usb-firmware-set). The version is an ELF digest prefix. It differs from the Git revision. For a first brew, follow the [Mini R checklist](LIVE_SHOTS.md). Keep the scale paired to the machine.

## Select the exact hardware

| Label on the device | Wizard profile | Flash / PSRAM | Source and special instructions |
| --- | --- | --- | --- |
| ESP32-S3 N8R8 without a display | `headless` | 8 / 8 MB | [main](https://github.com/zpmdd/gbs-anywhere-esp32/tree/main). Requires octal PSRAM, native USB and BOOT on GPIO0. |
| Waveshare ESP32-S3-Touch-LCD-1.69 | `touchscreen` | 16 / 8 MB | [LCD 1.69](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/lcd-169). 240 × 280. Audio step skipped. |
| Waveshare ESP32-S3-Touch-AMOLED-1.75 | `amoled175` | 16 / 8 MB | [Round AMOLED](https://github.com/zpmdd/gbs-anywhere-esp32/blob/manes/amoled-175/docs/AMOLED175.md). 466 × 466. Physical acceptance pending. |
| Waveshare ESP32-S3-Touch-AMOLED-2.16 | `amoled216` | 16 / 8 MB | [Square AMOLED](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/amoled-216). 480 × 480. Check the S3 marking. |
| Espressif ESP-Mosaico ESP32-S31 | `mosaico` | 16 / 16 MB | [S31](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/s31). 480 × 480. Power off, hold BOOT, power on and select the download port. |
| Waveshare ESP32-S3-Touch-LCD-4B | `lcd4b` | 16 / 8 MB | [main, 4B profile](https://github.com/zpmdd/gbs-anywhere-esp32/blob/main/docs/LCD4B.md). 480 × 480 RGB. Use the ESP32-S3 USB connector, number 10 in the [board diagram](https://docs.waveshare.net/ESP32-S3-Touch-LCD-4B/). |

The root lightweight companion and external-Hub preview have separate setup procedures. The USB installer distributes the integrated application. Even boards with identical screen resolutions or chip IDs may have incompatible displays, power wiring and flash layouts. **The browser cannot identify an S3 panel automatically.** Check the printed model before confirming. Close serial monitors and other installer tabs.

## Write, verify and set up

1. Save a private backup of any firmware and settings you need. Disconnect other boards. For an existing compatible LamaBuddy installation, choose **已有 LamaBuddy，直接连接** to configure it without writing anything.
2. Select the model, confirm the backup, click **安装固件** and choose its USB port. The wizard checks the four downloads, chip, security state, capacity and partition table. An unfamiliar layout stops the first attempt. Only after confirming the board and backup may you expand **首次安装提示分区不同？** and allow replacement. This can make old data unusable. Protected chips and unexpected sizes remain blocked.
3. Keep power connected. The wizard writes the application, bootloader, partition table and OTA selector, then selects the factory application on restart. Each part is checked on the device. On a matching layout the NVS partitions are left alone. This is neither a full erase nor a backup. An interrupted write may require another USB installation.
4. Release BOOT and start normally. On S31, power off and back on, then choose the new LamaBuddy Mosaico port. Click **下一步** and **连接设备**. In the same session the wizard compares the running board and full ELF digest with the image just written. Stop if they differ.
5. New installations open a ten-minute USB setup window. To reopen, use **设置 → USB 电脑配置** on the panel. For headless, connect to the running application, hold BOOT, click **开启无屏配置** and release BOOT after confirmation. Do not reset while holding it.
6. Save 2.4 GHz Wi-Fi, reconnect after restart, sign in with the official La Marzocco account and select your machine. Credentials travel over USB to the board. The board contacts the vendor. Enable only installed accessories. Leave the scale off unless you have the Acaia × La Marzocco Connected Scale paired with the machine.
7. For the E65W, stop any previous bridge or desktop/Docker client first. Keep the grinder idle on its local Wi-Fi pairing screen. Accept the matching code, observe the protected wait and supply the grinder's displayed ID only when prompted. Never delete a working pairing just because the grinder restarts.
8. Verify Owner log access for time-only feedback. It needs a matching target for that job. Choose steam windows and confirm sound where supported. Public builds use synthesized cues. Confirm whether to enable feedback, click **完成设置**, then check the first fresh job and target before brewing. An acknowledgement alone does not prove a grind change.

## Recovery and limits

If USB is missing, try a direct data cable. For S3, hold BOOT while tapping RESET, then release BOOT. For S31 see the [Espressif procedure](https://docs.espressif.com/projects/esp-dev-kits/zh_CN/latest/esp32s31/esp-mosaico/user_guide.html). Close the setup connection before opening **USB 故障诊断**. Record the issue, mark a black screen if relevant and download the filtered report locally. Review before sharing. There is no automatic upload.

Build checks and simulated USB writes do not certify a physical board. In particular the round AMOLED and headless profiles need field checks. Earlier 4B feedback worked, but a black-screen report remains open. Keep the previous working firmware and use the recorded [hardware evidence](COMPATIBILITY.md) for each revision. The [maintainer guide](https://github.com/zpmdd/gbs-anywhere-esp32/blob/manes/web-installer/installer/README.md) covers rebuilding the public files.
