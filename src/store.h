#pragma once
#include <Arduino.h>
#include "wr01_parse.h"

// One aggregated record (minute or hour). 16 bytes.
struct __attribute__((packed)) Rec {
  uint32_t t;      // epoch (UTC) of period start
  uint16_t spd;    // mean speed, 0.01 m/s
  uint16_t gust;   // max speed, 0.01 m/s
  uint16_t lull;   // min speed, 0.01 m/s
  uint16_t dir;    // vector-mean direction 0..359, 0xFFFF = none
  uint16_t rain;   // rain in period, 0.01 mm
  uint8_t dsd;     // direction std-dev (Yamartino), deg (capped 255)
  uint8_t n;       // samples (minute) or minutes (hour)
};

struct Trend {
  float slope = 0;       // m/s per 10 min (linear regression over 30 min)
  float dirChange = 0;   // deg, + = veering (clockwise), - = backing
  float gustFactor = 0;  // gust / mean over the flyability window
  float dirSd = 0;       // deg over the flyability window
  float avg10 = -1, gust10 = -1, lull10 = -1;  // m/s over the flyability window (names kept for the API)
  int dir10 = -1;
  int win = 20;          // flyability window, minutes
  int fly = -1;          // -1 unknown, 0 no, 1 marginal, 2 ok
  String why;
};

struct RainStats { float today = 0, rate = 0, d7 = 0, d30 = 0; uint32_t tipsToday = 0, tipSeq = 0, lastTip = 0; };

void storeBegin();
void storeSample(const WrFrame& f, int dirTrue);
void storeLoop();
time_t nowEpoch();
bool timeValid();
void setEpoch(time_t t, const char* source);
const char* timeSource();
const Trend& trend();
const RainStats& rainStats();
// Stream history to the web server. range in seconds; maxPts buckets; csv or json.
#if defined(ESP8266)
#include <ESP8266WebServer.h>
#endif
#include "platform.h"
// maxPts is clamped to [10, 30000]; forceHourly reads the hourly archive even for short spans.
void storeStreamHistory(WebSrv& srv, uint32_t from, uint32_t to, int maxPts, bool csv, const String& units,
                        bool forceHourly = false, bool attachment = false);
void storeClear(bool history, bool rain);
size_t storeMinuteCount();
#include "notify_logic.h"
// Stats (km/h) over the last W completed minutes of the RAM ring, for the wind alert.
// minutes = usable minute records found (0 if the ring is stale or empty).
void storeWindow(int W, WinKmh& out);
void storeFlush();   // write pending minute records to flash now (before restart / OTA)
#include <ArduinoJson.h>
void storeCapacity(JsonObject o);
void storeBoots(JsonArray a, int maxN);   // newest first: {t, why}
