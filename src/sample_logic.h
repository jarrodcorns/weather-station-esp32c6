#pragma once
// Pure, host-testable sample / history logic (no Arduino deps).
//  - plausibility caps for wind and gust (m/s) used by live, history, flyability and notifications
//  - single-frame jump filter for the instantaneous speed
//  - minute tracker: decides when a minute is closed, immune to small clock jitter
//  - clock step rule (1.2.9 root cause: setEpoch(time()) every 500 ms truncated the sub-second part and froze the clock)
#include <stdint.h>
#include <math.h>

static const float WIND_AVG_MAX_MS = 120.0f / 3.6f;   // 120 km/h: no averaged wind on this site / sensor is higher
static const float GUST_MAX_MS     = 150.0f / 3.6f;   // 150 km/h hard cap for any gust
static const float GUST_ADD_MS     = 30.0f / 3.6f;    // gust may exceed 4 x average by at most 30 km/h
static const float JUMP_MS         = 12.0f;           // one-frame change of the instant speed that needs confirmation (43 km/h)

inline bool avgPlausible(float ms) { return ms >= 0.f && ms <= WIND_AVG_MAX_MS; }  // NaN -> false

// Live rule (m/s): hard cap, gust <= 4 x ref + 30 km/h, and (stricter at low wind) <= max(8 x ref, ref + 10 m/s).
// ref = highest average speed in the same report (or the minute mean), or < 0 if unknown.
inline bool gustPlausible(float gustMs, float refMs) {
  if (!(gustMs >= 0.f) || gustMs > GUST_MAX_MS) return false;
  if (refMs >= 0.f) {
    float cap = 4.f * refMs + GUST_ADD_MS;
    float old = refMs * 8.f; if (refMs + 10.f > old) old = refMs + 10.f;
    if (old < cap) cap = old;
    if (gustMs > 8.f && gustMs > cap) return false;   // below 8 m/s (29 km/h) a ratio check is meaningless
  }
  return true;
}

// Rule for records already stored (minute / hour max vs that period's mean): hard cap + 4 x mean + 30 km/h.
inline bool storedGustOk(float gustMs, float avgMs) {
  if (!(gustMs >= 0.f) || gustMs > GUST_MAX_MS) return false;
  float cap = 4.f * avgMs + GUST_ADD_MS;
  return gustMs <= cap;
}

// Clean one stored record (units 0.01 m/s). Returns false if the average itself is junk (skip the record's wind).
// A junk gust is clamped to the average; the lull can never exceed the average.
inline bool sanitizeStored(uint16_t& spd, uint16_t& gust, uint16_t& lull) {
  float a = spd / 100.0f;
  if (!avgPlausible(a)) return false;
  if (!storedGustOk(gust / 100.0f, a)) gust = spd;
  if (gust < spd) gust = spd;
  if (lull > spd) lull = spd;
  return true;
}

// Instantaneous-speed filter. A frame that is implausible, or jumps more than JUMP_MS from the last
// accepted one, is skipped; it is accepted only if the NEXT frame agrees with it (a real step change).
struct SpeedFilter {
  float last = -1, suspect = -1;
  bool accept(float spd) {
    if (!avgPlausible(spd)) return false;
    if (last < 0) { last = spd; return true; }
    float d = spd - last; if (d < 0) d = -d;
    if (d <= JUMP_MS) { last = spd; suspect = -1; return true; }
    if (suspect >= 0) {
      float e = spd - suspect; if (e < 0) e = -e;
      if (e <= JUMP_MS / 2) { last = spd; suspect = -1; return true; }
    }
    suspect = spd;
    return false;
  }
};

// Tracks the open minute index. advance(m) -> 0 same minute, 1 close the open minute (record it) then move on,
// 2 clock jumped (forward >= 2 h or backward > 2 min): drop the partial minute, 3 clock jitter: stay in the minute.
struct MinuteTracker {
  uint32_t cur = 0;
  int advance(uint32_t m) {
    if (!cur) { cur = m; return 0; }
    if (m == cur) return 0;
    if (m > cur) { int r = (m - cur < 120) ? 1 : 2; cur = m; return r; }
    if (cur - m <= 2) return 3;
    cur = m; return 2;
  }
};

// Should the wall clock be stepped to t? Never for a difference of <= 2 s (stepping to whole seconds on every
// call is what froze the 1.2.8 clock; the SNTP client already keeps the clock right).
inline bool epochStepNeeded(int64_t cur, int64_t t, int64_t minValid) {
  if (t < minValid) return false;
  if (cur > minValid) { int64_t d = t > cur ? t - cur : cur - t; if (d <= 2) return false; }
  return true;
}
