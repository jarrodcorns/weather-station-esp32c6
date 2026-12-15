#pragma once
// Pure, host-testable logic for notifications and the admin lockout (no Arduino deps).
#include <stdint.h>
#include <string.h>

// Direction sector, inclusive, wrap-around safe (e.g. 330..30 crosses north). 360 == 0.
inline bool sectorContains(int dir, int from, int to) {
  if (dir < 0) return false;
  dir %= 360; from = ((from % 360) + 360) % 360; to = ((to % 360) + 360) % 360;
  if (from <= to) return dir >= from && dir <= to;
  return dir >= from || dir <= to;
}

// Parse "07:00, 12:30 17:45" into minutes-of-day. Returns count (max n). Bad tokens are skipped.
inline int parseTimes(const char* s, int* out, int n) {
  int c = 0;
  while (s && *s && c < n) {
    while (*s && (*s < '0' || *s > '9')) s++;
    if (!*s) break;
    int h = 0, m = 0, dh = 0, dm = 0;
    while (*s >= '0' && *s <= '9' && dh < 2) { h = h * 10 + (*s - '0'); s++; dh++; }
    if (*s != ':') { while (*s >= '0' && *s <= '9') s++; continue; }
    s++;
    while (*s >= '0' && *s <= '9' && dm < 2) { m = m * 10 + (*s - '0'); s++; dm++; }
    if (dm == 2 && h < 24 && m < 60) out[c++] = h * 60 + m;
  }
  return c;
}

// Which configured time is due now (within a 3-minute grace window) and not yet sent today?
// Returns the index, or -1. Caller sets lastDay[i] = day after sending.
inline int dueTime(int minuteOfDay, int32_t day, const int* times, int n, const int32_t* lastDay) {
  for (int i = 0; i < n; i++) {
    int d = minuteOfDay - times[i];
    if (d >= 0 && d < 3 && lastDay[i] != day) return i;
  }
  return -1;
}

// Window statistics in km/h (computed on the station).
struct WinKmh { float avg = -1, sd = -1, gust = -1, lull = -1; int dir = -1; int minutes = 0; };
struct WindRule { float minKmh, maxKmh; int dirFrom, dirTo; int winMin; float maxSd, maxSpread; };

// "Constant wind in range": enough minutes, average in [min,max], vector-mean direction in the
// sector, std-dev of 1-minute means <= maxSd and gust-lull spread <= maxSpread.
inline bool windRuleMatch(const WinKmh& w, const WindRule& r) {
  if (w.minutes < r.winMin - 1 || w.avg < 0 || w.dir < 0) return false;
  if (w.avg < r.minKmh || w.avg > r.maxKmh) return false;
  if (!sectorContains(w.dir, r.dirFrom, r.dirTo)) return false;
  if (w.sd < 0 || w.sd > r.maxSd) return false;
  if (w.gust >= 0 && w.lull >= 0 && (w.gust - w.lull) > r.maxSpread) return false;
  return true;
}

// Fire at most once per cooldown while a condition holds. nowSec is a monotonic seconds clock.
struct Cooldown {
  uint32_t lastSec = 0; bool ever = false;
  bool ready(uint32_t nowSec, uint32_t coolSec) const { return !ever || (nowSec - lastSec) >= coolSec; }
  void fired(uint32_t nowSec) { lastSec = nowSec; ever = true; }
};

// Admin sign-in lockout: MAX_FAILS wrong passwords -> locked for LOCK_MS. Uses a millis()-style clock.
struct Lockout {
  static const uint8_t MAX_FAILS = 5;
  static const uint32_t LOCK_MS = 30UL * 60UL * 1000UL;
  uint8_t fails = 0; bool locked = false; uint32_t lockedAt = 0, lastFailAt = 0;
  bool isLocked(uint32_t now) {
    if (locked && (now - lockedAt) >= LOCK_MS) { locked = false; fails = 0; }
    return locked;
  }
  uint32_t remainMs(uint32_t now) { return isLocked(now) ? LOCK_MS - (now - lockedAt) : 0; }
  int attemptsLeft(uint32_t now) { isLocked(now); decay(now); return locked ? 0 : MAX_FAILS - fails; }
  // A stale count is forgotten after 30 min without failures.
  void decay(uint32_t now) { if (!locked && fails && (now - lastFailAt) >= LOCK_MS) fails = 0; }
  // Returns true if this failure started a lockout.
  bool fail(uint32_t now) {
    if (isLocked(now)) return false;
    decay(now);
    fails++; lastFailAt = now;
    if (fails >= MAX_FAILS) { locked = true; lockedAt = now; return true; }
    return false;
  }
  void success() { fails = 0; }
};

// Token-shaped value (16 lowercase hex): an expired session token is not a password guess.
inline bool looksLikeToken(const char* s) {
  if (!s || strlen(s) != 16) return false;
  for (int i = 0; i < 16; i++) { char c = s[i]; if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false; }
  return true;
}
