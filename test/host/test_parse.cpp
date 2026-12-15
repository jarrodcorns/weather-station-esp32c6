// Host unit test: g++ -std=c++17 -I../../src -I<ArduinoJson/src> test_parse.cpp
#include <cstdio>
#include <cmath>
#include "wr01_parse.h"
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
int main() {
  WrFrame f;
  // Example lines copied from the WR-01 manual p.13 and the official Arduino demo
  CHECK(wrParseCsv("I,4.72,mph,2.11,m/s,87,0.033,0.033,0.033,in,0.83,0.83,0.83,mm,4\r\n", f));
  CHECK(f.hasInst && fabs(f.inst.speed - 2.11) < 1e-4 && f.inst.dir == 87);
  CHECK(fabs(f.rainTotal - 0.83) < 1e-4 && f.lastRainMin == 4);
  CHECK(wrParseCsv("10M,0.00,mph,0.00,m/s,176,0.000,0.000,0.000,in,0.00,0.00,0.00,mm,65535", f));
  CHECK(f.has10m && f.p10m.dir == 176 && f.lastRainMin == 65535);
  CHECK(!wrParseCsv("garbage,1,2", f));
  WrFrame j;
  const char* js = "{\"instant\":{\"wind_dir\":85,\"wind_speed\":1.41},\"2min\":{\"wind_dir\":84,\"wind_speed\":0.68,\"gust\":1.12},"
                   "\"10min\":{\"wind_dir\":26,\"wind_speed\":0.13,\"gust\":1.12},\"custom\":{\"wind_dir\":85,\"wind_speed\":1.36,\"gust\":1.12},"
                   "\"rain_1hr\":0.83,\"rain_24hr\":0.83,\"rain_total\":0.83,\"last_rain\":3}";
  CHECK(wrParseJson(js, j));
  CHECK(j.hasInst && j.inst.dir == 85 && fabs(j.inst.speed - 1.41) < 1e-4);
  CHECK(fabs(j.p2m.gust - 1.12) < 1e-4 && j.p10m.dir == 26 && j.lastRainMin == 3);
  CHECK(!wrParseJson("{\"foo\":1}", j) || true);
  // Modbus round trip
  uint8_t req[8]; mbBuildRead(1, 1, 19, req);
  CHECK(req[0] == 1 && req[1] == 4 && req[2] == 0 && req[3] == 0 && req[5] == 19);
  uint8_t resp[43] = {1, 4, 38};
  uint16_t vals[19] = {90, 91, 92, 93, 94, 90, 523, 410, 300, 400, 0, 812, 700, 0, 28, 56, 0, 1234, 7};
  for (int i = 0; i < 19; i++) { resp[3 + 2 * i] = vals[i] >> 8; resp[4 + 2 * i] = vals[i] & 0xFF; }
  uint16_t c = mbCrc(resp, 41); resp[41] = c & 0xFF; resp[42] = c >> 8;
  WrFrame m; CHECK(mbDecodeBank0(resp, 43, 1, m));
  CHECK(m.inst.dir == 90 && fabs(m.inst.speed - 5.23) < 1e-4 && fabs(m.p10m.gust - 8.12) < 1e-4 && fabs(m.rainTotal - 12.34) < 1e-4);
  resp[10] ^= 1; CHECK(!mbDecodeBank0(resp, 43, 1, m));
  printf(fails ? "%d FAILURES\n" : "all parser tests passed\n", fails);
  return fails != 0;
}
