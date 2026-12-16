<p align="center">
  <a href="README.md">English</a> · <a href="README.zh-CN.md">简体中文</a> · <a href="README.de.md">Deutsch</a>
</p>

# LamaBuddy · USB 安装器

**Installer-Zweig.** Das gesamte ZIP entpacken und den Assistenten im Stammverzeichnis starten. [USB](installer/README.md) · [Kopplung](docs/FRIEND_ONBOARDING.md) · [Hosting](docs/SITE_ACCESS.md)

运行 `python3 installer/serve.py` · Windows `py -3 installer/serve.py` · [Chrome / Edge](http://127.0.0.1:8765/)

Ein ESP32 verbindet die Mahlkönig GbS mit der La Marzocco Linea Mini R. Er übernimmt das Rezept, zeigt den Bezug und prüft die Rückmeldung der Mühle. Ein dauerhaft laufender Rechner entfällt. Die La Marzocco Cloud benötigt weiterhin Internet.

[![CI · main](https://github.com/zpmdd/gbs-anywhere-esp32/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/zpmdd/gbs-anywhere-esp32/actions/workflows/ci.yml) [![AGPL-3.0-or-later](https://img.shields.io/badge/license-AGPL--3.0--or--later-456487)](LICENSE) [![Experimental](https://img.shields.io/badge/status-experimental-c58039)](docs/PROGRESS.md)

<picture>
  <source media="(max-width: 640px)" srcset="docs/images/project-cover-mobile.png">
  <img src="docs/images/project-cover.png" width="100%" alt="LamaBuddy Startseite und Durchflussanzeige">
</picture>

[**USB-Installer herunterladen**](https://github.com/zpmdd/gbs-anywhere-esp32/archive/refs/heads/manes/web-installer.zip) · [Anleitung](docs/WEB_INSTALLER.md) · [Bildschirmansichten](docs/GALLERY.md) · [Kompatibilität](docs/COMPATIBILITY.md) · [Änderungen](CHANGELOG.md)

## Drei Schritte zum Espresso

| Rezeptziel | Durchfluss in g/s | Bestätigung der Mühle |
| :---: | :---: | :---: |
| ![Rezeptziel](docs/images/amoled-link.png) | ![Durchfluss in g/s](docs/images/s31-shot-running.png) | ![Bestätigung der Mühle](docs/images/amoled-result.png) |

*Native Simulatoransichten mit voneinander unabhängigen Beispieldaten.*

1. **Mahlen.** Nach dem Rezeptabgleich das Zielgewicht an der Maschine prüfen. Die Startseite meldet eine ausstehende oder fehlgeschlagene Bluetooth-Anmeldung.
2. **Beziehen.** Die Mini R sendet die Zeit und mit gekoppelter Waage auch das Gewicht über Bluetooth. Die Anzeige schätzt g/s und zeichnet das Gewicht über die Zeit auf. Gestrichelte Linien markieren die Ziele. Die Maschine steuert das Bezugsende.
3. **Ergebnis prüfen.** Beim Schließen des Ventils stoppt die Uhr. Das Endgewicht folgt später. Die Bestätigung der Mühle und eine mögliche Änderung des Mahlspalts erscheinen separat.

[Anzeige und Bluetooth prüfen](docs/LIVE_SHOTS.md) · [Praxistest mit S31](docs/MOSAICO.md#mini-r-shot-observation)

## Board auswählen

| Board | Auflösung | Quellzweig | Profil |
| --- | --- | --- | --- |
| [ESP32-S3 N8R8](docs/DEVICE_PROFILES.md) | — | [`main`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/main) | `headless` |
| [Waveshare LCD 1.69](docs/INTEGRATED.md) | 240 × 280 | [`manes/lcd-169`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/lcd-169) | `touchscreen` |
| [Waveshare AMOLED 1.75](docs/AMOLED175.md) | 466 × 466 | [`manes/amoled-175`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/amoled-175) | `amoled175` |
| [Waveshare AMOLED 2.16](docs/AMOLED216.md) | 480 × 480 | [`manes/amoled-216`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/amoled-216) | `amoled216` |
| [Waveshare LCD 4B](docs/LCD4B.md) | 480 × 480 | [`main`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/main) | `lcd4b` |
| [ESP-Mosaico S31](docs/MOSAICO.md) | 480 × 480 | [`manes/s31`](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/s31) | `mosaico` |

**Den Aufdruck auf dem Board prüfen.** USB erkennt die verschiedenen S3-Panels nicht. Der Test am runden 1,75-Zoll-Board steht aus. Beim 4B ist ein schwarzer Bildschirm gemeldet. Das Modell ohne Display bietet geschützte LAN-Diagnosen. Die Durchflussanzeige wurde bisher nur mit einer früheren S31-Version beim Bezug beobachtet.

## Installation per USB

1. Das gesamte ZIP entpacken und Python ab 3.9 installieren. Unter Windows `start-installer.cmd`, unter macOS `start-installer.command` starten. Unter Linux `python3 installer/serve.py` ausführen.
2. Den [lokalen Assistenten](http://127.0.0.1:8765/) in Chrome oder Edge am Rechner öffnen. Sicherung anlegen, ein Board anschließen und das passende Profil wählen. Nach dem Neustart erneut verbinden und die Version prüfen.
3. WLAN, Konto, Maschine und Zubehör einrichten. Vor dem Koppeln andere GbS-Clients beenden. Die Waage an der Maschine lassen und mit einem normalen Espresso testen.

Der USB-Assistent und die Geräteanzeigen verwenden vereinfachtes Chinesisch. Die separate Browseransicht unterstützt acht Sprachen. Ein vertrauenswürdiges Netz verwenden und Sicherungen schützen.

## Entwicklung und Tests

Für S3 ESP-IDF **5.5.4** verwenden, für S31 die [festgelegte Vorschau 6.2](docs/MOSAICO.md#hardware-and-toolchain). Im passenden Zweig `sh tools/build-device.sh` starten. Für 4B auf `main` gilt `sh firmware/integrated/tools/build-integrated.sh lcd4b`. Ein direktes `idf.py build` im Stammverzeichnis erstellt die schlanke Variante.

[Profile](docs/DEVICE_PROFILES.md) · [Einrichtung und OTA](docs/INTEGRATED.md) · [USB-Quellcode](https://github.com/zpmdd/gbs-anywhere-esp32/tree/manes/web-installer) · [Teststand](docs/PROGRESS.md) · [Mitwirken](CONTRIBUTING.md)

[Schlanke Variante](docs/COMPANION.md) · [Externer Hub](docs/TOUCHSCREEN.md) · [Desktop-Variante](https://github.com/zpmdd/gbs-anywhere/blob/codex/desktop-recipe-follow/RECIPE-FOLLOW.md)

Experimentelle Firmware. Praxisergebnisse liegen für E65W GbS und Linea Mini R vor. Andere Modelle, unbeaufsichtigter Dauerbetrieb und Sicherheit im Produktiveinsatz sind noch offen.

## Dank und Lizenz

Eigenständiges C-/ESP-IDF-Projekt auf Grundlage von [Skamba/gbs-anywhere](https://github.com/Skamba/gbs-anywhere) und der Protokollarbeit von Skamba, erikp152 und weiteren Mitwirkenden. Keine Verbindung zu Mahlkönig, Hemro, La Marzocco oder Waveshare.

[AGPL-3.0-or-later](LICENSE) · [NOTICE](NOTICE) · [Upstream](docs/UPSTREAM.md) · LVGL · Noto Sans CJK · Inter · Tabler Icons
