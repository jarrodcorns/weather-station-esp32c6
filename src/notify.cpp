#include "notify.h"
#include "notify_logic.h"
#include "settings.h"
#include "store.h"
#include "netsvc.h"
#include "wr01.h"

struct Msg { String title, body; uint8_t prio = 3; const char* tags = ""; uint16_t seq = 0; uint8_t tries = 0; uint32_t at = 0; };
static const uint8_t QMAX = 4;
static Msg q[QMAX];
static uint8_t qn = 0;
static uint16_t seqNext = 1;
static struct { uint16_t seq = 0; int ntfy = 0, tg = 0; bool ok = false; uint32_t at = 0; String err; } last;
static uint32_t sentCount = 0, dropCount = 0, nextTryMs = 0;
static Cooldown cdGust, cdWind;
static int32_t flyLastDay[6] = {-1, -1, -1, -1, -1, -1};

static bool haveNtfy() { return cfg.ntfyTopic.length() > 0; }
static bool haveTg() { return cfg.tgToken.length() > 0 && cfg.tgChat.length() > 0; }

static uint16_t enqueue(const String& title, const String& body, uint8_t prio, const char* tags) {
  if (!haveNtfy() && !haveTg()) return 0;
  if (qn >= QMAX) {  // drop the oldest; the newest event is the most useful
    for (uint8_t i = 1; i < QMAX; i++) q[i - 1] = q[i];
    qn--; dropCount++;
  }
  Msg& m = q[qn++];
  m = Msg();
  m.title = title; m.body = body; m.prio = prio; m.tags = tags; m.seq = seqNext++; m.at = millis();
  if (!seqNext) seqNext = 1;
  Serial.printf("[notify] queued #%u %s\n", m.seq, title.c_str());
  return m.seq;
}

static String site() { return cfg.siteName.length() ? cfg.siteName : String("Weather station"); }

void notifyAdmin(const char* kind, const String& detail) {
  if (!cfg.nOn || !cfg.nAdmin) return;
  String k = kind;
  if (k == "ok") enqueue(site() + ": admin signed in", detail, 3, "unlock");
  else if (k == "lock") enqueue(site() + ": admin LOCKED for 30 min", "5 wrong admin passwords. " + detail, 5, "rotating_light,lock");
  else enqueue(site() + ": wrong admin password", detail, 4, "warning");
}

uint16_t notifyTest(String& err) {
  if (!haveNtfy() && !haveTg()) { err = "Set an ntfy topic or a Telegram bot token and chat id first (and Save)."; return 0; }
  String b = "Test from " + site() + " (fw " FW_VERSION "). Heap " + String(ESP.getFreeHeap()) + " B.";
  return enqueue(site() + ": test notification", b, 3, "white_check_mark");
}

static int sendNtfy(const Msg& m) {
  String url = cfg.ntfyUrl + "/" + cfg.ntfyTopic;
  String h = "Title: " + m.title + "\r\nPriority: " + String(m.prio) + "\r\n";
  if (m.tags && *m.tags) h += String("Tags: ") + m.tags + "\r\n";
  return netPost(url, m.body, "text/plain; charset=utf-8", h);
}

static int sendTg(const Msg& m) {
  JsonDocument d;
  d["chat_id"] = cfg.tgChat;
  d["text"] = m.title + "\n" + m.body;
  d["disable_web_page_preview"] = true;
  String b; serializeJson(d, b);
  return netPost("https://api.telegram.org/bot" + cfg.tgToken + "/sendMessage", b, "application/json");
}

static String verdictName(int f) { return f == 2 ? "GO" : f == 1 ? "MARGINAL" : f == 0 ? "NO-GO" : "UNKNOWN"; }

static void evaluate() {
  if (!cfg.nOn) return;
  uint32_t nowS = millis() / 1000UL;
  uint32_t cool = (uint32_t)cfg.nCoolMin * 60UL;
  // gust over X km/h (last 2 completed minutes, plausibility-filtered like the live tiles)
  if (cfg.nGust && wrLinkOk()) {
    WinKmh w; storeWindow(2, w);
    if (w.minutes && w.gust > cfg.nGustKmh && cdGust.ready(nowS, cool)) {
      cdGust.fired(nowS);
      enqueue(site() + ": gust " + String(w.gust, 0) + " km/h",
              "Gust " + String(w.gust, 0) + " km/h (limit " + String(cfg.nGustKmh, 0) + "), average " + String(w.avg, 0) +
              " km/h" + (w.dir >= 0 ? " from " + String(w.dir) + "\xC2\xB0" : String("")) + ".", 4, "dash");
    }
  }
  // constant wind in range and sector
  if (cfg.nWind && wrLinkOk()) {
    WinKmh w; storeWindow(cfg.nWindWin, w);
    WindRule r{cfg.nWindMin, cfg.nWindMax, cfg.nDirFrom, cfg.nDirTo, cfg.nWindWin, cfg.nWindSd, cfg.nWindSpread};
    if (windRuleMatch(w, r) && cdWind.ready(nowS, cool)) {
      cdWind.fired(nowS);
      enqueue(site() + ": steady " + String(w.avg, 0) + " km/h from " + String(w.dir) + " deg",
              String(cfg.nWindWin) + "-min average " + String(w.avg, 1) + " km/h from " + String(w.dir) + "\xC2\xB0 (sector " +
              String(cfg.nDirFrom) + "-" + String(cfg.nDirTo) + "\xC2\xB0), std-dev " + String(w.sd, 1) + ", gust " +
              String(w.gust, 0) + " / lull " + String(w.lull, 0) + " km/h.", 4, "wind_face");
    }
  }
  // flyability verdict at chosen local times
  if (cfg.nFly && timeValid()) {
    int times[6]; int n = parseTimes(cfg.nFlyTimes.c_str(), times, 6);
    int32_t local = (int32_t)nowEpoch() + cfg.tzOffsetMin * 60;
    int32_t day = local / 86400; int mod = (local % 86400) / 60;
    int i = dueTime(mod, day, times, n, flyLastDay);
    if (i >= 0) {
      flyLastDay[i] = day;
      const Trend& t = trend();
      String b;
      if (t.fly < 0) b = "No wind data from the WR-01 right now.";
      else {
        b = String(t.win) + "-min: " + String(t.avg10 * 3.6f, 0) + " km/h from " + String(t.dir10) + "\xC2\xB0, gust " +
            String(t.gust10 * 3.6f, 0) + " km/h.";
        if (t.why.length()) b += " " + t.why;
      }
      char hm[6]; snprintf(hm, sizeof(hm), "%02d:%02d", times[i] / 60, times[i] % 60);
      enqueue(site() + " " + hm + ": " + verdictName(t.fly), b, t.fly == 2 ? 4 : 3, t.fly == 2 ? "parachute,green_circle" : "parachute");
    }
  }
}

void notifyLoop() {
  static uint32_t lastEval = 0;
  if (millis() - lastEval > 15000UL) { lastEval = millis(); evaluate(); }
  if (!qn || (int32_t)(millis() - nextTryMs) < 0) return;
  Msg& m = q[0];
  bool expired = millis() - m.at > 15UL * 60UL * 1000UL;  // don't deliver stale news after a long outage
  if (!expired && !netOnline()) { nextTryMs = millis() + 10000; return; }
  int rn = 0, rt = 0;
  if (!expired) {
    uint32_t h0 = ESP.getFreeHeap();
    if (haveNtfy()) rn = sendNtfy(m);
    if (haveTg()) rt = sendTg(m);
    Serial.printf("[notify] #%u ntfy %d tg %d (heap before %u, after %u)\n", m.seq, rn, rt, h0, ESP.getFreeHeap());
  }
  bool okN = !haveNtfy() || (rn >= 200 && rn < 300), okT = !haveTg() || (rt >= 200 && rt < 300);
  bool retry = !expired && (!okN || !okT) && (rn == -2 || rt == -2 || rn == -3 || rt == -3) && ++m.tries < 3;
  if (retry) { nextTryMs = millis() + 20000; return; }
  last.seq = m.seq; last.ntfy = rn; last.tg = rt; last.ok = !expired && okN && okT; last.at = (uint32_t)nowEpoch();
  last.err = expired ? "expired (offline)" : (rn == -2 || rt == -2) ? "low memory or no internet client"
           : (rn == -3 || rt == -3) ? "could not connect" : (!okN || !okT) ? "server refused" : "";
  if (last.ok) sentCount++;
  for (uint8_t i = 1; i < qn; i++) q[i - 1] = q[i];
  qn--;
  q[qn] = Msg();
  nextTryMs = millis() + 2000;
}

void notifyStatus(JsonObject o) {
  o["on"] = cfg.nOn; o["ntfy"] = haveNtfy(); o["tg"] = haveTg();
  o["queued"] = qn; o["sent"] = sentCount; o["dropped"] = dropCount;
  o["online"] = netOnline(); o["timeOk"] = timeValid(); o["heap"] = ESP.getFreeHeap();
  JsonObject l = o["last"].to<JsonObject>();
  l["seq"] = last.seq; l["ok"] = last.ok; l["ntfy"] = last.ntfy; l["tg"] = last.tg; l["at"] = last.at; l["err"] = last.err;
}
