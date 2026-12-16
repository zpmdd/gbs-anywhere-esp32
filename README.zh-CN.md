<p align="center">
  <a href="README.md">English</a> · <a href="README.zh-CN.md">简体中文</a> · <a href="README.de.md">Deutsch</a>
</p>

# LamaBuddy · USB-Installer

**当前为 USB 安装器分支。** 完整解压 ZIP 后，从根目录启动向导。 [USB](installer/README.md) · [配对](docs/FRIEND_ONBOARDING.md) · [托管](docs/SITE_ACCESS.md)

Starten mit `python3 installer/serve.py` · Windows `py -3 installer/serve.py` · [Chrome / Edge](http://127.0.0.1:8765/)

用一块 ESP32 连接 Mahlkönig GbS 磨豆机和 La Marzocco Linea Mini R。磨粉后同步目标重量，萃取时看流速和曲线，出杯后确认磨豆机是否收到结果。日常使用无需电脑常开，云端功能仍需联网。

[![CI · main](https://github.com/zpmdd/gbs-anywhere-esp32/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/zpmdd/gbs-anywhere-esp32/actions/workflows/ci.yml) [![AGPL-3.0-or-later](https://img.shields.io/badge/license-AGPL--3.0--or--later-456487)](LICENSE) [![Experimental](https://img.shields.io/badge/status-experimental-c58039)](docs/PROGRESS.md)

<picture>
  <source media="(max-width: 640px)" srcset="docs/images/project-cover-mobile.png">
  <img src="docs/images/project-cover.png" width="100%" alt="LamaBuddy 主页和 Mini R 实时流速表">
</picture>

[**下载 USB 安装包**](https://github.com/zpmdd/gbs-anywhere-esp32/archive/refs/heads/manes/web-installer.zip) · [安装指南](docs/WEB_INSTALLER.md) · [界面图册](docs/GALLERY.md) · [兼容性](docs/COMPATIBILITY.md) · [更新记录](CHANGELOG.md)

## 从磨粉到出杯

| 同步配方目标 | 实时流速 g/s | 磨豆机回执 |
| :---: | :---: | :---: |
| ![同步配方目标](docs/images/amoled-link.png) | ![实时流速 g/s](docs/images/s31-shot-running.png) | ![磨豆机回执](docs/images/amoled-result.png) |

*图中为原生模拟器的独立示例，各帧使用不同的演示数据。*

1. **磨粉**　联动配方后在咖啡机上核对目标重量。若蓝牙未连接、萃取订阅中或订阅失败，主页会直接显示提示。
2. **萃取**　Mini R 通过蓝牙发送时间。联名秤连在咖啡机上时，机器还能发送实时重量。仪表盘用重量变化估算流速，曲线标出目标重量和时间。停水仍由咖啡机控制。
3. **出杯**　关阀时冻结计时，待机器上报稳定重量后显示最终值。磨豆机的回执和磨盘间距变化单独显示。

[读懂曲线与订阅异常](docs/LIVE_SHOTS.md) · [S31 实测记录](docs/MOSAICO.md#mini-r-shot-observation)

## 选择设备和固件

| 集成设备 | 分辨率 | 源码分支 | 固件配置 |
| --- | --- | --- | --- |
| [ESP32-S3 N8R8](docs/DEVICE_PROFILES.md) | — | [`main`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/main) | `headless` |
| [Waveshare LCD 1.69](docs/INTEGRATED.md) | 240 × 280 | [`manes/lcd-169`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/lcd-169) | `touchscreen` |
| [Waveshare AMOLED 1.75](docs/AMOLED175.md) | 466 × 466 | [`manes/amoled-175`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/amoled-175) | `amoled175` |
| [Waveshare AMOLED 2.16](docs/AMOLED216.md) | 480 × 480 | [`manes/amoled-216`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/amoled-216) | `amoled216` |
| [Waveshare LCD 4B](docs/LCD4B.md) | 480 × 480 | [`main`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/main) | `lcd4b` |
| [ESP-Mosaico S31](docs/MOSAICO.md) | 480 × 480 | [`manes/s31`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/s31) | `mosaico` |

**先核对板上型号。** USB 无法区分不同的 S3 屏幕。1.75 圆屏待实机验收，4B 仍有开机黑屏反馈。无屏版通过局域网认证接口查看萃取事件。全屏流速表目前仅有 S31 前序版本的真实出杯记录。

## 通过 USB 安装

1. 完整解压安装包并安装 Python 3.9 或更高版本。Windows 双击 `start-installer.cmd`，macOS 双击 `start-installer.command`，Linux 运行 `python3 installer/serve.py`。
2. 用电脑上的 Chrome 或 Edge 打开[本地向导](http://127.0.0.1:8765/)。先备份，只连接一块板，选准型号。安装后正常重启并重新连接，核对运行版本。
3. 按向导配置 Wi-Fi、账号、咖啡机和可选配件。配对前关闭其他 GbS 客户端。秤保持与咖啡机配对，用正常制作的一杯咖啡验证，避免带秤空放影响学习。

USB 向导和设备屏幕使用简体中文。独立轻量版网页支持八种语言。请在可信局域网内使用，妥善保存备份。

## 开发与验证

S3 使用 ESP-IDF **5.5.4**，S31 使用[指定的 6.2 预览版](docs/MOSAICO.md#hardware-and-toolchain)。在目标分支根目录运行 `sh tools/build-device.sh`。4B 需在 `main` 运行 `sh firmware/integrated/tools/build-integrated.sh lcd4b`。根目录直接运行 `idf.py build` 会生成独立轻量版。

[构建配置](docs/DEVICE_PROFILES.md) · [配置与 OTA](docs/INTEGRATED.md) · [安装器源码](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/web-installer) · [验证进度](docs/PROGRESS.md) · [参与开发](CONTRIBUTING.md)

[独立轻量版](docs/COMPANION.md) · [外接 Hub](docs/TOUCHSCREEN.md) · [桌面端方案](https://github.com/zpmdd/gbs-anywhere/blob/codex/desktop-recipe-follow/RECIPE-FOLLOW.md)

固件仍在实验阶段。实机记录主要来自 E65W GbS 和 Linea Mini R。其他机型、长期无人值守及生产级安全能力尚未验证。

## 致谢与许可

本项目用 C 和 ESP-IDF 独立实现，参考了 [Skamba/gbs-anywhere](https://github.com/Skamba/gbs-anywhere)。感谢 Skamba、erikp152 和其他贡献者的协议工作。本项目与 Mahlkönig、Hemro、La Marzocco 和 Waveshare 无官方关联。

[AGPL-3.0-or-later](LICENSE) · [NOTICE](NOTICE) · [Upstream](docs/UPSTREAM.md) · LVGL · Noto Sans CJK · Inter · Tabler Icons
