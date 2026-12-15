#include "settings.h"
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <EEPROM.h>
#if defined(ESP32)
#include "platform.h"
#include "pins.h"
#endif
#if __has_include("default_sta.h")
#include "default_sta.h"   // your own pre-set network (not in git)
#else
#include "default_sta.example.h"
#endif

Settings cfg;
static const char* CFG_PATH = "/config.json";

#define J_ALL(X) \
  X(siteName) X(lat) X(lon) X(elevation) X(launchHeading) X(vaneOffset) X(declination) X(tzOffsetMin) X(logIntervalMin) \
  X(units) X(accent) X(speedFactor) X(rainPerTip) X(alertOn) X(alertWind) X(alertGust) X(alertRain) X(flyMin) X(flyMax) X(flyGustMax) X(flyGustSpread) X(flyAvgMin) X(dirMin) X(dirMax) \
  X(apSsid) X(apChannel) X(hostname) X(captive) X(probeOnline) X(staSsid) X(wifiMode) X(wrMode) X(wrBaud) X(wrAutoBaud) X(mbAddr) \
  X(wxEnabled) X(wxIntervalMin) X(upEnabled) X(upUrl) X(upIntervalSec) X(gsmEnabled) X(apn) X(apnUser) X(gsmBaud) \
  X(nOn) X(ntfyUrl) X(ntfyTopic) X(tgChat) X(nAdmin) X(nGust) X(nFly) X(nWind) X(nGustKmh) X(nFlyTimes) \
  X(nWindMin) X(nWindMax) X(nDirFrom) X(nDirTo) X(nWindWin) X(nWindSd) X(nWindSpread) X(nCoolMin)
#define J_SECRET(X) X(apPass) X(staPass) X(adminPass) X(apnPass) X(simPin) X(tgToken)
// Fields a visitor needs for the public dashboard (live / history / forecast / site). No Wi-Fi secrets or admin-only link settings.
#define J_PUBLIC(X) \
  X(siteName) X(lat) X(lon) X(elevation) X(launchHeading) X(vaneOffset) X(declination) X(tzOffsetMin) \
  X(units) X(accent) X(speedFactor) X(rainPerTip) X(alertOn) X(alertWind) X(alertGust) X(alertRain) \
  X(flyMin) X(flyMax) X(flyGustMax) X(flyGustSpread) X(flyAvgMin) X(dirMin) X(dirMax) \
  X(wxEnabled) X(hostname)
// keys whose change needs a reboot
static const char* REBOOT_KEYS[] = {"apSsid", "apPass", "apChannel", "hostname", "captive",
                                    "wrMode", "gsmEnabled", "logIntervalMin", "apn", "apnUser", "apnPass", "simPin", "gsmBaud", "adminPass"};

template <typename T> static void rd(JsonDocument& d, const char* k, T& v) {
  if (!d[k].isNull()) v = d[k].as<T>();
}

// EEPROM lives in its own flash sector at the end of the chip (after LittleFS in
// the 4m2m layout, typically 0x3FB000). Flashing littlefs.bin at 0x200000 does
// not touch it, so Wi-Fi / site settings survive a filesystem rewrite.
// The EEPROM class keeps a RAM copy of the sector while it is "open", so we open it
// only for the few milliseconds of a read/write and always call EEPROM.end() after.
static const uint32_t EE_MAGIC = 0x31464357UL;  // "WCF1"
static const uint16_t EE_CAP = 2048;            // RAM held while open (freed by end()). 1.2.9: 1024 -> 2048 for notification settings; old records (<1016 B) read unchanged
static const uint16_t EE_HDR = 8;               // magic(4) len(2) crc(2)

static uint16_t crc16(const uint8_t* p, size_t n) {
  uint16_t c = 0xFFFF;
  while (n--) { c ^= *p++; for (int i = 0; i < 8; i++) c = (c & 1) ? (c >> 1) ^ 0xA001 : (c >> 1); }
  return c;
}

static void applyDoc(JsonDocument& d) {
#define X(n) rd(d, #n, cfg.n);
  J_ALL(X) J_SECRET(X)
#undef X
}

// Returns true if a valid record was found and applied. Logs exactly why not.
static bool readEeprom() {
  EEPROM.begin(EE_CAP);
  uint8_t* base = EEPROM.getDataPtr();
  uint32_t mag; uint16_t len, crc;
  memcpy(&mag, base, 4); memcpy(&len, base + 4, 2); memcpy(&crc, base + 6, 2);
  bool ok = false;
  if (mag != EE_MAGIC) {
    Serial.printf("[cfg] EEPROM: empty/other (magic %08x) - never written by 1.2.x\n", (unsigned)mag);
  } else if (len < 2 || len > EE_CAP - EE_HDR) {
    Serial.printf("[cfg] EEPROM: bad length %u\n", (unsigned)len);
  } else if (crc16(base + EE_HDR, len) != crc) {
    Serial.printf("[cfg] EEPROM: CRC mismatch (len %u)\n", (unsigned)len);
  } else {
    JsonDocument d;
    DeserializationError e = deserializeJson(d, (const char*)(base + EE_HDR), len);
    if (e) Serial.printf("[cfg] EEPROM: JSON error %s\n", e.c_str());
    else { applyDoc(d); ok = true;
      int ver = d["cfgVer"] | 1;
      Serial.printf("[cfg] EEPROM: loaded %u bytes (cfgVer %d)\n", (unsigned)len, ver); }
  }
  EEPROM.end();
  return ok;
}

static bool writeEeprom() {
  JsonDocument d;
#define X(n) d[#n] = cfg.n;
  J_ALL(X) J_SECRET(X)
#undef X
  d["cfgVer"] = 4;  // v1.2.9: notifications. v1/v2/v3 records still load; missing keys keep compiled defaults (notifications off)
  size_t need = measureJson(d);
  if (need > EE_CAP - EE_HDR) {
    // very long upload URL: keep Wi-Fi/site/security settings in EEPROM, URL only in /config.json
    d.remove("upUrl");
    need = measureJson(d);
    Serial.println("[cfg] EEPROM: upUrl too long, kept in /config.json only");
    if (need > EE_CAP - EE_HDR) {
      // cannot fit: invalidate the record so a stale one never shadows the newer /config.json
      Serial.printf("[cfg] EEPROM overflow %u - record invalidated, /config.json is the source\n", (unsigned)need);
      EEPROM.begin(EE_CAP);
      memset(EEPROM.getDataPtr(), 0xFF, 8);
      EEPROM.commit();
      EEPROM.end();
      return false;
    }
  }
  EEPROM.begin(EE_CAP);
  uint8_t* base = EEPROM.getDataPtr();
  serializeJson(d, (char*)(base + EE_HDR), EE_CAP - EE_HDR);
  uint16_t len = (uint16_t)need, crc = crc16(base + EE_HDR, len);
  uint32_t mag = EE_MAGIC;
  memcpy(base, &mag, 4); memcpy(base + 4, &len, 2); memcpy(base + 6, &crc, 2);
  bool ok = EEPROM.commit();
  EEPROM.end();
  Serial.printf("[cfg] EEPROM: wrote %u bytes (%s)\n", (unsigned)len, ok ? "ok" : "COMMIT FAILED");
  return ok;
}

// Reads the v1.1.0-style /config.json (never modifies or deletes it).
static bool readFile() {
  if (!LittleFS.exists(CFG_PATH)) { Serial.println("[cfg] /config.json: not present"); return false; }
  File f = LittleFS.open(CFG_PATH, "r");
  if (!f) { Serial.println("[cfg] /config.json: open failed"); return false; }
  size_t sz = f.size();
  JsonDocument d;
  DeserializationError e = deserializeJson(d, f);
  f.close();
  if (e) { Serial.printf("[cfg] /config.json: %u bytes, parse error %s\n", (unsigned)sz, e.c_str()); return false; }
  applyDoc(d);
  Serial.printf("[cfg] /config.json: %u bytes parsed OK\n", (unsigned)sz);
  return true;
}

static void writeFile() {
  JsonDocument d;
#define X(n) d[#n] = cfg.n;
  J_ALL(X) J_SECRET(X)
#undef X
  File f = LittleFS.open(CFG_PATH, "w");
  if (!f) return;
  serializeJson(d, f);
  f.close();
}

static void applyDefaultSta() {
  if (cfg.staSsid.length()) return;
  cfg.staSsid = DEFAULT_STA_SSID;
  cfg.staPass = DEFAULT_STA_PASS;
  Serial.printf("[cfg] no saved STA network -> pre-set hotspot '%s' (save-only, retried when in range)\n", cfg.staSsid.c_str());
}

static bool okFlyWin(int w) { return w == 5 || w == 10 || w == 15 || w == 20 || w == 30; }

static void clampNotify(Settings& c) {
  if (c.nWindWin < 10 || c.nWindWin > 20) c.nWindWin = 15;
  if (c.nCoolMin < 10 || c.nCoolMin > 1440) c.nCoolMin = 120;
  c.nDirFrom = ((c.nDirFrom % 360) + 360) % 360; c.nDirTo = ((c.nDirTo % 360) + 360) % 360;
  if (c.nGustKmh < 5 || c.nGustKmh > 200) c.nGustKmh = 40;
  if (c.nWindMin < 0) c.nWindMin = 0;
  if (c.nWindMax < c.nWindMin) c.nWindMax = c.nWindMin;
  if (c.nWindSd <= 0 || c.nWindSd > 50) c.nWindSd = 4;
  if (c.nWindSpread <= 0 || c.nWindSpread > 100) c.nWindSpread = 12;
  if (!c.ntfyUrl.startsWith("http://") && !c.ntfyUrl.startsWith("https://")) c.ntfyUrl = "https://ntfy.sh";
  while (c.ntfyUrl.endsWith("/")) c.ntfyUrl.remove(c.ntfyUrl.length() - 1);
}

static void clampLoaded() {
  if (cfg.logIntervalMin != 1 && cfg.logIntervalMin != 5 && cfg.logIntervalMin != 10) cfg.logIntervalMin = 1;
  if (cfg.wifiMode != "ap" && cfg.wifiMode != "sta") cfg.wifiMode = "both";
  if (!okFlyWin(cfg.flyAvgMin)) cfg.flyAvgMin = 20;
  clampNotify(cfg);
}

void Settings::load() {
  clampLoaded();
  if (readEeprom()) {
    Serial.println("[cfg] source: EEPROM (survives LittleFS re-flash)");
    clampLoaded();
    return;  // never let an old /config.json overwrite a valid EEPROM; an empty STA here means the user used Forget
  }
  if (readFile()) {
    Serial.println("[cfg] source: /config.json from older firmware -> migrating to EEPROM");
  } else {
    Serial.println("[cfg] source: compiled defaults (no EEPROM record, no readable /config.json)");
  }
  clampLoaded();
  applyDefaultSta();
  writeEeprom();  // persist so the choice (and a later Forget) is stable across reboots
}

bool Settings::save() {
  bool ok = writeEeprom();
  writeFile();  // mirror (backup/restore + keeps long upUrl), not the source of truth
  return ok;
}

void Settings::toJson(String& out, bool includeSecrets, bool admin) {
  JsonDocument d;
#define X(n) d[#n] = n;
  if (admin) { J_ALL(X) } else { J_PUBLIC(X) }
  if (includeSecrets && admin) { J_SECRET(X) }
#undef X
  d["cfgVer"] = 4;
  if (admin) d["tgSet"] = tgToken.length() > 0;
  d["fw"] = FW_VERSION;
#if defined(ESP32)
  // board info for the dashboard (wiring page / firmware checks); absent = ESP8266 NodeMCU
  d["board"] = PLAT_BOARD; d["chip"] = PLAT_CHIP;
  d["pinRx"] = PIN_LABEL_RX; d["pinTx"] = PIN_LABEL_TX; d["pinAlm"] = PIN_LABEL_ALM;
#endif
#ifdef ENABLE_GSM
  d["gsmBuild"] = true;
#else
  d["gsmBuild"] = false;
#endif
  serializeJson(d, out);
}

static bool badLen(JsonDocument& d, const char* k, size_t lo, size_t hi, bool allowEmpty) {
  if (d[k].isNull()) return false;
  size_t n = d[k].as<String>().length();
  if (allowEmpty && n == 0) return false;
  return n < lo || n > hi;
}

bool Settings::fromJson(const String& body, String& err) {
  JsonDocument d;
  if (deserializeJson(d, body)) { err = "bad json"; return false; }
  // Validate BEFORE applying anything, so a bad value never locks the user out.
  if (badLen(d, "apSsid", 1, 32, false)) { err = "Hotspot name must be 1-32 characters"; return false; }
  if (badLen(d, "apPass", 8, 63, false)) { err = "Hotspot password must be 8-63 characters (WPA2)"; return false; }
  if (badLen(d, "staSsid", 1, 32, true)) { err = "Wi-Fi client SSID must be 1-32 characters"; return false; }
  if (badLen(d, "staPass", 8, 63, true)) { err = "Wi-Fi client password must be empty or 8-63 characters"; return false; }
  if (badLen(d, "adminPass", 4, 63, false)) { err = "Admin password must be 4-63 characters"; return false; }
  if (badLen(d, "hostname", 1, 24, false)) { err = "mDNS name must be 1-24 characters"; return false; }
  if (badLen(d, "ntfyTopic", 1, 64, true)) { err = "ntfy topic must be up to 64 characters"; return false; }
  if (badLen(d, "ntfyUrl", 8, 96, true)) { err = "ntfy server URL must be up to 96 characters"; return false; }
  if (badLen(d, "tgToken", 20, 64, true)) { err = "Telegram bot token looks wrong"; return false; }
  if (badLen(d, "tgChat", 1, 24, true)) { err = "Telegram chat id must be up to 24 characters"; return false; }
  if (badLen(d, "nFlyTimes", 1, 60, true)) { err = "Flyability times: up to 60 characters, e.g. 07:00, 12:30"; return false; }
  bool reboot = false;
  {
    JsonDocument cur; String tmp; toJson(tmp, true); deserializeJson(cur, tmp);
    for (auto k : REBOOT_KEYS)  // only keys whose value actually changes need a restart
      if (!d[k].isNull() && d[k].as<String>() != cur[k].as<String>()) reboot = true;
  }
#define X(n) rd(d, #n, n);
  J_ALL(X) J_SECRET(X)
#undef X
  if (apChannel < 1 || apChannel > 13) apChannel = 6;
  if (speedFactor < 0.2f || speedFactor > 5) speedFactor = 1;
  if (rainPerTip < 0.01f || rainPerTip > 5) rainPerTip = 0.2794f;
  if (logIntervalMin != 1 && logIntervalMin != 5 && logIntervalMin != 10) logIntervalMin = 1;
  if (wifiMode != "ap" && wifiMode != "sta") wifiMode = "both";
  if (!okFlyWin(flyAvgMin)) flyAvgMin = 20;
  clampNotify(*this);
  return reboot;
}

void Settings::resetNetwork() {
  Settings def;  // compiled-in defaults
  apSsid = def.apSsid; apPass = def.apPass; apChannel = def.apChannel; hostname = def.hostname;
  captive = def.captive; probeOnline = def.probeOnline; staSsid = DEFAULT_STA_SSID; staPass = DEFAULT_STA_PASS;
  wifiMode = "both"; adminPass = def.adminPass;
  save();
}
