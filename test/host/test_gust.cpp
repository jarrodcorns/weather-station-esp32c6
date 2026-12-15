// Host unit test: g++ -std=c++17 -I../../src -o /tmp/test_gust test_gust.cpp && /tmp/test_gust
#include <cstdio>
#include "gust_ok.h"
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main() {
  // calm or modest peaks are kept
  CHECK(gustPlausible(0.f, 0.f));
  CHECK(gustPlausible(3.f, 1.f));
  CHECK(gustPlausible(8.f, 1.f));          // at the 8 m/s soft floor, ratio check does not apply
  CHECK(gustPlausible(12.f, 8.f));         // 1.5x a strong mean is fine
  CHECK(gustPlausible(15.f, 6.f));         // cap = max(48, 16) = 48

  // the v1.2.6 flyability bug: ~10.67 m/s (38.4 km/h) "gust" against ~0.28 m/s (1 km/h) air
  CHECK(!gustPlausible(10.67f, 0.28f));    // cap = max(2.24, 10.28) = 10.28
  CHECK(gustPlausible(10.67f, 1.0f));      // cap = max(8, 11) = 11, so 10.67 just stays
  CHECK(!gustPlausible(12.0f, 1.0f));      // 12 > 11

  // hard caps
  CHECK(!gustPlausible(-1.f, 5.f));
  CHECK(!gustPlausible(41.8f, 20.f));      // > 150 km/h
  CHECK(gustPlausible(40.f, 20.f));
  CHECK(!gustPlausible(1.0f/0.0f, 5.f));   // +inf
  CHECK(!gustPlausible(0.0f/0.0f, 5.f));   // NaN: !(NaN >= 0)

  // 1.2.9 caps
  CHECK(!gustPlausible(40.f, 0.4f));       // the stored 144 km/h junk gust in 1.4 km/h air
  CHECK(!gustPlausible(25.f, 0.3f));       // the stored 90 km/h one
  CHECK(!gustPlausible(41.f, 8.f));        // > 4 x avg + 30 km/h (28.8*4+30 = 145 km/h = 40.3 m/s)
  CHECK(gustPlausible(15.f, 8.f));
  CHECK(avgPlausible(33.f) && !avgPlausible(34.f) && !avgPlausible(-1.f) && !avgPlausible(0.0f/0.0f));
  CHECK(storedGustOk(9.f, 2.f) && !storedGustOk(40.f, 0.41f) && !storedGustOk(25.f, 0.26f) && !storedGustOk(42.f, 15.f));
  { uint16_t s = 41, g = 4000, l = 0; CHECK(sanitizeStored(s, g, l) && g == 41); }          // junk gust clamped to the average
  { uint16_t s = 500, g = 900, l = 700; CHECK(sanitizeStored(s, g, l) && g == 900 && l == 500); }
  { uint16_t s = 5000, g = 5100, l = 0; CHECK(!sanitizeStored(s, g, l)); }                    // 50 m/s average: junk record
  { SpeedFilter f; CHECK(f.accept(0.4f)); CHECK(!f.accept(40.f)); CHECK(f.accept(0.5f)); CHECK(!f.accept(50.f));   // spikes skipped
    CHECK(!f.accept(15.f)); CHECK(f.accept(15.5f)); CHECK(f.accept(16.f)); }                 // a real step is accepted on confirmation
  if (fails) { printf("%d failed\n", fails); return 1; }
  printf("ok\n");
  return 0;
}
