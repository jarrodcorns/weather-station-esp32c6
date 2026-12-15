#include "store.h"
#include "settings.h"
#include "rain_acc.h"
#include "gust_ok.h"
#include "sample_logic.h"
#include <LittleFS.h>
#if defined(ESP8266)
#include <ESP8266WebServer.h>
#endif
#include "platform.h"
#include <ArduinoJson.h>
#include <sys/time.h>

static const char* MIN_FILE = "/m.bin";
static const char* HR_FILE = "/h.bin";
static const char* STATE_FILE = "/state.json";
static const uint32_t N_MIN = 20160;  // slots in /m.bin: 14 days at 1-min (315 KB), 70 d at 5 min, 140 d at 10 min
static uint32_t K = 1;                // minutes per flash record (cfg.logIntervalMin, applied at boot)
static const uint32_t N_HR = 17544;   // ~2 years of hourly records (274 KB)
static const time_t MIN_VALID = 1700000000;

// ---------------- time ----------------
static time_t bootEpochFallback = 1767225600;  // 2026-01-01 if nothing better
static bool tValid = false;
static const char* tSrc = "none";
static uint32_t fallbackBaseMs = 0;

time_t nowEpoch() {
  time_t t = time(nullptr);
  if (t > MIN_VALID) return t;
  return bootEpochFallback + (millis() - fallbackBaseMs) / 1000;
}
bool timeValid() { return tValid || time(nullptr) > MIN_VALID; }
const char* timeSource() { return tValid ? tSrc : (time(nullptr) > MIN_VALID ? "ntp" : "estimated"); }

void setEpoch(time_t t, const char* source) {
  if (t < MIN_VALID) return;
  // 1.2.9: never re-stamp the clock for a <= 2 s difference. settimeofday() takes whole seconds, so doing it
  // repeatedly (the 1.2.8 Wi-Fi poll did, every 500 ms) froze the clock and stopped all history.
  if (epochStepNeeded((int64_t)time(nullptr), (int64_t)t, (int64_t)MIN_VALID)) {
    timeval tv = {t, 0};
    settimeofday(&tv, nullptr);
  }
  tValid = true;
  tSrc = source;
}

// ---------------- accumulators ----------------
struct Acc {
  double sum = 0, sx = 0, sy = 0;  // speed sum, direction unit vectors
  float mx = 0, mn = 1e9;
  uint32_t n = 0, nd = 0;
  float rain = 0;                  // mm
  void reset() { *this = Acc(); }
};
static Acc accM;                          // current minute
static uint32_t curMin = 0;               // minute index (epoch/60)
static MinuteTracker mtrk;                // owns the open-minute decision (see sample_logic.h)
// flash-record accumulator for K > 1 (K == 1 writes each minute record directly)
static struct { uint32_t per = 0, n = 0, cnt = 0, nd = 0; double sum = 0, sx = 0, sy = 0, sd = 0; float mx = 0, mn = 1e9, rain = 0; } pend;
static Rec recent[60];                    // last 60 minute records (RAM ring)
static int recentHead = 0, recentCount = 0;
// hour accumulator built from minute records
static double hSum = 0, hSx = 0, hSy = 0; static float hMx = 0, hMn = 1e9, hRain = 0;
static uint32_t hN = 0, hNd = 0, curHour = 0; static double hSdSum = 0;

static RainAcc rainAcc;
static RainStats rs;
static const uint32_t RAIN_WIN_SEC = 600;      // rate window
static const float MAX_MM_PER_MIN = 15.0f;     // impossible for a 0.2794 mm bucket in one minute
static const int TIP_MAX = 32;
static struct { uint32_t t; float mm; } tipLog[TIP_MAX];
static uint8_t tipN = 0, tipHead = 0;
static uint32_t lastTipEpoch = 0;

static void tipPush(uint32_t t, float mm) {
  if (!(mm > 0) || t < MIN_VALID) return;
  tipLog[tipHead].t = t; tipLog[tipHead].mm = mm;
  tipHead = (uint8_t)((tipHead + 1) % TIP_MAX);
  if (tipN < TIP_MAX) tipN++;
  lastTipEpoch = t;
}

static void refreshRate() {
  uint32_t now = (uint32_t)nowEpoch();
  float mm = 0; uint32_t last = 0;
  for (int i = 0; i < tipN; i++) {
    const auto& x = tipLog[(tipHead + TIP_MAX - tipN + i) % TIP_MAX];
    if (now >= x.t && now - x.t <= RAIN_WIN_SEC) { mm += x.mm; if (x.t > last) last = x.t; }
  }
  uint32_t age = last && now >= last ? now - last : (mm > 0 ? 0 : RAIN_WIN_SEC);
  rs.rate = rainRateMmH(mm, RAIN_WIN_SEC, age);
  rs.tipsToday = rainAcc.tipsToday;
  rs.tipSeq = rainAcc.seq;
  rs.lastTip = lastTipEpoch;
}

static int32_t dayIdx = -1;
static Trend tr;
static uint32_t lastStateSave = 0, lastTrend = 0;
static bool dirty = false;

const Trend& trend() { return tr; }
const RainStats& rainStats() { return rs; }

static int32_t localDay(time_t t) { return (int32_t)((t + cfg.tzOffsetMin * 60L) / 86400L); }

// --------------- files ---------------
static bool ensureRing(const char* path, uint32_t n) {
  size_t want = (size_t)n * sizeof(Rec);
  File f = LittleFS.open(path, "r");
  size_t have = f ? f.size() : 0;
  if (f) f.close();
  if (have == want) return true;
  Serial.printf("[store] creating %s (%u bytes)\n", path, (unsigned)want);
  f = LittleFS.open(path, "w");
  if (!f) return false;
  uint8_t zero[512];
  memset(zero, 0, sizeof(zero));
  for (size_t done = 0; done < want; done += sizeof(zero)) {
    f.write(zero, min(sizeof(zero), want - done));
    yield();
  }
  f.close();
  return true;
}

static void writeRec(const char* path, uint32_t n, uint32_t idx, const Rec& r) {
  File f = LittleFS.open(path, "r+");
  if (!f) return;
  f.seek((idx % n) * sizeof(Rec), SeekSet);
  f.write((const uint8_t*)&r, sizeof(Rec));
  f.close();
}

// ---- batched minute-record writes ----
// LittleFS keeps files as a skip-list: changing a record in the middle of /m.bin rewrites every block after it
// (~20 x 8 kB blocks on average). Writing one record per minute therefore cost ~28,800 block erases a day and
// stalled the loop for 1-2 s each minute. Records now collect in RAM and are written in one go every ~10 min.
static const uint32_t FLUSH_EVERY_MS = 300000UL;   // max age of an unwritten 1-minute record (1.2.9: 10 -> 5 min). Longer logging intervals write every record at once
struct PRec { uint32_t slot; Rec r; };
static PRec pq[12];
static uint8_t pqn = 0;
static uint32_t pqFirstMs = 0;
static uint32_t oldestMinT = 0, oldestHrT = 0;     // epoch of the oldest valid record in each ring (0 = none)

static void flushQueue() {
  if (!pqn) return;
  File f = LittleFS.open(MIN_FILE, "r+");
  if (!f) { pqn = 0; return; }
  uint8_t i = 0;
  while (i < pqn) {
    uint8_t j = i + 1;
    Rec run[12];
    run[0] = pq[i].r;
    while (j < pqn && pq[j].slot == pq[j - 1].slot + 1 && pq[j].slot < N_MIN) { run[j - i] = pq[j].r; j++; }
    f.seek(pq[i].slot * sizeof(Rec), SeekSet);
    f.write((const uint8_t*)run, (size_t)(j - i) * sizeof(Rec));
    i = j;
  }
  f.close();
  pqn = 0;
}

void storeFlush() { flushQueue(); }

static void queueRec(uint32_t idx, const Rec& r) {
  if (pqn >= 12) flushQueue();
  pq[pqn].slot = idx % N_MIN; pq[pqn].r = r;
  if (!pqn) pqFirstMs = millis();
  pqn++;
  if (!oldestMinT || r.t < oldestMinT) oldestMinT = r.t;
  if (pqn >= 10 || K > 1) flushQueue();
}

static bool pqFind(uint32_t slot, Rec& out) {
  for (uint8_t i = 0; i < pqn; i++) if (pq[i].slot == slot) { out = pq[i].r; return true; }
  return false;
}

static void saveState() {
  JsonDocument d;
  d["t"] = (uint32_t)nowEpoch();
  d["rt"] = rainAcc.last;
  d["today"] = rainAcc.today;
  d["day"] = dayIdx;
  File f = LittleFS.open(STATE_FILE, "w");
  if (f) { serializeJson(d, f); f.close(); }
  lastStateSave = millis();
  dirty = false;
}

static void loadState() {
  File f = LittleFS.open(STATE_FILE, "r");
  if (!f) return;
  JsonDocument d;
  if (!deserializeJson(d, f)) {
    uint32_t t = d["t"] | 0;
    if (t > MIN_VALID) { bootEpochFallback = t + 1; fallbackBaseMs = millis(); }
    rainAcc.last = d["rt"] | -1.0f;
    rainAcc.today = d["today"] | 0.0f;
    rs.today = rainAcc.today;
    dayIdx = d["day"] | -1;
  }
  f.close();
}

// sum hourly rain for the last `hours` + current partial hour
static float sumHourlyRain(uint32_t hours) {
  File f = LittleFS.open(HR_FILE, "r");
  if (!f) return 0;
  uint32_t nowH = nowEpoch() / 3600;
  float s = 0;
  Rec r;
  for (uint32_t h = nowH - hours; h < nowH; h++) {
    f.seek((h % N_HR) * sizeof(Rec), SeekSet);
    if (f.read((uint8_t*)&r, sizeof(r)) == sizeof(r) && r.t / 3600 == h) s += r.rain / 100.0f;
  }
  f.close();
  return s + hRain;
}

static void refreshLongRain() {
  rs.d7 = sumHourlyRain(24 * 7);
  rs.d30 = sumHourlyRain(24 * 30);
}

// Oldest valid record in each ring (valid = timestamp matches its slot for the current interval).
static void scanOldest() {
  oldestMinT = oldestHrT = 0;
  for (int pass = 0; pass < 2; pass++) {
    File f = LittleFS.open(pass ? HR_FILE : MIN_FILE, "r");
    if (!f) continue;
    uint32_t n = pass ? N_HR : N_MIN, res = pass ? 3600UL : 60UL * K, best = 0, slot = 0;
    Rec buf[32];
    while (slot < n) {
      size_t got = f.read((uint8_t*)buf, sizeof(buf)) / sizeof(Rec);
      if (!got) break;
      for (size_t k = 0; k < got; k++, slot++) {
        const Rec& r = buf[k];
        if (r.t >= MIN_VALID && (r.t / res) % n == slot && (!best || r.t < best)) best = r.t;
      }
      yield();
    }
    f.close();
    (pass ? oldestHrT : oldestMinT) = best;
  }
  Serial.printf("[store] oldest minute record %lu, oldest hourly %lu\n", (unsigned long)oldestMinT, (unsigned long)oldestHrT);
}


// Rebuild rs.today from this local day's minute records (plus the current minute and the RAM write queue).
// Minutes with more than MAX_MM_PER_MIN of rain are treated as spikes and skipped, so a persisted
// bogus "today" (the 24.4 mm figure seen in 1.2.5) heals on reboot.
static void recomputeToday() {
  if (!timeValid() && nowEpoch() < MIN_VALID) return;
  int32_t day = localDay(nowEpoch());
  float sum = 0;
  auto take = [&](const Rec& r) {
    if (r.t < MIN_VALID) return;
    if (localDay((time_t)r.t) != day) return;
    float mm = r.rain / 100.0f;
    if (mm > MAX_MM_PER_MIN) return;   // skip impossible minute
    sum += mm;
  };
  File f = LittleFS.open(MIN_FILE, "r");
  if (f) {
    uint32_t nowM = (uint32_t)(nowEpoch() / 60);
    // Walk up to 26 hours of slots (covers a DST/offset day); cheaper than a full 20 160-slot scan.
    uint32_t span = 26UL * 60UL;
    uint32_t start = nowM > span ? nowM - span : 0;
    Rec buf[32];
    for (uint32_t m = start; m <= nowM; ) {
      uint32_t slot = m % N_MIN;
      uint32_t cnt = min<uint32_t>(32, min<uint32_t>(nowM - m + 1, N_MIN - slot));
      f.seek(slot * sizeof(Rec), SeekSet);
      size_t got = f.read((uint8_t*)buf, cnt * sizeof(Rec)) / sizeof(Rec);
      if (!got) break;
      for (size_t k = 0; k < got; k++, m++) {
        Rec r = buf[k];
        Rec ov; if (pqn && pqFind((m % N_MIN), ov)) r = ov;
        if (r.t / (60 * K) == (K == 1 ? m : m / K) || r.t / 60 == m) take(r);
      }
      yield();
    }
    f.close();
  }
  if (accM.rain > 0 && accM.rain <= MAX_MM_PER_MIN) sum += accM.rain;
  rainAcc.today = sum;
  rainAcc.tipsToday = rainTipsFromMm(sum, cfg.rainPerTip);
  if (sum < 0.001f) rainAcc.tipsToday = 0;
  rs.today = rainAcc.today;
  rs.tipsToday = rainAcc.tipsToday;
}

static void seedTipsFromRecent() {
  // After a reboot the tip ring is empty; seed it from the last 10 minutes so the rate is not stuck at 0.
  for (int i = 0; i < recentCount; i++) {
    const Rec& r = recent[(recentHead - recentCount + i + 60) % 60];
    float mm = r.rain / 100.0f;
    if (mm > 0.001f && mm <= MAX_MM_PER_MIN && r.t >= MIN_VALID)
      tipPush(r.t + 30, mm);  // mid-minute is close enough
  }
}

// Reboot log (/boots.txt, "epoch,reason" per line, capped): the epoch is the last saved clock + uptime, so it is
// only approximate when the board starts without time; the reason shows watchdog / exception resets.
static const char* BOOT_FILE = "/boots.txt";
static void bootLogAdd() {
  String rr = platResetReason();
  String line = String((uint32_t)nowEpoch()) + "," + rr;
  if (rr == "Exception" || rr.indexOf("Watchdog") >= 0) {
    String ri = platResetInfo(); int e = ri.indexOf(" epc1:"); if (e > 0) ri = ri.substring(0, e);
    ri.replace(",", ";"); line += " (" + ri.substring(0, 60) + ")";
  }
  String keep;
  File f = LittleFS.open(BOOT_FILE, "r");
  if (f) {
    size_t sz = f.size();
    if (sz > 1200) f.seek(sz - 600);
    keep = f.readString(); f.close();
    if (sz > 1200) { int nl = keep.indexOf('\n'); if (nl >= 0) keep = keep.substring(nl + 1); }
  }
  f = LittleFS.open(BOOT_FILE, "w");
  if (f) { f.print(keep); f.print(line); f.print("\n"); f.close(); }
}
void storeBoots(JsonArray a, int maxN) {
  File f = LittleFS.open(BOOT_FILE, "r"); if (!f) return;
  String all = f.readString(); f.close();
  int n = 0, end = all.length();
  while (end > 0 && n < maxN) {
    int st = all.lastIndexOf('\n', end - 2) + 1;
    String ln = all.substring(st, end); ln.trim();
    int c = ln.indexOf(',');
    if (c > 0) { JsonObject o = a.add<JsonObject>(); o["t"] = (uint32_t)strtoul(ln.c_str(), nullptr, 10); o["why"] = ln.substring(c + 1); n++; }
    end = st; if (st == 0) break;
  }
}

void storeBegin() {
  K = (cfg.logIntervalMin == 5 || cfg.logIntervalMin == 10) ? cfg.logIntervalMin : 1;
  Serial.printf("[store] flash history: 1 record / %u min, %u slots = %u days\n", (unsigned)K, (unsigned)N_MIN, (unsigned)(N_MIN * K / 1440));
  ensureRing(MIN_FILE, N_MIN);
  ensureRing(HR_FILE, N_HR);
  fallbackBaseMs = millis();
  loadState();
  bootLogAdd();
  // warm the RAM ring from the last hour on flash
  File f = LittleFS.open(MIN_FILE, "r");
  if (f && K == 1) {  // RAM ring only warms from 1-minute records
    uint32_t nowM = nowEpoch() / 60;
    for (uint32_t m = nowM - 60; m < nowM; m++) {
      Rec r;
      f.seek((m % N_MIN) * sizeof(Rec), SeekSet);
      if (f.read((uint8_t*)&r, sizeof(r)) == sizeof(r) && r.t / 60 == m) {
        { uint16_t a = r.spd, g = r.gust, l = r.lull; if (r.n && !sanitizeStored(a, g, l)) r.n = 0; else { r.gust = g; r.lull = l; } }
        recent[recentHead] = r; recentHead = (recentHead + 1) % 60; if (recentCount < 60) recentCount++;
      }
    }
    f.close();
  } else if (f) f.close();
  refreshLongRain();
  scanOldest();
  recomputeToday();
  seedTipsFromRecent();
  refreshRate();
}

static void flushHour() {
  if (!hN) return;
  Rec r;
  r.t = curHour * 3600;
  r.spd = (uint16_t)lroundf(hSum / hN * 100);
  r.gust = (uint16_t)lroundf(hMx * 100);
  r.lull = (uint16_t)lroundf((hMn > 1e8 ? 0 : hMn) * 100);
  r.dir = hNd ? (uint16_t)((int)lroundf(atan2(hSx, hSy) * 180 / PI + 360) % 360) : 0xFFFF;
  r.dsd = (uint8_t)min(255.0, hNd ? hSdSum / hNd : 0);
  r.rain = (uint16_t)min(65535L, lroundf(hRain * 100));
  r.n = (uint8_t)min<uint32_t>(255, hN);
  writeRec(HR_FILE, N_HR, curHour, r);
  if (!oldestHrT || r.t < oldestHrT) oldestHrT = r.t;
  hSum = hSx = hSy = hSdSum = 0; hMx = 0; hMn = 1e9; hRain = 0; hN = hNd = 0;
  refreshLongRain();
}

static void flushPeriod() {
  if (!pend.cnt) return;
  Rec r;
  memset(&r, 0, sizeof(r));
  r.t = pend.per * K * 60;
  r.spd = pend.n ? (uint16_t)lroundf(pend.sum / pend.n) : 0;   // sum holds 0.01 m/s weighted by samples
  r.gust = (uint16_t)lroundf(pend.mx * 100);
  r.lull = (uint16_t)lroundf((pend.n ? pend.mn : 0) * 100);
  r.dir = pend.nd ? (uint16_t)((int)lroundf(atan2(pend.sx, pend.sy) * 180 / PI + 360) % 360) : 0xFFFF;
  r.dsd = (uint8_t)min(255.0, pend.nd ? pend.sd / pend.nd : 0.0);
  r.rain = (uint16_t)min(65535L, lroundf(pend.rain * 100));
  r.n = (uint8_t)min<uint32_t>(255, pend.n);
  queueRec(pend.per, r);
  pend = decltype(pend)();
}

// fold one minute record into the running hour accumulators
static void hourAdd(const Rec& r) {
  if (r.n) {
    hSum += r.spd / 100.0f; hN++;
    hMx = max(hMx, r.gust / 100.0f); hMn = min(hMn, r.lull / 100.0f);
    if (r.dir != 0xFFFF) { hSx += sin(r.dir * PI / 180); hSy += cos(r.dir * PI / 180); hNd++; hSdSum += r.dsd; }
  }
  hRain += r.rain / 100.0f;
}

static void flushMinute() {
  if (!accM.n && accM.rain <= 0) return;
  Rec r;
  memset(&r, 0, sizeof(r));
  r.t = curMin * 60;
  float mean = accM.n ? accM.sum / accM.n : 0;
  r.spd = (uint16_t)lroundf(mean * 100);
  r.gust = (uint16_t)lroundf(accM.mx * 100);
  r.lull = (uint16_t)lroundf((accM.n ? accM.mn : 0) * 100);
  if (accM.nd) {
    double sx = accM.sx / accM.nd, sy = accM.sy / accM.nd;
    r.dir = (uint16_t)((int)lroundf(atan2(sx, sy) * 180 / PI + 360) % 360);
    // Yamartino standard deviation of direction
    double e = sqrt(max(0.0, 1 - (sx * sx + sy * sy)));
    double sd = asin(min(1.0, e)) * (1 + (2 / sqrt(3) - 1) * e * e * e) * 180 / PI;
    r.dsd = (uint8_t)min(255.0, sd);
  } else r.dir = 0xFFFF;
  r.rain = (uint16_t)lroundf(accM.rain * 100);
  r.n = (uint8_t)min<uint32_t>(255, accM.n);
  { uint16_t sp = r.spd, gu = r.gust, lu = r.lull; if (sanitizeStored(sp, gu, lu)) { r.gust = gu; r.lull = lu; } }  // nothing implausible is ever recorded
  if (K == 1) queueRec(curMin, r);
  else {
    uint32_t per = curMin / K;
    if (pend.cnt && pend.per != per) flushPeriod();
    pend.per = per; pend.cnt++;
    if (r.n) {
      pend.sum += (double)r.spd * r.n; pend.n += r.n;
      pend.mx = max(pend.mx, r.gust / 100.0f); pend.mn = min(pend.mn, r.lull / 100.0f);
    }
    if (r.dir != 0xFFFF) { pend.sx += sin(r.dir * PI / 180); pend.sy += cos(r.dir * PI / 180); pend.nd++; pend.sd += r.dsd; }
    pend.rain += r.rain / 100.0f;
    if (curMin % K == K - 1) flushPeriod();
  }
  recent[recentHead] = r; recentHead = (recentHead + 1) % 60; if (recentCount < 60) recentCount++;
  // roll into hour
  uint32_t hr = curMin / 60;
  if (hr != curHour) { flushHour(); curHour = hr; }
  hourAdd(r);
  accM.reset();
}

void storeSample(const WrFrame& f, int dirTrue) {
  time_t now = nowEpoch();
  uint32_t m = now / 60;
  if (curMin == 0) {
    curMin = m; mtrk.cur = m; curHour = m / 60;
    // After a reboot the hour that was in progress is rebuilt from the minute records already on flash,
    // so the hourly archive does not get a short, partial-hour value.
    if (K == 1) {
      File hf = LittleFS.open(MIN_FILE, "r");
      if (hf) {
        for (uint32_t mm = curHour * 60; mm < m; mm++) {
          Rec rr;
          hf.seek((mm % N_MIN) * sizeof(Rec), SeekSet);
          if (hf.read((uint8_t*)&rr, sizeof(rr)) == sizeof(rr) && rr.t / 60 == mm) hourAdd(rr);
        }
        hf.close();
      }
    }
  }
  switch (mtrk.advance(m)) {
    case 1: flushMinute(); curMin = m; break;
    case 2: accM.reset(); pend = decltype(pend)(); curMin = m; break;  // big clock jump: the partial minute / period would carry a wrong stamp
    default: break;                                                       // same minute, or sub-2-minute clock jitter: keep accumulating
  }
  float spd = f.inst.speed;
  // gust: max of the instant sample and the WR-01 custom-period peak (default 60 s), if plausible
  float g = spd;
  float ref = spd;
  if (f.has2m && f.p2m.speed > ref) ref = f.p2m.speed;
  if (f.has10m && f.p10m.speed > ref) ref = f.p10m.speed;
  if (f.hasCustom && f.custom.speed > ref) ref = f.custom.speed;
  if (f.hasCustom && gustPlausible(f.custom.gust, ref)) g = max(g, f.custom.gust);
  if (!avgPlausible(spd)) spd = -1;                       // belt and braces: wr01.cpp already filters
  if (g >= 0 && !gustPlausible(g, ref)) g = spd >= 0 ? spd : -1;
  if (spd >= 0) {
    accM.sum += spd; accM.n++;
    if (g >= 0) accM.mx = max(accM.mx, g); accM.mn = min(accM.mn, spd);
  }
  if (dirTrue >= 0) {
    accM.sx += sin(dirTrue * PI / 180); accM.sy += cos(dirTrue * PI / 180); accM.nd++;
  }
  // rain: confirmed deltas of the WR-01 running total (see rain_acc.h)
  if (f.hasRain && f.rainTotal >= 0) {
    RainDelta ev = rainAccept(rainAcc, f.rainTotal, cfg.rainPerTip);
    rs.today = rainAcc.today;
    rs.tipsToday = rainAcc.tipsToday;
    rs.tipSeq = rainAcc.seq;
    if (ev.ev && ev.ev[0] && ev.ev[0] != 'h')  // skip the common "hold"
      Serial.printf("[rain] %s total=%.2f last=%.2f add=%.2f today=%.2f\n",
                    ev.ev, f.rainTotal, rainAcc.last, ev.add, rainAcc.today);
    if (ev.add > 0.001f) {
      accM.rain += ev.add;
      tipPush((uint32_t)now, ev.add);
      dirty = true;
      refreshRate();
    }
  }
  int32_t di = localDay(now);
  if (di != dayIdx) {
    if (dayIdx >= 0) { rainAcc.today = 0; rainAcc.tipsToday = 0; rs.today = 0; rs.tipsToday = 0; }
    dayIdx = di;
    recomputeToday();
    dirty = true;
  }
}

static float angDiff(float a, float b) { float d = fmodf(a - b + 540.0f, 360.0f) - 180.0f; return d; }

static void meanDir(int fromAgo, int toAgo, float& dir, bool& ok, bool incNow = false) {
  double sx = 0, sy = 0; int n = 0;
  if (incNow && fromAgo <= 0 && accM.nd) {
    sx += accM.sx; sy += accM.sy; n += accM.nd;
  } else if (incNow && fromAgo <= 1 && accM.nd) {
    sx += accM.sx; sy += accM.sy; n += accM.nd;
  }
  for (int i = 0; i < recentCount; i++) {
    int age = recentCount - i;  // 1 = newest flushed minute
    if (age < fromAgo || age > toAgo) continue;
    const Rec& r = recent[(recentHead - recentCount + i + 60) % 60];
    if (r.dir == 0xFFFF) continue;
    sx += sin(r.dir * PI / 180); sy += cos(r.dir * PI / 180); n++;
  }
  ok = n > 0;
  dir = ok ? fmod(atan2(sx, sy) * 180 / PI + 360, 360) : 0;
}

static int flyWin() {
  int w = cfg.flyAvgMin;
  return (w == 5 || w == 10 || w == 15 || w == 20 || w == 30) ? w : 20;
}

static bool inWindow(int d) {
  if (cfg.dirMin <= cfg.dirMax) return d >= cfg.dirMin && d <= cfg.dirMax;
  return d >= cfg.dirMin || d <= cfg.dirMax;  // window crossing north
}

extern int wrApplyOffset(int dir);
#include "wr01.h"

static void computeTrend() {
  Trend t;
  const int W = flyWin();
  t.win = W;
  // regression over last 30 minute means; flyability stats over the last W minutes
  // of *station* records (plus the current partial minute). We no longer prefer the
  // WR-01's own 10-minute registers: those can disagree with the minute ring and a
  // single bad frame has been seen to report a 38 km/h "10-min gust" in 1 km/h air.
  int n = 0, nW = 0, ndW = 0;
  double sx = 0, sy = 0, sxx = 0, sxy = 0, dsx = 0, dsy = 0;
  float mxW = 0, mnW = 1e9, sumW = 0, sdW = 0;
  auto take = [&](float spd, float gust, float lull, int dir, float dsd, bool inW, bool inSlope, int slopeX) {
    if (inSlope && spd >= 0) { double x = slopeX, y = spd; sx += x; sy += y; sxx += x * x; sxy += x * y; n++; }
    if (!inW) return;
    if (spd >= 0) { sumW += spd; nW++; }
    if (gustPlausible(gust, spd >= 0 ? spd : -1.f)) mxW = max(mxW, gust);
    else if (spd >= 0) mxW = max(mxW, spd);
    if (lull >= 0 && lull < 1e8) mnW = min(mnW, lull);
    if (dir >= 0 && dir != 0xFFFF) {
      int d = ((dir % 360) + 360) % 360;  // 0 and 360 are both north
      dsx += sin(d * PI / 180); dsy += cos(d * PI / 180); ndW++; sdW += dsd;
    }
  };
  if (accM.n) {
    float mean = accM.sum / accM.n;
    int dir = -1;
    if (accM.nd) dir = (int)lroundf(atan2(accM.sx / accM.nd, accM.sy / accM.nd) * 180 / PI + 360) % 360;
    if (dir == 0 && accM.nd) dir = 360;
    take(mean, accM.mx, accM.mn, dir, 0, true, true, 0);
  }
  for (int i = 0; i < recentCount; i++) {
    int age = recentCount - i;  // 1 = newest flushed minute
    const Rec& r = recent[(recentHead - recentCount + i + 60) % 60];
    if (!r.n) continue;
    take(r.spd / 100.0f, r.gust / 100.0f, r.lull / 100.0f, r.dir, r.dsd, age <= W, age <= 30, -age);
  }
  if (n >= 5) { double den = n * sxx - sx * sx; if (den > 0) t.slope = (n * sxy - sx * sy) / den * 10; }
  t.avg10 = nW ? sumW / nW : -1;
  t.gust10 = nW && mxW > 0 ? mxW : (nW ? t.avg10 : -1);
  t.lull10 = nW && mnW < 1e8 ? mnW : -1;
  t.dir10 = ndW ? (int)lroundf(atan2(dsx, dsy) * 180 / PI + 360) % 360 : -1;
  t.dirSd = ndW ? sdW / ndW : 0;
  if (t.avg10 > 0.3f && t.gust10 > 0) t.gustFactor = t.gust10 / t.avg10;
  float dNew, dOld; bool okN, okO;
  meanDir(1, W, dNew, okN, true); meanDir(W + 1, 2 * W, dOld, okO, false);
  if (okN && okO) t.dirChange = angDiff(dNew, dOld);
  // flyability (km/h limits) — same numbers as the live tiles and the breakdown
  if (wrLinkOk() && t.avg10 >= 0 && t.dir10 >= 0) {
    float a = t.avg10 * 3.6f, g = max(t.gust10, t.avg10) * 3.6f, l = (t.lull10 >= 0 ? t.lull10 : t.avg10) * 3.6f;
    int score = 2; String why;
    auto fail = [&](const String& s) { score = 0; why += s + "; "; };
    auto warn = [&](const String& s) { if (score > 1) score = 1; why += s + "; "; };
    if (!inWindow(t.dir10)) fail("direction " + String(t.dir10) + "\xC2\xB0 outside window " + String(cfg.dirMin) + "-" + String(cfg.dirMax));
    if (a < cfg.flyMin) (a < cfg.flyMin * 0.75f ? fail("too light") : warn("light"));
    if (a > cfg.flyMax) fail("too strong"); else if (a > cfg.flyMax * 0.85f) warn("near max wind");
    if (g > cfg.flyGustMax) fail("gusts too strong"); else if (g > cfg.flyGustMax * 0.85f) warn("gusty");
    if (g - l > cfg.flyGustSpread) fail("gust spread " + String(g - l, 0) + " km/h"); else if (g - l > cfg.flyGustSpread * 0.8f) warn("turbulent");
    if (t.slope * 3.6f > 4) warn("wind increasing");
    t.fly = score;
    t.why = why.length() ? why.substring(0, why.length() - 2) : "within limits";
  } else { t.fly = -1; t.why = "no data"; }
  tr = t;
}

void storeLoop() {
  // close minutes even without samples (e.g. link down) so time keeps moving
  uint32_t m = nowEpoch() / 60;
  if (curMin) {
    int a = mtrk.advance(m);
    if (a == 1) { flushMinute(); curMin = m; }
    else if (a == 2) { accM.reset(); pend = decltype(pend)(); curMin = m; }
  }
  // 10-minute rain rate in mm/h from minute records + current minute
  if (millis() - lastTrend > 2000) {
    lastTrend = millis();
    refreshRate();
    int32_t di = localDay(nowEpoch());
    if (di != dayIdx) { if (dayIdx >= 0) { rainAcc.today = 0; rainAcc.tipsToday = 0; rs.today = 0; rs.tipsToday = 0; } dayIdx = di; recomputeToday(); dirty = true; }
    computeTrend();
  }
  if (pqn && millis() - pqFirstMs >= FLUSH_EVERY_MS) flushQueue();
  if (millis() - lastStateSave > (dirty ? 60000UL : 300000UL)) saveState();
}

// Capacity report for the Storage card / download page.
void storeCapacity(JsonObject o) {
  uint32_t perRecMin = K;
  uint32_t minDays = N_MIN * perRecMin / 1440UL;
  o["recBytes"] = (uint32_t)sizeof(Rec);
  o["intMin"] = K;
  o["minSlots"] = N_MIN;
  o["minBytes"] = (uint32_t)(N_MIN * sizeof(Rec));
  o["minDays"] = minDays;
  o["hrSlots"] = N_HR;
  o["hrBytes"] = (uint32_t)(N_HR * sizeof(Rec));
  o["hrDays"] = (uint32_t)(N_HR / 24UL);
  o["flushMin"] = K > 1 ? 0 : (uint32_t)(FLUSH_EVERY_MS / 60000UL);
  o["pending"] = pqn;
  uint32_t now = (uint32_t)nowEpoch();
  uint32_t ringSpan = N_MIN * perRecMin * 60UL, res = 60UL * perRecMin, hrSpan = N_HR * 3600UL;
  bool minFull = oldestMinT && now >= oldestMinT + ringSpan;
  bool hrFull = oldestHrT && now >= oldestHrT + hrSpan;
  // once a ring has wrapped, the oldest surviving record is one ring-length behind "now"
  o["oldestMin"] = minFull ? (now / res) * res - (N_MIN - 1) * res : oldestMinT;
  o["oldestHr"] = hrFull ? (now / 3600UL) * 3600UL - (N_HR - 1) * 3600UL : oldestHrT;
  o["minFull"] = minFull;
  o["hrFull"] = hrFull;
  o["minFullAt"] = oldestMinT ? oldestMinT + ringSpan : 0;      // when the minute ring first wraps (oldest then gets overwritten)
  o["hrFullAt"] = oldestHrT ? oldestHrT + hrSpan : 0;
}

size_t storeMinuteCount() { return recentCount; }

void storeWindow(int W, WinKmh& o) {
  o = WinKmh();
  if (W < 1) W = 1;
  if (W > 60) W = 60;
  uint32_t now = (uint32_t)nowEpoch();
  int n = 0, nd = 0; double sum = 0, sq = 0, dx = 0, dy = 0; float mx = -1, mn = 1e9;
  for (int age = 1; age <= W && age <= recentCount; age++) {
    const Rec& r = recent[(recentHead - age + 60) % 60];
    if (!r.n) continue;
    if (timeValid() && r.t && now > r.t + (uint32_t)(W + 3) * 60) continue;  // stale (station was down)
    float s = r.spd * 0.036f, g = r.gust * 0.036f, l = r.lull * 0.036f;
    sum += s; sq += (double)s * s; n++;
    mx = max(mx, gustPlausible(r.gust / 100.0f, r.spd / 100.0f) ? g : s);
    mn = min(mn, l);
    if (r.dir != 0xFFFF) { int d = r.dir % 360; dx += sin(d * PI / 180); dy += cos(d * PI / 180); nd++; }
  }
  o.minutes = n;
  if (!n) return;
  o.avg = sum / n;
  double var = sq / n - (double)o.avg * o.avg;
  o.sd = var > 0 ? sqrt(var) : 0;
  o.gust = mx; o.lull = mn < 1e8 ? mn : -1;
  o.dir = nd ? (int)lroundf(atan2(dx, dy) * 180 / PI + 360) % 360 : -1;
}

// ---------------- history streaming ----------------
struct Bucket {
  double sum = 0, sx = 0, sy = 0; float mx = 0, mn = 1e9, rain = 0; uint32_t n = 0, nd = 0;
};

static float conv(float ms, const String& u) {
  if (u == "kts") return ms * 1.943844f;
  if (u == "mph") return ms * 2.236936f;
  if (u == "ms") return ms;
  return ms * 3.6f;
}

void storeStreamHistory(WebSrv& srv, uint32_t from, uint32_t to, int maxPts, bool csv, const String& units,
                        bool forceHourly, bool attachment) {
  if (to <= from) to = from + 3600;
  uint32_t span = to - from;
  bool hourly = forceHourly || span > (uint32_t)N_MIN * K * 60UL;
  uint32_t res = hourly ? 3600 : 60 * K;
  uint32_t nSlots = hourly ? N_HR : N_MIN;
  const char* path = hourly ? HR_FILE : MIN_FILE;
  if (maxPts < 10) maxPts = 10;
  if (maxPts > 30000) maxPts = 30000;
  uint32_t step = ((span / res + maxPts - 1) / maxPts) * res;
  if (step < res) step = res;
  srv.setContentLength(CONTENT_LENGTH_UNKNOWN);
  if (csv) {
    srv.sendHeader("Content-Disposition", "attachment; filename=\"wind-history.csv\"");
    srv.send(200, "text/csv", "");
    String u = units == "kts" ? "kts" : units == "mph" ? "mph" : units == "ms" ? "m_s" : "kmh";
    srv.sendContent("time_local,epoch_utc,wind_avg_" + u + ",gust_" + u + ",lull_" + u + ",dir_deg_true,dir_sd_deg,rain_mm\n");
  } else {
    if (attachment) srv.sendHeader("Content-Disposition", "attachment; filename=\"wind-history.json\"");
    srv.send(200, "application/json", "");
    char hdr[260];
    snprintf(hdr, sizeof(hdr), "{\"format\":\"sedgefield-wind-v1\",\"units\":\"m/s,mm,deg\",\"from\":%lu,\"to\":%lu,\"step\":%lu,\"res\":%lu,\"cols\":[\"t\",\"s\",\"g\",\"l\",\"d\",\"r\",\"sd\"],\"rows\":[",
             (unsigned long)from, (unsigned long)to, (unsigned long)step, (unsigned long)res);
    srv.sendContent(hdr);
  }
  File f = LittleFS.open(path, "r");
  String chunk;
  chunk.reserve(1400);
  bool first = true;
  Rec buf[32];
  uint32_t i0 = from / res, i1 = to / res;
  Bucket b; uint32_t bStart = (from / step) * step; double sdSum = 0;
  auto emit = [&]() {
    if (b.n || b.rain > 0) {
      int dir = b.nd ? ((int)lround(atan2(b.sx, b.sy) * 180 / PI + 360)) % 360 : -1;
      float mean = b.n ? b.sum / b.n : 0;
      char row[160];
      if (csv) {
        time_t lt = bStart + cfg.tzOffsetMin * 60;
        struct tm tmv; gmtime_r(&lt, &tmv);
        char ts[24]; strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M", &tmv);
        snprintf(row, sizeof(row), "%s,%lu,%.1f,%.1f,%.1f,%s,%.0f,%.2f\n", ts, (unsigned long)bStart,
                 conv(mean, units), conv(b.mx, units), conv(b.mn > 1e8 ? 0 : b.mn, units),
                 dir >= 0 ? String(dir).c_str() : "", b.nd ? sdSum / b.nd : 0.0, b.rain);
      } else {
        snprintf(row, sizeof(row), "%s[%lu,%.2f,%.2f,%.2f,%d,%.2f,%.0f]", first ? "" : ",", (unsigned long)bStart,
                 mean, b.mx, b.mn > 1e8 ? 0 : b.mn, dir, b.rain, b.nd ? sdSum / b.nd : 0.0);
      }
      first = false;
      chunk += row;
      if (chunk.length() > 1200) { srv.sendContent(chunk); chunk = ""; }
    }
    b = Bucket(); sdSum = 0;
  };
  for (uint32_t i = i0; f && i <= i1;) {
    // read a contiguous run of slots
    uint32_t slot = i % nSlots;
    uint32_t cnt = min<uint32_t>(32, min<uint32_t>(i1 - i + 1, nSlots - slot));
    f.seek(slot * sizeof(Rec), SeekSet);
    size_t got = f.read((uint8_t*)buf, cnt * sizeof(Rec)) / sizeof(Rec);
    for (size_t k = 0; k < got; k++, i++) {
      Rec rOv;
      if (!hourly && pqn && pqFind(i % nSlots, rOv)) buf[k] = rOv;  // not yet written to flash
      Rec r = buf[k];
      if (r.t / res != i) continue;  // empty / stale slot
      { uint16_t a = r.spd, g = r.gust, l = r.lull; if (r.n && !sanitizeStored(a, g, l)) r.n = 0; else { r.gust = g; r.lull = l; } }   // junk average: drop the wind part, keep rain
      uint32_t bs = (r.t / step) * step;
      if (bs != bStart) { emit(); bStart = bs; }
      if (r.n) {
        float s = r.spd / 100.0f;
        b.sum += s * (hourly ? 1 : 1); b.n++;
        b.mx = max(b.mx, r.gust / 100.0f); b.mn = min(b.mn, r.lull / 100.0f);
      }
      if (r.dir != 0xFFFF) { b.sx += sin(r.dir * PI / 180); b.sy += cos(r.dir * PI / 180); b.nd++; sdSum += r.dsd; }
      b.rain += r.rain / 100.0f;
    }
    if (!got) break;
    yield();
  }
  emit();
  if (f) f.close();
  if (!csv) chunk += "]}";
  if (chunk.length()) srv.sendContent(chunk);
  srv.sendContent("");
}

// Wipe stored history and/or rain accumulators (Clear Data menu).
void storeClear(bool history, bool rain) {
  if (history) {
    pqn = 0; oldestMinT = oldestHrT = 0;
    LittleFS.remove(MIN_FILE); LittleFS.remove(HR_FILE);
    ensureRing(MIN_FILE, N_MIN); ensureRing(HR_FILE, N_HR);
    recentHead = recentCount = 0; accM.reset(); pend = decltype(pend)();
    hSum = hSx = hSy = hSdSum = 0; hMx = 0; hMn = 1e9; hRain = 0; hN = hNd = 0;
  }
  if (rain) {
    rainAcc.today = 0; rainAcc.tipsToday = 0; // keep rainAcc.last so we do not re-add the WR-01 total
    rs.today = rs.rate = rs.d7 = rs.d30 = 0; rs.tipsToday = 0; rs.lastTip = 0;
    accM.rain = 0; hRain = 0; tipN = 0; tipHead = 0; lastTipEpoch = 0;
  }
  if (history) refreshLongRain();
  saveState();
}
