// Host unit test: g++ -std=c++17 -I../../src -o /tmp/test_notify test_notify.cpp && /tmp/test_notify
#include <cstdio>
#include "notify_logic.h"
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main() {
  // sectors
  CHECK(sectorContains(220, 200, 250));
  CHECK(!sectorContains(190, 200, 250));
  CHECK(sectorContains(350, 330, 30));
  CHECK(sectorContains(10, 330, 30));
  CHECK(sectorContains(0, 330, 30));
  CHECK(sectorContains(360, 330, 30));
  CHECK(!sectorContains(180, 330, 30));
  CHECK(!sectorContains(-1, 0, 359));

  // times
  int t[6];
  CHECK(parseTimes("07:00, 12:30 17:45", t, 6) == 3 && t[0] == 420 && t[1] == 750 && t[2] == 1065);
  CHECK(parseTimes("7:05,25:00,12:3,08:15", t, 6) == 2 && t[0] == 425 && t[1] == 495);
  CHECK(parseTimes("", t, 6) == 0);
  CHECK(parseTimes("1:00 2:00 3:00", t, 2) == 2);

  // due times
  int times[2] = {420, 750}; int32_t last[2] = {-1, -1};
  CHECK(dueTime(419, 10, times, 2, last) == -1);
  CHECK(dueTime(420, 10, times, 2, last) == 0);
  CHECK(dueTime(422, 10, times, 2, last) == 0);
  CHECK(dueTime(423, 10, times, 2, last) == -1);
  last[0] = 10;
  CHECK(dueTime(421, 10, times, 2, last) == -1);
  CHECK(dueTime(420, 11, times, 2, last) == 0);

  // wind rule
  WindRule r{15, 28, 200, 250, 15, 4, 12};
  WinKmh w; w.avg = 20; w.sd = 2; w.gust = 26; w.lull = 15; w.dir = 225; w.minutes = 15;
  CHECK(windRuleMatch(w, r));
  WinKmh a = w; a.minutes = 10; CHECK(!windRuleMatch(a, r));
  a = w; a.avg = 30; CHECK(!windRuleMatch(a, r));
  a = w; a.dir = 300; CHECK(!windRuleMatch(a, r));
  a = w; a.sd = 6; CHECK(!windRuleMatch(a, r));
  a = w; a.gust = 30; CHECK(!windRuleMatch(a, r));
  WindRule rn{10, 20, 330, 30, 10, 5, 15};
  a = w; a.avg = 12; a.dir = 5; a.minutes = 10; CHECK(windRuleMatch(a, rn));

  // cooldown
  Cooldown c; CHECK(c.ready(100, 3600)); c.fired(100);
  CHECK(!c.ready(3000, 3600)); CHECK(c.ready(3700, 3600));

  // lockout
  Lockout L; uint32_t now = 1000;
  for (int i = 0; i < 4; i++) CHECK(!L.fail(now + i));
  CHECK(L.attemptsLeft(now + 5) == 1 && !L.isLocked(now + 5));
  CHECK(L.fail(now + 6));                     // 5th -> locked
  CHECK(L.isLocked(now + 7) && L.attemptsLeft(now + 7) == 0);
  CHECK(!L.fail(now + 8));                    // no double count while locked
  CHECK(L.remainMs(now + 6 + 60000) == Lockout::LOCK_MS - 60000);
  CHECK(!L.isLocked(now + 6 + Lockout::LOCK_MS));
  CHECK(L.attemptsLeft(now + 6 + Lockout::LOCK_MS) == 5);
  // success clears count
  Lockout M; M.fail(1); M.fail(2); M.success(); CHECK(M.attemptsLeft(3) == 5);
  // decay after 30 min idle
  Lockout D; D.fail(1); D.fail(2); CHECK(D.attemptsLeft(2 + Lockout::LOCK_MS) == 5);
  // millis rollover
  Lockout R; uint32_t t0 = 0xFFFFFF00u;
  for (int i = 0; i < 5; i++) R.fail(t0);
  CHECK(R.isLocked(t0 + 1000));               // wraps past 0
  CHECK(!R.isLocked(t0 + Lockout::LOCK_MS));

  CHECK(looksLikeToken("0123456789abcdef"));
  CHECK(!looksLikeToken("changeme123"));
  CHECK(!looksLikeToken("0123456789ABCDEF"));

  if (fails) { printf("%d failed\n", fails); return 1; }
  printf("notify/lockout tests passed\n");
  return 0;
}
