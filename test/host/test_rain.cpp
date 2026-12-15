// Host unit test: g++ -std=c++17 -I../../src -o /tmp/test_rain test_rain.cpp && /tmp/test_rain
#include <cstdio>
#include <cmath>
#include "rain_acc.h"
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define NEAR(a,b) (fabs((double)(a)-(double)(b)) < 0.02)

static const float T = 0.2794f;

static void feed(RainAcc& st, float v, int n = 1) {
  for (int i = 0; i < n; i++) rainAccept(st, v, T);
}

int main() {
  // 1) first two identical frames lock, do not add the existing total
  {
    RainAcc s;
    RainDelta a = rainAccept(s, 1.12f, T);
    CHECK(!a.tip && a.add == 0 && s.last < 0);
    RainDelta b = rainAccept(s, 1.12f, T);
    CHECK(!b.tip && NEAR(s.last, 1.12f) && NEAR(s.today, 0));
  }

  // 2) a real tip needs two consistent frames, then adds one tip
  {
    RainAcc s; feed(s, 0.28f, 2);
    CHECK(NEAR(s.last, 0.28f) && s.today == 0);
    RainDelta a = rainAccept(s, 0.56f, T);
    CHECK(!a.tip && a.add == 0);
    RainDelta b = rainAccept(s, 0.56f, T);
    CHECK(b.tip && b.tips == 1 && NEAR(b.add, 0.28f) && NEAR(s.today, 0.28f) && s.seq == 1);
    // further identical frames add nothing
    RainDelta c = rainAccept(s, 0.56f, T);
    CHECK(!c.tip && NEAR(s.today, 0.28f) && s.seq == 1);
  }

  // 3) the v1.2.5 bug: a single 24.4 mm spike, then back to 0.3, must not inflate today
  {
    RainAcc s; feed(s, 0.28f, 2);
    rainAccept(s, 24.4f, T);                 // single spike
    CHECK(NEAR(s.today, 0) && NEAR(s.last, 0.28f));
    rainAccept(s, 0.28f, T);                 // back to the real total
    rainAccept(s, 0.28f, T);
    CHECK(NEAR(s.today, 0) && NEAR(s.last, 0.28f) && s.seq == 0);
  }

  // 4) confirmed huge jump (two frames of 24.4) is adopted but not added
  {
    RainAcc s; feed(s, 0.28f, 2);
    feed(s, 24.4f, 2);
    CHECK(NEAR(s.last, 24.4f) && NEAR(s.today, 0));
    // drop back to 0.3 (WR-01 reset / end of garbage): add only the small new total
    RainDelta a = rainAccept(s, 0.28f, T);
    CHECK(!a.tip);
    RainDelta b = rainAccept(s, 0.28f, T);
    CHECK(b.tip && NEAR(b.add, 0.28f) && NEAR(s.today, 0.28f));
  }

  // 5) reset to 0 (power cycle, empty bucket count): add nothing
  {
    RainAcc s; feed(s, 5.03f, 2);
    feed(s, 0.0f, 2);
    CHECK(NEAR(s.last, 0) && NEAR(s.today, 0));
  }

  // 6) reset, but one tip arrived before we saw it: add the small new total
  {
    RainAcc s; feed(s, 5.03f, 2);
    feed(s, 0.28f, 2);
    CHECK(NEAR(s.today, 0.28f) && NEAR(s.last, 0.28f));
  }

  // 7) reset to a large "new total" must not add it
  {
    RainAcc s; feed(s, 50.0f, 2);
    feed(s, 24.4f, 2);
    CHECK(NEAR(s.last, 24.4f) && NEAR(s.today, 0));
  }

  // 8) several tips in one frame, under the 10-tip cap
  {
    RainAcc s; feed(s, 0.0f, 2);
    feed(s, 3 * T, 2);
    CHECK(s.tips == 3 && NEAR(s.today, 3 * T));
  }

  // 9) 11 tips in one frame (> cap) is a spike, not added
  {
    RainAcc s; feed(s, 0.0f, 2);
    feed(s, 11 * T, 2);
    CHECK(s.tips == 0 && NEAR(s.today, 0) && NEAR(s.last, 11 * T));
  }

  // 10) rate: 1 tip just now ~ 1.7 mm/h, half after 5 min, 0 after 10 min
  {
    float tip = T;
    float just = rainRateMmH(tip, 600, 0);
    float mid  = rainRateMmH(tip, 600, 300);
    float end  = rainRateMmH(tip, 600, 600);
    CHECK(just > 1.5f && just < 1.8f);
    CHECK(fabs(mid - just * 0.5f) < 0.05f);
    CHECK(end == 0);
    CHECK(rainRateMmH(0, 600, 0) == 0);
  }

  // 11) a 1-frame blip of a real-looking +1 tip, then back, must not add
  {
    RainAcc s; feed(s, 0.28f, 2);
    rainAccept(s, 0.56f, T);
    rainAccept(s, 0.28f, T);
    rainAccept(s, 0.28f, T);
    CHECK(NEAR(s.today, 0) && s.seq == 0 && NEAR(s.last, 0.28f));
  }

  printf(fails ? "%d FAILURES\n" : "all rain integrator tests passed\n", fails);
  return fails != 0;
}
