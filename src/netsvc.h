#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

enum StaPhase : uint8_t { STA_OFF, STA_CONNECTING, STA_WAIT, STA_OK, STA_FAIL };

struct NetStatus {
  bool staOk = false; String staIp; int staRssi = 0;
  String staGw, staErr;
  StaPhase staPhase = STA_OFF;
  bool staInet = false;
  int staCh = 0;
  bool gsmOn = false; bool gsmReg = false; bool gsmData = false; int gsmCsq = 99; String gsmOp; String gsmIp; String gsmInfo;
  uint32_t wxFetched = 0; String wxErr;
  uint32_t upLast = 0; int upCode = 0; uint32_t upCount = 0;
  int apClients = 0;
  bool apUp = false;
  bool apFallback = false;     // STA-only: AP temporarily re-enabled
  String apFallbackMsg;
  uint32_t staReconnects = 0;  // disconnects since boot
  uint32_t staDiscReason = 0;  // last SDK reason code
  String staDiscReasonTxt;
  String excl = "joining";     // "ap" | "joining" | "sta" | "sta_grace" | "searching" (exclusive Wi-Fi state)
};
extern NetStatus net;

void netBegin();
void netLoop();
bool netOnline();
// Save an Open-Meteo JSON (fetched by a phone with internet) as the cached forecast.
bool netStoreWeather(const String& body, uint32_t fetched = 0);
void netRequestWeather();

// Async 2.4 GHz scan: start, then poll. Never blocks the web server.
void wifiScanStart();
// "idle" | "scanning" | "done" | "failed"
const char* wifiScanState();
// Fill a JSON array of {ssid, rssi, ch, enc, hidden}. Returns count, or -1 if still scanning.
int wifiScanFill(JsonArray arr);

// Persist credentials (EEPROM + LittleFS mirror). Connect starts immediately.
// saveOnly: do not require a successful link now; status becomes "waiting" and
// background retries with backoff continue until the SSID is in range.
bool wifiStaConnect(const String& ssid, const String& pass, bool saveOnly);
void wifiStaForget();
const char* staPhaseName();
// Wi-Fi radio mode: "both" | "ap" | "sta". Persists in EEPROM, applied without reboot.
const char* wifiModeName();
bool wifiModeSet(const String& mode);  // validates, saves, applies; false if invalid
void wifiApplyRadio();
bool wifiApUp();
// RAM-only STA disconnect log (last 10, newest first at index 0)
int netDiscCount();
bool netDiscGet(int i, uint32_t& upSec, uint32_t& epoch, uint16_t& reason, int& rssi, uint32_t& durSec, const char*& txt);
uint8_t netKeepaliveMiss();
// HTTP(S) POST (notifications). extraHdr: complete "Name: value\r\n" lines. Returns HTTP status or <0.
int netPost(const String& url, const String& body, const char* ctype, const String& extraHdr = String(), uint32_t timeoutMs = 12000);
