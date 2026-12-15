# Sedgefield Wind – ESP8266 + Argent Data WR-01 weather station

## Defaults (factory reset = hold FLASH/D3 for 6 s after boot)
| Item | Default |
|---|---|
| Hotspot SSID / password | `Sedgefield-Wind` / `changeme123` (WPA2, 8–63 chars, user-settable in Settings → Wi-Fi) |
| Dashboard on the station hotspot | http://192.168.4.1  or  http://weather.local |
| Dashboard on a phone hotspot / home Wi-Fi (when the station has joined it) | http://&lt;STA IP&gt;  or  http://weather.local |
| Admin password (settings, WR-01 console, OTA `/update` user `admin`) | `changeme123` |
| Phone hotspot / home Wi-Fi (STA) | off until you save credentials. Once saved, the own hotspot runs only while the phone hotspot is not connected (exclusive Wi-Fi, 1.2.4). |
| Captive pop-up | on · "Tell phones the hotspot is online" = off (phone-data mode) |

## Wiring (WR-01 Port 2, 3.3 V TTL, 115200 8N1)
| WR-01 | NodeMCU |
|---|---|
| TX | D5 (GPIO14) |
| RX | D6 (GPIO12) |
| ALM (optional) | D7 (GPIO13) |
| V+ | Vin (5 V from USB) |
| GND | GND |

## No internet on site – how it works
* Every font, icon, chart, CSS and JS file is baked into the firmware (gzipped PROGMEM) and also mirrored on LittleFS. System fonts only, no CDN. A firmware-only flash updates the UI without touching stored history.
* **Captive portal (own DNS, `src/captive.cpp`)** answers only the station name and the OS connectivity-check hosts
  (Android `generate_204`, Apple `hotspot-detect.html`, Windows `connecttest.txt`/`ncsi.txt`, Firefox, Linux).
  All other names get DNS REFUSED – no fake address, so nothing hangs.
  1. A phone that has not opened the dashboard gets a redirect → its sign-in window shows the dashboard.
  2. Once that phone has loaded the dashboard, its checks fail cleanly (phone-data mode): the phone marks the Wi-Fi
     "connected, no internet", **keeps it**, and routes internet over mobile data.
  3. Option *Tell phones the hotspot is online*: checks get the expected success replies instead – for phones without a SIM
     (no prompts at all, but no forecast over phone data either).
* **Forecast is fetched by the phone's browser**, not the ESP: `api.open-meteo.com` (CORS `*`), 4 s timeout, silent failure.
  Variables: wind 10 m / 80 m, gusts, direction, precipitation + probability, CAPE, low cloud, temperature/dew point
  (cloud base ≈ (T−Td)×125 m + site elevation). Cached in the phone's localStorage with its timestamp; label "via phone data"
  when live. The phone POSTs it to `/api/weather?t=` so pilots without signal see it ("shared by station · N min ago").
  Live page card **Forecast vs measured**: model 10 m/80 m/gust vs station 10-min means, bias %, direction Δ, CAPE, cloud base.
  The ESP also fetches the forecast itself (and NTP time) when it has internet via a phone hotspot / home Wi-Fi (STA) or GSM, and shares the cached forecast with phones on its own hotspot. Map tiles are not proxied (too heavy); phones without their own data still get the offline plot.
* Hourly forecast cards are labelled (wind, gust, direction, rain chance, temperature, 80 m wind, CAPE, cloud base) and are tappable. The detail view is plain language (onshore/cross/offshore, gust factor, cloud base in metres, CAPE in words, and a Flyable? verdict against the user's limits). The same tap-to-expand explanations apply to live metrics (gust factor, veer/back, flyability, rain). Keyboard: Enter/Space, Escape to close; one detail at a time.
* Map links are greyed out while no internet route is known.
* Station clock is set from the phone's browser on connect (POST `/api/time`) when there is no NTP/GSM time.
* Help page (menu → Help · phone & forecast) explains Android "stay connected" + mobile data, iPhone Wi-Fi Assist.

## 1.2.11 (live dashboard layout)

* Wind direction: N-up only. The N-up / Launch-up toggle and the bottom legend are gone.
* Wind speed: the instant / gust / trend row is gone, as are the 2-min avg, gust factor, direction, veer/back and direction-spread tiles. The card keeps "updated Ns ago" and three tiles: window average, gust and lull (labels follow the configured flyability window).
* Flyability: the reason line and the advisory paragraph are `data-admin` (same hide as the CSV button and Site menu). The summary includes the selected unit on the gust, e.g. "2.9 km/h from SSW, gust 5.7 km/h".
* Rainfall: Since reset and Last rain tiles are gone. The tip-bucket note is admin-only.
* Live wind chart: retitled "Live wind (last 10 min)", with a Y-axis label in the viewer's unit and an optional "Time" X-axis label. The Last 3 hours, Direction · last 3 hours, and live Wind rose widgets are gone (no extra history fetches for them). The History page rose is unchanged. `/api/history` stays — History, CSV and Forecast vs measured still use it.
* Forecast vs measured: tiles kept are Measured 2-min, Model 10 m, Model 80 m and Cloud base. The chart plots only measured average, model 10 m and model 80 m (measured/model gust lines are gone, which also removes the 145 km/h gust spike). A shaded Sedgefield flyable band of 15–35 km/h is converted to the viewer's unit and listed in the legend. Time labels skip overlaps (about every 2–3 hours on a 24 h window). The phone-data footnote is admin-only. A 99th-percentile index typo that could still stretch a y-axis to a lone spike is also fixed.
* Access URLs and the status pills under them (clock, baud/frames, hotspot, Wi-Fi, heap, uptime, "Connected to …") are in `#liveDiag` with `data-admin`, and are not filled unless signed in.
* History: the storage/zoom blurb is admin-only. The Points tile is gone; Mean wind is labelled Avg wind. The speed chart has the same 15–35 km/h flyable band (in the viewer unit) in the plot and the legend. Speed and direction charts pinch-zoom and one-finger-pan on mobile (vertical drags still scroll the page); desktop drag-select zoom is unchanged. Reset zoom stays visible and is disabled until zoomed. Direction dots are slightly larger; the legend is "Dot Colour = Wind Speed". Wind rose for range and Hour-of-day profile are gone (no unique API was dropped; `/api/history` stays).

## 1.2.10 (memory / web-server stability, found right after the first 1.2.9 flash)

* Board runs with only ~13 kB free heap once Wi-Fi is up (19.9 kB after boot): a crash with the forecast URL in the stack dump and a web server that answered only after 4-6 s. **Root cause is not proven** (the board was unplugged before it could be profiled); changes are the likely heap/stack pressure plus diagnostics to find the rest:
  * `[slow] <stage> took N ms` on serial for any loop stage > 250 ms, and `loopMaxMs` / `slowStage` / `slowCount` / `aota` in `/api/status` (worst of the last 5 min).
  * Web server is serviced first in the loop and twice per loop (before and after storage/net work).
  * ArduinoOTA starts 90 s after boot and only if >= 17 kB heap / 12 kB block are free (otherwise logged; use Maintenance → Firmware update).
  * Forecast fetch returns at once when a TLS client cannot fit (< 18 kB free); the 640-byte stack buffer for the URL is gone.
  * WR-01 edge buffer 6 kB → 4 kB.
  * cfgVer 3 records still load (missing keys = defaults) and are written as v4 on the next Save; nothing is migrated at boot.

## 1.2.9 fix: history gaps, junk wind values (found on the first test site)

* **Root cause of the near-empty History / "last 3 hours".** `staPoll()` called `setEpoch(time(nullptr), "ntp")` every 500 ms while Wi-Fi was connected. On the ESP8266 core `settimeofday()` stores whole seconds, so each call threw away the sub-second part and the wall clock stopped advancing (about 1 s lost per second). The minute index `epoch/60` therefore stayed on one minute for hours, and only a handful of minute records were written. Removed; `setEpoch()` also ignores differences of 2 s or less (`epochStepNeeded`).
* **Minute logging** (`MinuteTracker`): jitter back by a minute is ignored, a big clock jump drops the partial minute, garbled frames are skipped but the minute still closes. The record is sanitised again when written.
* **Plausibility caps** (`src/sample_logic.h`, same numbers in `web/app.js`): average > 120 km/h, gust > 150 km/h, gust > 4 x average + 30 km/h, or a frame-to-frame jump of more than 12 m/s that is not confirmed by the next frame, is dropped before it is shown, recorded or used by flyability and notifications.
* **Stored junk is not wiped**: on read, junk averages are dropped and junk gusts/lulls clamped (`storeStreamHistory`, the RAM ring warm-up and the dashboard `histRows`).
* **Flushing**: with several records per slot (e.g. 10 min) each finished slot is written immediately; otherwise the RAM queue is flushed at least every 5 minutes.
* **Reboot log**: `/boots.txt` (time + reset reason, kept small); the last 8 are in `/api/status` as `boots`.
* **Charts**: every y axis ignores the top 1 % (or one lone spike in a small set) and clips it to the top edge; Max gust tiles use cleaned data.
* Tests: `test/host/test_history_sim.cpp` (root cause + 4 h of mixed good/garbled frames), `test_gust.cpp`, `test/host/test_web_caps.js`.

## 1.2.9 notes (OTA upload, notifications, admin lockout)
* **This is the first build with the new OTA updater: flash it over USB once** (firmware only, keeps settings and history):
  `python -m esptool --chip esp8266 --port COM5 --baud 460800 write_flash 0x0 firmware-wifi.bin`.
  After that, Maintenance → Firmware update installs later builds over Wi-Fi.
* **OTA fit (4m2m layout unchanged):** the code area is 0x000000–0x1FFFFF (2 MB, max sketch 1 MB). A ~740 kB sketch leaves
  ~1.30 MB free OTA space, so any image up to ~1 MB fits. LittleFS (0x200000, ~2 MB, history) and EEPROM (0x3FB000,
  settings) are not touched by a firmware OTA. No layout change, no history migration needed.
* **Firmware update page** (Maintenance, admin only): shows the running version, free OTA space; after you pick a `.bin`
  it shows size, whether it fits, and the MD5 (computed in the browser). Upload has a progress bar; the station checks the
  ESP8266 image magic byte, the size and the MD5 before it switches, then restarts and the page reconnects. Uses the
  sign-in token (no password in the request). `/update` still accepts `curl -u admin:PASSWORD -F firmware=@file.bin
  "http://IP/update?md5=<md5>"`.
* **ArduinoOTA** on port 8266 (password = admin password), advertised over mDNS (`weather.local`), e.g.
  `pio run -e nodemcu -t upload --upload-port <station-ip>` with `upload_protocol = espota` and
  `upload_flags = --auth=PASSWORD`. Not serviced while sign-in is locked.
* **Notifications** (Settings → Notifications, admin only): ntfy (topic + server URL, HTTPS via BearSSL, or plain
  http:// for a local ntfy server with far less heap) and optional Telegram. Triggers, each with its own threshold:
  admin sign-in (success, wrong password, lockout); gust over X km/h; flyability verdict at set HH:MM times (needs the
  clock); steady wind (window average within min–max AND mean direction in a sector, wrap-through-north safe, over a
  10–20 min window, with speed std-dev and gust − lull spread under limits). Gust and steady-wind alerts repeat at most
  once per cooldown (default 120 min). "Send test notification" reports the server's answer. Messages queue in RAM
  (4 max, sent from the main loop, 2 s apart); a TLS send needs ~14 kB free heap and is skipped and retried if it
  is not there. Settings are in EEPROM (cfgVer 4; EEPROM record capacity 1 kB → 2 kB). v1/v2/v3 records load unchanged
  and get notification defaults (off).
* **Public vs admin (added before first flash):** when not signed in, the public menu is Live, History, Local weather, plus Admin sign in. The Site page (side menu, mobile tab bar, kebab "Site / coordinates", and deep links to `#site`) and the History "⬇ CSV" button are hidden. A visitor who opens `#site` is sent to Live and shown the sign-in prompt. Server-side, `/api/history.csv` and `/api/history?download=1` (full-resolution / attachment exports) require the session token or admin password. `/api/live` and the public history chart JSON (`/api/history` without `download=1`, capped) stay public. The public `/api/config` subset still includes coordinates so the live map keeps working; the dedicated Site page is admin-only.

* **Admin lockout:** 5 wrong admin passwords on any path (sign-in pop-up, X-Auth/password API calls, /update basic auth,
  ArduinoOTA) lock password sign-in for 30 minutes, even with the right password (server side, RAM; a reboot clears it).
  The pop-up shows attempts left and a countdown. Expired session tokens are not counted as guesses. Sessions that were
  already signed in keep working. Fires the admin notification.

## 1.2.8 notes (admin sign-in modal, hidden admin pages)
* **Password prompt on Save.** The admin password field is no longer at the top of Settings or Maintenance. Pressing Save, changing Wi-Fi, or any other admin action opens a mobile-friendly sign-in modal if you are not already signed in (autofocus, Enter submits, show/hide, inline error, Cancel keeps your edits).
* **Admin pages are hidden** until you sign in: Wiring, GSM setup, Help · phone, Settings, Download data, System status, Maintenance, About — including the side menu, the phone tab-bar Setup item, the header menu, and hash routes (a deep link prompts sign-in, or Cancel returns you to Live). Live, History, Local weather and Site stay public. A small **Admin sign in** (lock) control sits at the bottom of the menu; after a successful sign-in it becomes **Signed in · Sign out**.
* **Session token, not the password in the browser.** `POST /api/login` issues a random 16-hex-character token kept in RAM on the station, valid for 30 minutes of idle time (up to 3 sessions). The dashboard stores that token in `sessionStorage`. `/api/session` and `/api/logout` are provided. After 30 minutes idle, or on Sign out, admin pages lock again.
* **Server-side protection.** Write and admin endpoints require the token or the admin password: config POST, Wi-Fi sta/mode/forget, restart, clear, WR-01 console, forced time set, settings backup, `/api/status`, `/api/storage`, `/api/wifi/scan`, and `/firmware/*`. Unauthenticated `GET /api/config` returns only the public dashboard fields (no Wi-Fi or upload secrets). Live, history, forecast and automatic clock sync stay public. OTA at `/update` still uses HTTP basic auth (`admin` + the admin password) and is unchanged. The offline viewer is unchanged.
* No EEPROM/`cfgVer` change; settings and history survive a firmware-only flash.

## 1.2.7 notes (20-minute flyability window, consistent verdict)
* **Flyability average** is now a setting (Settings → Station → Flyability average): 5 / 10 / 15 / 20 / 30 minutes, default **20**. The verdict, the live 20-min tiles, alerts that use the window average/gust, and the tappable breakdown all use the same numbers: vector-mean direction, mean speed, max gust and min lull over that window (current partial minute included). Stored in EEPROM as `flyAvgMin` (`cfgVer` 3). A 1.2.6 record without the field still loads and defaults to 20; other settings are unchanged.
* The station no longer prefers the WR-01's own 10-minute registers for the verdict. Those could disagree with the minute ring (a bad frame was seen reporting a 38 km/h "10-min gust" in 1 km/h air). Implausible gusts (over 40 m/s, or a spike far above every period average in the same report) are dropped so they never enter the live view or the window.
* The Flyability card has one header, one verdict line, one tappable breakdown and one advisory. The open breakdown refreshes with live updates so it cannot go stale against the top box. Firmware and the client use the same gust thresholds (`>` max gust = NO-GO, `>` 85% of the limit = marginal).
* Flyability-related help text follows the chosen window. Rain 10-minute rate and the history log interval are unchanged.

## 1.2.6 notes (rain integrator, live tip flash)
* **Today vs the WR-01 totals.** *Today* is counted on the station (deltas of the WR-01 `rain_total`). *Last hour*, *24 h* and *Since reset* are the WR-01's own figures. A single garbage or partial frame that reported a large total (for example 24.4 mm), followed by the real 0.3 mm, used to be accepted (the cap was 200 mm) and then treated as a counter reset that added the new total as well — so *Today* (and 7 / 30 day history, if that minute was flushed) could sit far above *Since reset*. The integrator now ignores a jump until two frames agree, caps a per-frame delta at 10 bucket tips, and on an apparent WR-01 reset only adds the new total if it is a small number of tips. *Today* is rebuilt from today's minute records at boot (impossible minutes of more than 15 mm are skipped), so a persisted 24.4 heals on a firmware-only flash + reboot.
* **To clear *Today* by hand** (without waiting for the reboot recompute): Maintenance → Clear / reset data → *Rain totals only (today / 7 d / 30 d)*, type DELETE. That zeroes the running *Today* counter. 7 / 30 day figures are sums of stored hourly history, so if the 24.4 already landed in an hourly record they will still include it (they were 24.9 on the test). Wind history is kept. Tick "Also reset the WR-01 rain counter" only if you also want the sensor's *Since reset* to go back to zero.
* **Live movement.** Rain tiles already arrived over SSE (~1 Hz, same payload as `/api/live`). They only change when the bucket tips (0.2794 mm by default) — between tips the numbers staying still is normal. Each accepted tip now flashes the tiles, *Tips today* counts them, *Last rain* can show *just now* / seconds, and *Rate* eases down over 10 minutes after the last tip instead of sitting at 1.6 mm/h until the window rolls off. A short note under the card and the tap-to-explain help say this.

## 1.2.5 notes (collapsible Settings)
* Every section on Settings (Site, Orientation, Theme colour, Wi-Fi, and the rest) is a collapsible card. Tap or click the header — or press Enter / Space when it is focused — to fold or unfold it. A chevron rotates and the body height animates (honours reduced-motion). The open/closed state is remembered in this browser (`localStorage`). First visit: the first card (Site) is open and the others are collapsed. Deep links such as `#settings/wifiCard` (from the menu or the live Flyability “limits” link) open that card and scroll to it. Expand all / Collapse all sit in the page header. The same treatment is on Maintenance.
* Firmware-only flash: the dashboard is embedded, so this UI update does not rewrite LittleFS or touch EEPROM.

## 1.2.4 notes (exclusive Wi-Fi, drop log, batched history writes, capacity)
* **Exclusive Wi-Fi.** With a phone hotspot saved (modes *Auto* and *Phone hotspot only*, which now behave the same) the station joins the phone hotspot first. The own hotspot is **off** while the link has an IP: it is stopped ~3 s after the IP arrives (so the HTTP reply finishes), and mDNS is told. If the phone hotspot is lost for more than ~20 s (debounce, so a brief blip does not flap the radios) the own hotspot comes back on the saved channel and the dashboard says *Own hotspot on, looking for <SSID>*. While it is up the station retries the phone hotspot only every ~45 s (120 s if a phone is on the own hotspot) because every retry makes the ESP8266 scan other channels and kicks clients off its AP; SDK auto-reconnect is off while the AP is up and on when the AP is off. When connected the dashboard says *Connected to <SSID>, own hotspot off*. *Station hotspot only* = own hotspot only, never joins. With no phone hotspot saved the own hotspot is always on. FLASH held 6 s still restores factory defaults (own hotspot, default phone hotspot preset).
* **Drop investigation.** TX power is set explicitly to 20.5 dBm; a 64-byte UDP DNS probe goes to the gateway every 25 s so the phone hotspot always sees traffic from the station (idle-client timeout) and a silent gateway is detected; the last 10 STA disconnects (time, reason code, RSSI, how long the link had been up) are kept in RAM and shown in System status (*Wi-Fi drop log*); the last reset reason (plus exception/watchdog detail when applicable) is shown under Device. Most likely causes of drops: (1) running AP+STA together (the AP forces channel hopping and the STA competes with it) – fixed by exclusive mode; (2) weak signal to the phone (about −70 dBm or worse gives beacon timeouts, code 200); (3) the per-minute LittleFS rewrite and the blocking TLS forecast fetch stalling the loop for 1–3 s; (4) phone hotspot idle/DHCP behaviour (phones power-save their hotspot).
* **History writes are batched.** A single record in the middle of `/m.bin` makes LittleFS rewrite every block after it (~20 of 40 × 8 kB blocks on average), once a minute: ~28 800 block erases a day and a 1–2 s stall. Minute records now collect in RAM and are written together every ~10 min (or earlier if 10 are waiting, or before a restart / OTA upload): ~2 900 block erases a day, 10× less wear. A power cut loses at most the last ~10 min of minute records (they were up to 1 min before); the hour that was in progress at a reboot is rebuilt from the minute records on flash, so the hourly archive no longer gets a short partial-hour value. The charts include the not-yet-written records.
* **Capacity.** One record = 16 bytes. `/m.bin` = 20 160 slots (322 560 B): 14 days at 1 min, 70 days at 5 min, 140 days at 10 min. `/h.bin` = 17 544 slots (280 704 B) = 731 days of hourly records. Both are fixed-size rings that are pre-allocated, so the LittleFS percentage does not creep up as history accumulates; when a ring is full the oldest record is overwritten. Settings show the oldest record's date and when the minute ring first fills.
* The offline viewer (`viewer.htm`, 96 % page width) is embedded in the firmware, so a firmware-only flash updates it.

## 1.2.3 notes (softer dark theme, themed scrollbars)
* Dark mode is a softer slate/charcoal (`#1e2636` page, `#252e3f`–`#2a3446` cards) instead of near-black navy. Borders are a step lighter; body and muted text still meet WCAG AA on those surfaces. Accent colours and the HUD grid are unchanged in role (the grid stays subtle). Chart/canvas colours follow the same tokens.
* Scrollbars (page, side nav, tables, dropdowns, bottom sheets) are 8px, with a track that matches the background and a muted thumb that brightens on hover, via `::-webkit-scrollbar` and `scrollbar-color` / `scrollbar-width` (Firefox). `color-scheme` is set to `dark` or `light` on `:root` so native form controls match. Light theme has a matching light-grey scrollbar. The offline viewer uses the same CSS.

## 1.2.2 notes (Wi-Fi mode, fewer drops)
* **Wi-Fi mode** (Settings → Wi-Fi, and the header menu): Both (station hotspot + phone hotspot), Station hotspot only (AP), or Phone hotspot only (STA). Stored in EEPROM (`cfgVer` 2). A 1.2.1 record without `wifiMode` still loads and defaults to Both. Applied without a reboot; a confirm dialog shows the URL to use afterwards (`http://192.168.4.1` vs the STA IP / `http://weather.local`), because the current connection may drop.
* **Safety fallback (STA-only):** if the phone hotspot is not joined within 2 minutes of boot or of a drop, the station hotspot is turned back on, a banner explains why, and STA keeps retrying. After 5 minutes of a stable STA link the station hotspot is turned off again. The FLASH-button factory reset restores Both mode.
* **Fewer drops and fewer browser timeout pages:** Wi-Fi modem sleep is disabled (`WIFI_NONE_SLEEP`); auto-reconnect is on, and `WiFi.begin()` is not called while already joined; scans are not started during a handshake; the blocking TLS forecast fetch is deferred while a live viewer is connected (and at least skipped in the first minute); captive-portal DNS and HTTP redirects only apply to clients on `192.168.4.x`, never to the phone-hotspot side; SSE sockets are handed off to the server with keepalives; the dashboard shows a **reconnecting…** pill and never does a full-page navigation for API/downloads (those open in a new tab). Disconnect reason codes (e.g. 2 / 15 / 200 / 201) are logged on the serial console and shown under System status, together with the current mode, STA RSSI and reconnect count.

## 1.2.1 notes (memory fix, live push, history interval)
* **Fixed boot-loop (out of memory) in 1.2.0.** Causes: the WR-01 serial driver's default edge buffer (20 KB of heap), a permanently allocated TLS client stack (6 KB), and a 4 KB settings buffer. Free heap after boot is now printed as `[heap] ...` lines on the serial console (115200 baud).
* **Live view** is pushed to the phone over Server-Sent Events (`/api/stream`, max 3 viewers; the page falls back to polling `/api/live` automatically). The WR-01 sends one report per second, which is the fastest its serial output can go (holding register 19 is in whole seconds); the dial glides between readings.
* **History to flash** is one aggregated record per interval (default 1 min; Settings → Station → History log interval: 1 / 5 / 10 min). Each record is 16 bytes: average speed, max gust, min lull, vector-average direction, direction spread, rain. The ~1 s readings stay in RAM only (live trace). The ring file holds 20 160 records = 14 days at 1 min, 70 days at 5 min, 140 days at 10 min; older hourly records (2 years) are unchanged. Changing the interval takes effect after a restart; records written with a different interval are not shown in the chart until overwritten.

## Flashing on Windows (keep your settings and history)

**From 1.2.0 onward, flash firmware only.** The dashboard is embedded in the firmware, and settings live in an EEPROM flash sector that a LittleFS rewrite does not touch. History (rings) still lives on LittleFS, so rewriting `littlefs.bin` wipes history.

Recommended — firmware only (preserves history **and** settings):

```
python -m esptool --chip esp8266 --port COM5 --baud 460800 write_flash 0x0 firmware-wifi.bin
```

GSM build: use `firmware-gsm.bin` instead of `firmware-wifi.bin`. PlatformIO: `pio run -e nodemcu -t upload` (do **not** run `uploadfs` for a normal update). OTA (1.2.9+): Maintenance → Firmware update, or `curl -u admin:PASSWORD -F firmware=@firmware-wifi.bin http://IP/update` — upload the firmware image, not the filesystem.

First boot of 1.2.x migrates `/config.json` (from the current LittleFS) into EEPROM. After that, EEPROM is the source of truth. Credentials saved with **Connect** or **Save only (connect when in range)** survive reboots and power loss.

### What not to do
Do **not** flash firmware and `littlefs.bin` in one command unless you are happy to lose history:

```
# WIPES HISTORY. Settings survive only if 1.2.x has already booted once (EEPROM already written).
python -m esptool --chip esp8266 --port COM5 --baud 460800 write_flash 0x0 firmware-wifi.bin 0x200000 littlefs.bin
```

If you flash both images in one go *before* 1.2.0 has ever booted, `/config.json` is gone before it can be migrated, and settings are lost too (you would have to re-enter them). `littlefs.bin` is still in `release/` for a factory-fresh board with no history to keep.

Factory reset (hold FLASH 6 s after boot) still clears the hotspot / admin / STA credentials and is otherwise unchanged.

## Phone hotspot / exclusive Wi-Fi
Since 1.2.4 the own hotspot (default `Sedgefield-Wind`) and the phone-hotspot link are never on together (see 1.2.4 notes). In Settings → Wi-Fi you can scan for 2.4 GHz networks or type an SSID by hand (including a hidden network, or one that is not in range yet).

* **Connect** — save the SSID and password and associate immediately (no reboot).
* **Save only (connect when in range)** — persist the credentials in EEPROM even if the network is not around. Status shows `Saved · waiting for <SSID>`. Background retries run every ~45 s while the own hotspot is up (120 s while phones are on it) and never restart the AP. Use this to pre-configure a phone hotspot at home before taking the station to the site.
* Status shows IP, RSSI, gateway, and whether internet is reachable. Wrong password is reported and is not retried until you press Connect again. *Forget* clears the saved network. Open networks may have an empty password.
* ESP8266 warning: the AP channel follows the STA channel, so phones on the station hotspot are dropped when it joins the other network — which is now deliberate: the own hotspot switches off ~3 s after the station gets an IP.
* No NAPT/NAT: phones on the station hotspot do not get internet through the phone-hotspot uplink. The ESP itself uses that uplink for forecast and NTP, and shares the cached forecast. Map tiles stay client-side.

## Tests

* `test/host/test_parse.cpp` – WR-01 CSV/JSON/Modbus parser unit tests (g++).
* `test/host/test_rain.cpp` – rain-total integrator (spikes, resets, rate decay).
* `test/host/test_gust.cpp` – implausible-gust rejection used by flyability and WR-01 sanitise.
* `test/host/test_notify.cpp` – wind sector wrap-around, HH:MM parsing / due times, steady-wind rule, cooldown, 5-try / 30-min lockout (incl. millis rollover).
