# Weather Station — Sedgefield Wind (ESP32-C6)

Wind and rain station dashboard for **paraglider pilots** at the **Cloud 9 launch, Sedgefield** (Western Cape, South Africa),
running on an **ESP32-C6** board. It reads an **Argent Data Systems WR-01** wind/rain interface and serves a
mobile-friendly dashboard from the station's own Wi-Fi hotspot, so it works on site with no internet.

![Dashboard](docs/screenshot-dashboard.png)

## Easiest install (3 steps)

1. **Plug the ESP32-C6 into your PC** with a USB data cable.
2. **Run one line.** Windows (PowerShell):

   ```powershell
   irm https://raw.githubusercontent.com/jarrodcorns/weather-station-esp32c6/main/install/flash.ps1 | iex
   ```

   Linux / macOS (Terminal):

   ```bash
   curl -fsSL https://raw.githubusercontent.com/jarrodcorns/weather-station-esp32c6/main/install/flash.sh | bash
   ```

   It downloads the latest release, checks the SHA-256 sums, gets esptool (the standalone build, no Python needed),
   finds the USB port, erases the board, flashes and verifies. Or double-click **`flash-windows.bat`** from the
   [latest release](https://github.com/jarrodcorns/weather-station-esp32c6/releases/latest).
3. **Join the hotspot `Sedgefield-Wind`** (password **`changeme123`**) and open **http://192.168.4.1**.
   Sign in as admin with **`changeme123`** and change both passwords in Settings straight away.

**Update a running station** (keeps settings and history), with a chosen port:

```powershell
& ([scriptblock]::Create((irm https://raw.githubusercontent.com/jarrodcorns/weather-station-esp32c6/main/install/flash.ps1))) -Port COM7 -Update
```

```bash
curl -fsSL https://raw.githubusercontent.com/jarrodcorns/weather-station-esp32c6/main/install/flash.sh | bash -s -- --update
```

Other options: `-DryRun` / `--dry-run` (everything except writing), `-Yes`, `-Tag v1.3.0`, `-Baud 115200`.
You can also update over Wi-Fi: dashboard → *Maintenance → Firmware update* → `firmware-esp32c6.bin`.

## Wiring (WR-01 TTL port, 3.3 V)

| WR-01 terminal | ESP32-C6 pin | Note |
|---|---|---|
| **TX** (3.3 V TTL out) | **GPIO20** | WR-01 → ESP (UART1 RX) |
| **RX** (3.3 V TTL in, max 3.5 V) | **GPIO19** | ESP → WR-01 (UART1 TX) |
| **ALM** (open drain, optional) | **GPIO18** | internal pull-up |
| **GND** | **GND** | common ground required |
| **V+** (3.8–24 V) | **5V** pin, or a separate supply | see below |
| TXI, 3.3V, A/B, ANA | not connected | TXI swings to V+ and would damage the ESP |

**Power warning:** if the WR-01 has its own 12 V or 19 V supply, that supply goes **only to WR-01 V+**.
Never connect it to the board's 5V / VIN pin or any GPIO; share only GND.

Tested-for boards: ESP32-C6-DevKitC-1, ESP32-C6 SuperMini (4 MB flash or more). Pins are set in [src/pins.h](src/pins.h) (they avoid the strapping, USB, flash and
UART0 pins). No status LED by default (set PIN_LED in pins.h, e.g. 15 on the SuperMini). The BOOT button (GPIO9) held for 6 s while running restores the default hotspot and admin password.

## What runs on the ESP32-C6

Same dashboard and API as the ESP8266 edition: own hotspot with captive portal, phone-hotspot / home Wi-Fi client,
live data over Server-Sent Events, history on flash (14 days of minute records + 2 years hourly), CSV export,
forecast, flyability, alerts, admin sign-in with lockout, push notifications (ntfy / Telegram), web firmware
update (OTA, A/B slots) and ArduinoOTA.

Not on the ESP32-C6 build: the optional 4G/GSM modem (ESP8266 only for now). Flash layout (4 MB):
bootloader 0x0, partitions 0x8000, NVS settings 0x9000, OTA data 0xe000, app slots 0x10000 and 0x1B0000
(1.625 MB each), LittleFS history 0x350000 (704 KB).

> Built and compiled for the ESP32-C6, but **not yet tested on real ESP32-C6 hardware**. Please report problems.

## Release files

| File | Use |
|---|---|
| `full-flash-fresh-install-esp32c6-4MB.bin` | whole flash at **0x0**, for new boards (erases settings + history) |
| `firmware-esp32c6.bin` | firmware only: OTA upload, or USB at **0x10000** together with `boot_app0.bin` at **0xe000** (keeps settings + history) |
| `boot_app0.bin` | OTA-data reset so the board boots slot 0 after a USB update |
| `manifest-esp32c6.json` | ESP Web Tools manifest |
| `flash-windows.bat`, `flash-windows.ps1`, `flash.sh` | the one-line installers above |
| `SHA256SUMS.txt` | checksums |
| `weather-station-install-guide-v2.pdf` | the full install guide (all boards) |

Manual esptool commands (port COM7 as an example):

```
esptool --chip esp32c6 --port COM7 erase-flash
esptool --chip esp32c6 --port COM7 --baud 460800 write-flash 0x0 full-flash-fresh-install-esp32c6-4MB.bin
esptool --chip esp32c6 --port COM7 --baud 460800 write-flash 0xe000 boot_app0.bin 0x10000 firmware-esp32c6.bin   # update
```

## Other boards

| Board | Repository |
|---|---|
| ESP8266 (NodeMCU) | [jarrodcorns/weather-station](https://github.com/jarrodcorns/weather-station) |
| ESP32-C3 | [jarrodcorns/weather-station-esp32c3](https://github.com/jarrodcorns/weather-station-esp32c3) |
| ESP32-C6 | [jarrodcorns/weather-station-esp32c6](https://github.com/jarrodcorns/weather-station-esp32c6) |
| Raspberry Pi | [jarrodcorns/weather-station-rpi](https://github.com/jarrodcorns/weather-station-rpi) |

All ESP repositories carry the same shared source; only the default build differs.

## Build from source

```
pip install platformio
pio run -e esp32c6                                  # this board (default)
pio run -e esp32c3 | -e esp32c6 | -e nodemcu     # the same source builds every board
tools/package_esp32.sh esp32c6 release-assets       # firmware + merged full-flash image + manifest
```

`src/platform.h` is the thin platform layer (ESP8266 vs ESP32); `src/pins.h` holds the pins per board.
Optional pre-set Wi-Fi network: copy `src/default_sta.example.h` to `src/default_sta.h` (git-ignored).
The ESP32 builds use Arduino core 3.x via [pioarduino](https://github.com/pioarduino/platform-espressif32) 55.03.313 (Arduino core 3.3.13).

## Tests

```
g++ -std=c++17 -I src -I <ArduinoJson>/src -o /tmp/test_parse test/host/test_parse.cpp && /tmp/test_parse
g++ -std=c++17 -I src -o /tmp/test_rain test/host/test_rain.cpp && /tmp/test_rain
node test/host/test_web_caps.js
```

## License

[MIT](LICENSE)
