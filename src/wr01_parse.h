// Pure (Arduino-independent) parsing for the Argent Data Systems WR-01.
// Formats per "WR-01 Wind and Rain Sensor Interface Manual", rev. 7 Nov 2025,
// firmware revision 1 (https://argentdata.com/files/WR-01_Manual.pdf):
//  * CSV  (p.13 + official Arduino example wr-01_csv_demo.ino):
//      <period>,<mph>,mph,<m/s>,m/s,<dir deg>,<rain1h in>,<rain24h in>,<rainTot in>,in,
//      <rain1h mm>,<rain24h mm>,<rainTot mm>,mm,<minutes since last rain>
//      period = I | 2M | 10M | C. 15 fields. No gust field in CSV.
//  * JSON (p.14): {"instant":{"wind_dir":85,"wind_speed":1.41},
//      "2min":{"wind_dir":84,"wind_speed":0.68,"gust":1.12},"10min":{...},"custom":{...},
//      "rain_1hr":0.83,"rain_24hr":0.83,"rain_total":0.83,"last_rain":3}   (m/s and mm)
//  * Modbus RTU input registers, bank 0 (m/s and mm), regs 1..19 (p.7), FC 0x04.
//  Direction: 360 = north, 0 = invalid / vane unplugged (p.15).
//  last_rain = 65535 when no rain since reset (Arduino example).
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <ArduinoJson.h>

struct WrPeriod {
  float speed = -1;   // m/s, -1 = unknown
  float gust = -1;    // m/s
  int dir = -1;       // 1..360, 0 invalid, -1 unknown
};

struct WrFrame {
  // which parts of this frame were filled
  bool hasInst = false, has2m = false, has10m = false, hasCustom = false, hasRain = false;
  WrPeriod inst, p2m, p10m, custom;
  float rain1h = -1, rain24h = -1, rainTotal = -1;  // mm
  uint32_t lastRainMin = 0xFFFFFFFF;                // minutes, 65535 = never
  char kind = 0;  // 'J' json, 'C' csv, 'M' modbus
};

static inline int wrSplit(char* s, char sep, char** out, int maxOut) {
  int n = 0;
  out[n++] = s;
  for (char* p = s; *p && n < maxOut; ++p) {
    if (*p == sep) { *p = 0; out[n++] = p + 1; }
  }
  return n;
}

static inline void wrTrim(char* s) {
  size_t L = strlen(s);
  while (L && (s[L - 1] == '\r' || s[L - 1] == '\n' || s[L - 1] == ' ')) s[--L] = 0;
}

// Parse one CSV line. Returns true if it was a valid WR-01 CSV report.
static inline bool wrParseCsv(const char* line, WrFrame& f) {
  char buf[200];
  strncpy(buf, line, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = 0;
  wrTrim(buf);
  char* t[16];
  int n = wrSplit(buf, ',', t, 16);
  if (n != 15) return false;
  if (strcmp(t[2], "mph") || strcmp(t[4], "m/s") || strcmp(t[9], "in") || strcmp(t[13], "mm")) return false;
  WrPeriod p;
  p.speed = atof(t[3]);
  p.dir = atoi(t[5]);
  if (!strcmp(t[0], "I")) { f.inst = p; f.hasInst = true; }
  else if (!strcmp(t[0], "2M")) { f.p2m = p; f.has2m = true; }
  else if (!strcmp(t[0], "10M")) { f.p10m = p; f.has10m = true; }
  else if (!strcmp(t[0], "C")) { f.custom = p; f.hasCustom = true; }
  else return false;
  f.rain1h = atof(t[10]);
  f.rain24h = atof(t[11]);
  f.rainTotal = atof(t[12]);
  f.lastRainMin = strtoul(t[14], nullptr, 10);
  f.hasRain = true;
  f.kind = 'C';
  return true;
}

static inline void wrReadPeriod(JsonVariantConst v, WrPeriod& p) {
  p.speed = v["wind_speed"] | -1.0f;
  p.dir = v["wind_dir"] | -1;
  p.gust = v["gust"] | -1.0f;
}

// Parse one JSON line. Returns true if it looked like a WR-01 report.
static inline bool wrParseJson(const char* line, WrFrame& f) {
  JsonDocument doc;
  if (deserializeJson(doc, line)) return false;
  bool any = false;
  if (doc["instant"].is<JsonObjectConst>()) { wrReadPeriod(doc["instant"], f.inst); f.hasInst = true; any = true; }
  if (doc["2min"].is<JsonObjectConst>()) { wrReadPeriod(doc["2min"], f.p2m); f.has2m = true; any = true; }
  if (doc["10min"].is<JsonObjectConst>()) { wrReadPeriod(doc["10min"], f.p10m); f.has10m = true; any = true; }
  if (doc["custom"].is<JsonObjectConst>()) { wrReadPeriod(doc["custom"], f.custom); f.hasCustom = true; any = true; }
  if (!doc["rain_total"].isNull()) {
    f.rain1h = doc["rain_1hr"] | -1.0f;
    f.rain24h = doc["rain_24hr"] | -1.0f;
    f.rainTotal = doc["rain_total"] | -1.0f;
    f.lastRainMin = doc["last_rain"] | 0xFFFFFFFFul;
    f.hasRain = true;
    any = true;
  }
  if (any) f.kind = 'J';
  return any;
}

// ---- Modbus RTU (manual p.6-7: FC 0x04 read input registers, slave addr default 1) ----
static inline uint16_t mbCrc(const uint8_t* d, size_t n) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    crc ^= d[i];
    for (int b = 0; b < 8; b++) crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
  }
  return crc;
}

// Build "read input registers" request. reg1 = 1-based short register number.
static inline void mbBuildRead(uint8_t addr, uint16_t reg1, uint16_t count, uint8_t out[8]) {
  uint16_t a = reg1 - 1;
  out[0] = addr; out[1] = 0x04;
  out[2] = a >> 8; out[3] = a & 0xFF;
  out[4] = count >> 8; out[5] = count & 0xFF;
  uint16_t c = mbCrc(out, 6);
  out[6] = c & 0xFF; out[7] = c >> 8;
}

// Decode a response to mbBuildRead(addr,1,19). Returns true on valid CRC.
static inline bool mbDecodeBank0(const uint8_t* r, size_t n, uint8_t addr, WrFrame& f) {
  if (n < 5 + 38 || r[0] != addr || r[1] != 0x04 || r[2] != 38) return false;
  uint16_t c = mbCrc(r, 3 + 38);
  if ((c & 0xFF) != r[41] || (c >> 8) != r[42]) return false;
  uint16_t v[20];
  for (int i = 0; i < 19; i++) v[i + 1] = (r[3 + 2 * i] << 8) | r[4 + 2 * i];
  f.inst.dir = v[1];  f.inst.speed = v[7] / 100.0f;           // 5 s smoothed dir (p.15)
  f.p2m.dir = v[2];   f.p2m.speed = v[8] / 100.0f;
  f.p10m.dir = v[3];  f.p10m.speed = v[9] / 100.0f;  f.p10m.gust = v[12] / 100.0f;
  f.custom.dir = v[4]; f.custom.speed = v[10] / 100.0f; f.custom.gust = v[13] / 100.0f;
  f.rain1h = v[15] / 100.0f; f.rain24h = v[16] / 100.0f; f.rainTotal = v[18] / 100.0f;
  f.lastRainMin = v[19];
  f.hasInst = f.has2m = f.has10m = f.hasCustom = f.hasRain = true;
  f.kind = 'M';
  return true;
}
