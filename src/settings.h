#pragma once
#include <Arduino.h>

struct Settings {
  // Site (defaults: Cloud 9 / Sedgeview launch, Sedgefield, Western Cape)
  String siteName = "Sedgefield - Cloud 9";
  double lat = -34.0060, lon = 22.7939;  // paraglidingearth.com / flyornot.app launch coords
  int elevation = 138;                    // m ASL (takeoff)
  int launchHeading = 245;                // deg true the launch faces (paraglidingearth: "orientation 245")
  float vaneOffset = 0;                   // deg true that the vane's "N" mark points to (added to readings)
  float declination = -29.2;              // deg (WMM2025 @ Sedgefield Dec-2026, west negative)
  int tzOffsetMin = 120;                  // SAST = UTC+2
  String units = "kmh";                   // kmh | kts | ms | mph
  String accent = "cyan";                 // dashboard accent id or #hex (optional, also in localStorage)
  // History logging to flash: 1 (default), 5 or 10 minutes per stored record (live view is always ~1 s, RAM only)
  int logIntervalMin = 1;
  // Flyability limits (km/h, deg true). Advisory only!
  float flyMin = 12, flyMax = 30, flyGustMax = 35, flyGustSpread = 12;
  int flyAvgMin = 20;                 // 5, 10, 15, 20 or 30; default 20 (v1.2.7). Missing in old EEPROM => 20
  int dirMin = 113, dirMax = 247;         // flyornot.app wind window SE-SW
  // Calibration (applied on the ESP to everything the WR-01 reports)
  float speedFactor = 1.0;                // multiply wind speeds (anemometer correction)
  float rainPerTip = 0.2794;              // mm per bucket tip; WR-01 default 0.2794 mm (manual p.2)
  // Alerts (on-screen banner on every connected phone)
  bool alertOn = true;
  float alertWind = 30, alertGust = 38, alertRain = 2;  // km/h, km/h, mm/h
  // Wi-Fi
  String apSsid = "Sedgefield-Wind";
  String apPass = "changeme123";          // default hotspot password (>= 8 chars, or empty for open AP). Change it in Settings.            // >= 8 chars, or empty for open AP
  int apChannel = 6;
  String hostname = "weather";            // http://weather.local
  bool captive = true;
  bool probeOnline = false;               // false = phones keep "no internet" Wi-Fi + use mobile data
  String staSsid = "", staPass = "";
  String wifiMode = "both";            // both | ap | sta  (default both; missing in old EEPROM => both)
  String adminPass = "changeme123";         // protects settings, WR-01 console, /update. Change it after first boot.         // protects settings, WR-01 console, /update
  // WR-01 link
  String wrMode = "auto";                 // auto (JSON/CSV) | modbus
  uint32_t wrBaud = 115200;               // manual p.4: TTL default 115200 8N1
  bool wrAutoBaud = true;
  int mbAddr = 1;                         // manual p.4: default slave address 1
  // Internet services (via STA Wi-Fi or GSM)
  bool wxEnabled = true;                  // Open-Meteo forecast
  int wxIntervalMin = 30;
  bool upEnabled = false;
  String upUrl = "";                      // template, see docs/README
  int upIntervalSec = 300;
  // GSM (only used in the nodemcu_gsm build)
  bool gsmEnabled = true;
  String apn = "internet", apnUser = "", apnPass = "", simPin = "";
  uint32_t gsmBaud = 38400;
  // Push notifications (v1.2.9, cfgVer 4). Missing in older EEPROM records => these defaults.
  bool nOn = false;                       // master switch
  String ntfyUrl = "https://ntfy.sh";     // ntfy server (http:// also works and needs far less heap)
  String ntfyTopic = "";                  // empty = ntfy off
  String tgToken = "", tgChat = "";       // Telegram bot (optional second channel)
  bool nAdmin = true, nGust = false, nFly = false, nWind = false;
  float nGustKmh = 40;                    // gust alert threshold
  String nFlyTimes = "07:00";             // flyability verdict at these local times (HH:MM, comma separated)
  float nWindMin = 15, nWindMax = 28;     // wind alert: window average range, km/h
  int nDirFrom = 200, nDirTo = 250;       // wind alert: direction sector (deg true, wraps through N)
  int nWindWin = 15;                      // wind alert: sustained window, 10-20 min
  float nWindSd = 4, nWindSpread = 12;    // "constant": std-dev of 1-min means / gust-lull spread, km/h
  int nCoolMin = 120;                     // minimum minutes between repeats of gust / wind alerts

  void load();               // EEPROM first; migrate /config.json once if EEPROM is empty
  bool save();               // EEPROM is the source of truth; LittleFS /config.json is a best-effort mirror
  void toJson(String& out, bool includeSecrets, bool admin = true);
  // returns true if a reboot is required for some changes
  bool fromJson(const String& body, String& err);
  void resetNetwork();  // FLASH-button fallback: default SSID/passwords, Both mode, default STA
};

extern Settings cfg;
