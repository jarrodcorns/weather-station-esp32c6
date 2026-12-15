// Host test: a multi-hour run with mixed good and garbled frames must still produce one record per minute,
// and the 1.2.8 clock bug (settimeofday(whole seconds) every 500 ms) must be shown to freeze history while
// the 1.2.9 rule does not.   g++ -std=c++17 -I../../src -o /tmp/test_history_sim test_history_sim.cpp
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <vector>
#include "sample_logic.h"
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

struct Rec { uint32_t t; float avg, gust; int n; };

// Wall clock model: micros-based, settimeofday() sets whole seconds (drops the fraction), like the ESP8266 core.
struct Clock {
  double now = 1796533371.25;                    // seconds (wall)
  void tick(double dt) { now += dt; }
  int64_t sec() const { return (int64_t)floor(now); }
  void set(int64_t t) { now = (double)t; }       // settimeofday({t,0})
};

struct Logger {                                  // mirrors storeSample / flushMinute
  MinuteTracker mt; SpeedFilter sf;
  double sum = 0; float mx = 0; int n = 0;
  std::vector<Rec> out;
  void close() {
    if (n) { Rec r{mt.cur * 60, (float)(sum / n), mx, n}; out.push_back(r); }
    sum = 0; mx = 0; n = 0;
  }
  void sample(uint32_t minute, float spd, float gust) {
    switch (mt.advance(minute)) { case 1: close(); break; case 2: sum = 0; mx = 0; n = 0; break; default: break; }
    if (!sf.accept(spd)) return;                 // garbled frame: skip it, keep the minute
    float ref = spd;
    float g = (gust >= 0 && gustPlausible(gust, ref)) ? gust : spd;
    sum += spd; n++; if (g > mx) mx = g;
  }
};

static float frand() { return (float)rand() / RAND_MAX; }

// Run `hours` of 1 Hz frames; 5% garbled (huge speed, NaN, absurd gust). stampBug = call the 1.2.8 poll every 500 ms.
static int run(int hours, bool stampBug, bool fixedRule, std::vector<Rec>* keep = nullptr, int* junkOut = nullptr) {
  srand(7);
  Clock c; Logger L; int junk = 0;
  uint32_t lastFrameSec = 0;
  const int total = hours * 3600 * 2;            // 500 ms steps
  for (int i = 0; i < total; i++) {
    c.tick(0.5);
    if (stampBug) {                              // netsvc staPoll connected branch, every 500 ms
      int64_t cur = c.sec(), t = cur;            // setEpoch(time(nullptr))
      bool step = fixedRule ? epochStepNeeded(cur, t, 1700000000) : true;
      if (step) c.set(t);
    }
    if (i % 2 == 0) {                            // 1 Hz frame
      uint32_t minute = (uint32_t)(c.sec() / 60);
      float spd = 2.f + 3.f * frand(), gust = spd + 2.f * frand();
      if (frand() < 0.05f) {                     // garbled
        int k = rand() % 4;
        if (k == 0) spd = 40.f; else if (k == 1) spd = 0.0f / 0.0f; else if (k == 2) gust = 40.f; else spd = 655.35f;
        junk++;
      }
      L.sample(minute, spd, gust);
      (void)lastFrameSec;
    }
  }
  L.close();
  if (keep) *keep = L.out;
  if (junkOut) *junkOut = junk;
  return (int)L.out.size();
}

int main() {
  // 1) healthy clock, 4 h, 5% garbled frames: every minute is recorded, nothing implausible is stored
  std::vector<Rec> recs; int junk = 0;
  int n = run(4, false, true, &recs, &junk);
  printf("healthy clock: %d records for 240 min, %d garbled frames\n", n, junk);
  CHECK(n >= 238 && n <= 241);
  float maxAvg = 0, maxGust = 0; int minN = 999;
  for (size_t i = 0; i < recs.size(); i++) { auto& r = recs[i]; if (i && i + 1 < recs.size() && r.n < minN) minN = r.n; if (r.avg > maxAvg) maxAvg = r.avg; if (r.gust > maxGust) maxGust = r.gust; }
  CHECK(maxAvg < 6.f);                           // no 40 / 655 m/s sample leaked into an average
  CHECK(maxGust < 8.f);                          // no 40 m/s gust recorded
  CHECK(minN >= 40);                             // garbled frames cost a few samples, never the whole minute
  // consecutive minutes
  int gaps = 0; for (size_t i = 1; i < recs.size(); i++) if (recs[i].t != recs[i - 1].t + 60) gaps++;
  CHECK(gaps <= 1);

  // 2) 1.2.8: re-stamping the clock every 500 ms freezes it -> almost no minute records
  int bug = run(4, true, false);
  printf("1.2.8 poll bug: %d records for 240 min\n", bug);
  CHECK(bug < 10);

  // 3) 1.2.9: same poll, but setEpoch ignores <= 2 s differences -> history intact
  int fix = run(4, true, true);
  printf("1.2.9 poll rule: %d records for 240 min\n", fix);
  CHECK(fix >= 238 && fix <= 241);

  // 4) minute tracker
  { MinuteTracker m; CHECK(m.advance(100) == 0); CHECK(m.advance(100) == 0); CHECK(m.advance(101) == 1); CHECK(m.advance(100) == 3);   // jitter back 1 min: stay
    CHECK(m.cur == 101); CHECK(m.advance(102) == 1); CHECK(m.advance(500) == 2); CHECK(m.advance(10) == 2); CHECK(m.cur == 10); }
  // 5) epoch rule
  CHECK(!epochStepNeeded(1796543190, 1796543190, 1700000000));
  CHECK(!epochStepNeeded(1796543190, 1796543191, 1700000000));
  CHECK(epochStepNeeded(1796543190, 1796543290, 1700000000));
  CHECK(epochStepNeeded(5, 1796543290, 1700000000));       // clock not set yet
  CHECK(!epochStepNeeded(1796543190, 1000, 1700000000));   // invalid source

  if (fails) { printf("%d failed\n", fails); return 1; }
  printf("history simulation tests passed\n");
  return 0;
}
