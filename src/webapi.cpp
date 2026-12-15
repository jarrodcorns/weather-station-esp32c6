#include "webapi.h"
#include "captive.h"
#include "settings.h"
#include "store.h"
#include "wr01.h"
#include "netsvc.h"
#include "pins.h"
#if defined(ESP8266)
#include <ESP8266WebServer.h>
#include <ArduinoOTA.h>
#include <ESP8266mDNS.h>
#include <flash_hal.h>
#else
#include "platform.h"
#include <ArduinoOTA.h>
#endif
#include "notify.h"
#include "notify_logic.h"
#if defined(ESP8266)
#include <ESP8266WiFi.h>
#include "platform.h"
#endif
#include <LittleFS.h>
#include <ArduinoJson.h>
#include "web_assets.h"

static bool aotaUp = false;   // ArduinoOTA started (lazily, see webLoop)
static WebSrv srv(80);
static bool rebootPending = false;
static uint32_t rebootAt = 0;

static void cors() { srv.sendHeader("Cache-Control", "no-store"); }
static void sendJson(const String& s, int code = 200) { cors(); srv.send(code, "application/json", s); }

// Short-lived admin sessions (RAM only). The dashboard stores the token, not the password.
static const int SESS_MAX = 3;
static const uint32_t SESS_IDLE_MS = 30UL * 60UL * 1000UL;
struct AdminSess { char tok[17]; uint32_t lastMs; };
static AdminSess sess[SESS_MAX];
// 5 wrong admin passwords on ANY path (sign-in pop-up, X-Auth/password API calls, /update basic auth, ArduinoOTA)
// lock password sign-in for 30 minutes. Sessions issued before the lock keep working (they were not guessed).
static Lockout lockout;
static String clientIp() { return srv.client().remoteIP().toString(); }
static void noteFail(const char* path) {
  bool nowLocked = lockout.fail(millis());
  int left = lockout.attemptsLeft(millis());
  Serial.printf("[auth] wrong admin password via %s from %s (%d left%s)\n", path, clientIp().c_str(), left, nowLocked ? ", LOCKED 30 min" : "");
  if (nowLocked) notifyAdmin("lock", String("Last try via ") + path + " from " + clientIp() + ".");
  else notifyAdmin("fail", String("Via ") + path + " from " + clientIp() + ", " + left + " attempt" + (left == 1 ? "" : "s") + " left.");
}
static String lockJson(const char* err) {
  uint32_t now = millis();
  String j = String("{\"error\":\"") + err + "\",\"locked\":" + (lockout.isLocked(now) ? "true" : "false") +
             ",\"retrySec\":" + String((lockout.remainMs(now) + 999) / 1000) + ",\"left\":" + String(lockout.attemptsLeft(now)) + "}";
  return j;
}

static String authProvided(JsonDocument* body) {
  String h = srv.header("X-Auth");
  if (h.length()) return h;
  if (srv.hasArg("auth")) return srv.arg("auth");
  if (body) {
    if (!(*body)["token"].isNull() && (*body)["token"].as<String>().length()) return (*body)["token"].as<String>();
    if (!(*body)["auth"].isNull() && (*body)["auth"].as<String>().length()) return (*body)["auth"].as<String>();
  }
  return "";
}
static bool passOk(const String& a) {
  return cfg.adminPass.length() && a == cfg.adminPass;
}
static int tokenSlot(const String& a, bool touch) {
  if (!a.length() || a.length() > 16) return -1;
  uint32_t now = millis();
  for (int i = 0; i < SESS_MAX; i++) {
    if (sess[i].tok[0] && a == sess[i].tok && (now - sess[i].lastMs) < SESS_IDLE_MS) {
      if (touch) sess[i].lastMs = now;
      return i;
    }
  }
  return -1;
}
static void sessClear() { memset(sess, 0, sizeof(sess)); }
static String sessIssue() {
  int slot = 0;
  uint32_t now = millis(), oldest = sess[0].lastMs;
  for (int i = 0; i < SESS_MAX; i++) {
    if (!sess[i].tok[0] || (now - sess[i].lastMs) >= SESS_IDLE_MS) { slot = i; break; }
    if (sess[i].lastMs < oldest) { oldest = sess[i].lastMs; slot = i; }
  }
  char tok[17];
  for (int i = 0; i < 8; i++) sprintf(tok + i * 2, "%02x", (unsigned)(platRandom() & 0xFF));
  tok[16] = 0;
  memcpy(sess[slot].tok, tok, 17);
  sess[slot].lastMs = now;
  return String(tok);
}
static uint32_t sessRemain(int slot) {
  if (slot < 0) return 0;
  uint32_t used = millis() - sess[slot].lastMs;
  return used < SESS_IDLE_MS ? (SESS_IDLE_MS - used) / 1000 : 0;
}
// Password check that feeds the lockout. Empty values and token-shaped values (an expired session)
// are not guesses and are not counted. While locked, even the right password is refused.
static bool passCheck(const String& a, const char* path) {
  if (!a.length()) return false;
  if (lockout.isLocked(millis())) return false;
  if (passOk(a)) { lockout.success(); return true; }
  if (!looksLikeToken(a.c_str())) noteFail(path);
  return false;
}
static bool authOk(JsonDocument* body = nullptr) {
  if (!cfg.adminPass.length()) return true;
  String a = authProvided(body);
  if (tokenSlot(a, true) >= 0) return true;
  return passCheck(a, "API");
}
static bool authed(JsonDocument* body = nullptr) {
  if (authOk(body)) return true;
  sendJson(lockJson(lockout.isLocked(millis()) ? "admin sign-in locked" : "admin password required"), 401);
  return false;
}

static void handleLogin() {
  JsonDocument b;
  deserializeJson(b, srv.arg("plain"));
  if (lockout.isLocked(millis())) { sendJson(lockJson("admin sign-in locked"), 429); return; }
  String pass = b["password"] | "";
  if (!pass.length()) pass = b["auth"] | "";
  if (!pass.length()) { sendJson(lockJson("enter the admin password"), 401); return; }
  if (passCheck(pass, "sign-in")) {
    String tok = sessIssue();
    notifyAdmin("ok", "From " + clientIp() + ".");
    sendJson("{\"ok\":true,\"token\":\"" + tok + "\",\"idleSec\":1800}");
    return;
  }
  sendJson(lockJson(lockout.isLocked(millis()) ? "admin sign-in locked" : "wrong password"), lockout.isLocked(millis()) ? 429 : 401);
}
// Public: lets the pop-up show attempts left / time remaining before the user types anything.
static void handleAuthState() { sendJson(lockJson("")); }
static void handleLogout() {
  int sl = tokenSlot(authProvided(nullptr), false);
  if (sl >= 0) sess[sl].tok[0] = 0;
  sendJson("{\"ok\":true}");
}
static void handleSession() {
  if (!cfg.adminPass.length()) { sendJson("{\"ok\":true,\"idleSec\":1800,\"remainSec\":1800}"); return; }
  int sl = tokenSlot(authProvided(nullptr), true);
  if (sl < 0 && !passCheck(authProvided(nullptr), "API")) { sendJson(lockJson("admin password required"), 401); return; }
  uint32_t rem = sl >= 0 ? sessRemain(sl) : 1800;
  sendJson("{\"ok\":true,\"idleSec\":1800,\"remainSec\":" + String(rem) + "}");
}

static float r2(float v) { return roundf(v * 100) / 100; }

// ---------------- captive portal ----------------
// (DNS side in captive.cpp) Phones probe a known URL after joining Wi-Fi. A phone we have NOT seen yet gets a redirect,
// so the OS opens the dashboard in its sign-in window. Once that phone has loaded the dashboard,
// its probes get the "success" answer the OS expects, so it keeps the Wi-Fi connected
// (no "no internet - disconnect?" drop). Clients are remembered by IP for 2 hours.
static void markSeen() { captiveMarkSeen(srv.client().remoteIP()); }
static bool wasSeen() { return captiveSeen(srv.client().remoteIP()); }
static bool isApClient() {
  IPAddress ip = srv.client().remoteIP();
  return ip[0] == 192 && ip[1] == 168 && ip[2] == 4;
}

static void portalRedirect() {
  if (!isApClient()) { srv.send(204); return; }  // never bounce STA / phone-hotspot clients to 192.168.4.1
  srv.sendHeader("Location", "http://192.168.4.1/", true);
  srv.sendHeader("Cache-Control", "no-store");
  srv.send(302, "text/html", "<a href='http://192.168.4.1/'>Open the wind dashboard</a>");
}
// type: 0 Android 204, 1 Apple, 2 Windows connecttest, 3 Windows ncsi, 4 Firefox
static void probe(int type) {
  if (!isApClient() || !cfg.captive) { srv.send(204); return; }
  if (!wasSeen()) { portalRedirect(); return; }
  if (!cfg.probeOnline) { srv.client().stop(); return; }   // phone-data mode: check fails -> "no internet", Wi-Fi kept
  srv.sendHeader("Cache-Control", "no-store");
  switch (type) {
    case 0: srv.send(204); break;
    case 1: srv.send(200, "text/html", "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>"); break;
    case 2: srv.send(200, "text/plain", "Microsoft Connect Test"); break;
    case 3: srv.send(200, "text/plain", "Microsoft NCSI"); break;
    default: srv.send(200, "text/plain", "success\n"); break;
  }
}

static void buildLive(String& out) {
  JsonDocument d;
  const WrFrame& f = wr.f;
  d["t"] = (uint32_t)nowEpoch();
  d["tv"] = timeValid();
  d["ts"] = timeSource();
  d["up"] = millis() / 1000;
  d["ok"] = wrLinkOk();
  d["age"] = wr.lastFrameMs ? (millis() - wr.lastFrameMs) / 1000 : -1;
  d["src"] = wr.kind == 'J' ? "json" : wr.kind == 'C' ? "csv" : wr.kind == 'M' ? "modbus" : "none";
  d["baud"] = wr.baud;
  d["frames"] = wr.frames;
  d["bad"] = wr.badLines;
  JsonObject w = d["w"].to<JsonObject>();
  w["s"] = r2(f.inst.speed);
  w["d"] = wrApplyOffset(f.inst.dir);
  w["draw"] = wr.rawDir;
  if (f.has2m) { w["s2"] = r2(f.p2m.speed); w["d2"] = wrApplyOffset(f.p2m.dir); w["g2"] = r2(f.p2m.gust); }
  if (f.has10m) { w["s10"] = r2(f.p10m.speed); w["d10"] = wrApplyOffset(f.p10m.dir); w["g10"] = r2(f.p10m.gust); }
  if (f.hasCustom) w["gc"] = r2(f.custom.gust);
  JsonObject r = d["r"].to<JsonObject>();
  const RainStats& rs = rainStats();
  r["h1"] = r2(f.rain1h); r["h24"] = r2(f.rain24h); r["tot"] = r2(f.rainTotal);
  r["today"] = r2(rs.today); r["rate"] = r2(rs.rate); r["d7"] = r2(rs.d7); r["d30"] = r2(rs.d30);
  r["last"] = f.lastRainMin == 0xFFFFFFFF ? -1 : (long)f.lastRainMin;
  r["tips"] = rs.tipsToday;
  r["seq"] = rs.tipSeq;
  r["lastTip"] = rs.lastTip;
  r["tipMm"] = cfg.rainPerTip;
  const Trend& t = trend();
  JsonObject tr = d["tr"].to<JsonObject>();
  tr["slope"] = r2(t.slope); tr["dchg"] = r2(t.dirChange); tr["gf"] = r2(t.gustFactor); tr["sd"] = r2(t.dirSd);
  tr["a10"] = r2(t.avg10); tr["g10"] = r2(t.gust10); tr["l10"] = r2(t.lull10); tr["d10"] = t.dir10;
  tr["fly"] = t.fly; tr["why"] = t.why; tr["win"] = t.win;
  d["alm"] = digitalRead(PIN_WR_ALM) == LOW;
  JsonObject n = d["net"].to<JsonObject>();
  n["sta"] = net.staOk; n["ip"] = net.staIp; n["rssi"] = net.staRssi; n["clients"] = net.apClients;
  n["staState"] = staPhaseName(); n["staSsid"] = cfg.staSsid; n["gw"] = net.staGw;
  n["inet"] = net.staInet; n["staErr"] = net.staErr;
  n["apIp"] = net.apUp ? WiFi.softAPIP().toString() : ""; n["apSsid"] = cfg.apSsid;
  n["ch"] = WiFi.channel(); n["mdns"] = cfg.hostname + ".local";
  n["wifiMode"] = wifiModeName(); n["apUp"] = net.apUp; n["apFallback"] = net.apFallback;
  n["apFallbackMsg"] = net.apFallbackMsg; n["excl"] = net.excl;
  n["staReconnects"] = net.staReconnects;
  n["staDiscReason"] = net.staDiscReason; n["staDiscReasonTxt"] = net.staDiscReasonTxt;
  n["gsm"] = net.gsmOn; n["reg"] = net.gsmReg; n["data"] = net.gsmData; n["csq"] = net.gsmCsq; n["op"] = net.gsmOp;
  n["gip"] = net.gsmIp; n["ginfo"] = net.gsmInfo;
  n["wx"] = net.wxFetched; n["wxErr"] = net.wxErr; n["upLast"] = net.upLast; n["upCode"] = net.upCode; n["upN"] = net.upCount;
  d["heap"] = ESP.getFreeHeap();
  serializeJson(d, out);
}

static void handleLive() {
  markSeen();
  String out; out.reserve(1400);
  buildLive(out);
  sendJson(out);
}

// ---- Server-Sent Events: push each WR-01 reading to <= 3 viewers (RAM: ~1 KB per client) ----
static const int SSE_MAX = 3;
static WiFiClient sse[SSE_MAX];
static uint32_t sseOk[SSE_MAX];
static uint32_t sseFrames = ~0u, sseLast = 0;

static int sseCount() { int n = 0; for (int i = 0; i < SSE_MAX; i++) if (sse[i] && sse[i].connected()) n++; return n; }
int webSseCount() { return sseCount(); }

static void ssePush(int only = -1) {
  String out; out.reserve(1500);
  out = "data: ";
  buildLive(out);
  out += "\n\n";
  for (int i = 0; i < SSE_MAX; i++) {
    if (only >= 0 && i != only) continue;
    if (!sse[i]) continue;
    if (!sse[i].connected()) { sse[i] = WiFiClient(); continue; }
    if (platAvailForWrite(sse[i]) >= (int)out.length()) {
      sse[i].write(out.c_str(), out.length());
      sseOk[i] = millis();
    } else if (millis() - sseOk[i] > 10000) {  // stuck/slow viewer: free its socket
      sse[i].stop(); sse[i] = WiFiClient();
    }
  }
}

static void handleStream() {
  markSeen();
  int slot = -1;
  for (int i = 0; i < SSE_MAX; i++) if (!sse[i] || !sse[i].connected()) { slot = i; break; }
  if (slot < 0 || ESP.getFreeHeap() < 9000) {  // viewer limit / low RAM -> client falls back to polling
    cors();
    srv.send(503, "application/json", "{\"error\":\"stream busy\"}");
    return;
  }
  WiFiClient c = srv.client();
  c.setNoDelay(true);
  c.print(F("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\nConnection: keep-alive\r\nX-Accel-Buffering: no\r\n\r\nretry: 3000\n\n"));
  sse[slot] = c;
  sseOk[slot] = millis();
  ssePush(slot);
}

static void sseLoop() {
  if (!sseCount()) return;
  uint32_t now = millis();
  if ((wr.frames != sseFrames && now - sseLast >= 250) || now - sseLast >= 1000) {
    sseFrames = wr.frames; sseLast = now;
    ssePush();
  } else if (now - sseLast >= 5000) {
    // comment keepalive so half-open viewers fail fast and EventSource retries
    const char* kb = ": keepalive\n\n";
    for (int i = 0; i < SSE_MAX; i++) {
      if (!sse[i]) continue;
      if (!sse[i].connected()) { sse[i] = WiFiClient(); continue; }
      if (platAvailForWrite(sse[i]) >= 16) sse[i].write(kb, 14);
      else if (millis() - sseOk[i] > 10000) { sse[i].stop(); sse[i] = WiFiClient(); }
    }
    sseLast = now;
  }
}

static uint32_t parseRange(const String& s) {
  if (!s.length()) return 86400;
  long v = s.toInt();
  char u = s[s.length() - 1];
  if (u == 'h') return v * 3600UL;
  if (u == 'd') return v * 86400UL;
  if (u == 'y') return v * 365UL * 86400UL;
  if (u == 'm') return v * 60UL;
  return v > 0 ? v : 86400;
}

static void handleHistory(bool csv) {
  uint32_t to = srv.hasArg("to") ? srv.arg("to").toInt() : nowEpoch();
  uint32_t from = srv.hasArg("from") ? srv.arg("from").toInt() : to - parseRange(srv.arg("range"));
  bool dl = srv.arg("download") == "1";
  // Chart JSON stays public (capped). CSV and full-resolution / attachment exports are admin-only.
  if (csv || dl) { if (!authed()) return; }
  int pts = srv.hasArg("points") ? srv.arg("points").toInt() : (dl || csv ? 30000 : 720);
  if (!dl && !csv && pts > 1500) pts = 1500;
  String units = srv.hasArg("units") ? srv.arg("units") : cfg.units;
  cors();
  storeStreamHistory(srv, from, to, pts, csv, units, srv.arg("res") == "hour", dl);
}

static void handleConfigGet() {
  String out;
  bool backup = srv.arg("backup") == "1";  // full backup incl. passwords (admin only)
  bool admin = authOk();
  if (backup) {
    if (!admin) { sendJson("{\"error\":\"admin password required\"}", 401); return; }
    srv.sendHeader("Content-Disposition", "attachment; filename=\"weather-station-settings.json\"");
  }
  cfg.toJson(out, backup, backup || admin);
  sendJson(out);
}

static void handleConfigPost() {
  JsonDocument b;
  deserializeJson(b, srv.arg("plain"));
  if (!authed(&b)) return;
  String oldPass = cfg.adminPass;
  String err;
  bool reboot = cfg.fromJson(srv.arg("plain"), err);
  if (err.length()) { sendJson("{\"error\":\"" + err + "\"}", 400); return; }  // nothing was changed
  if (!cfg.save()) { sendJson("{\"error\":\"could not write config\"}", 500); return; }
  if (cfg.adminPass != oldPass) sessClear();
  netRequestWeather();
  // Network/link changes are applied by restarting (AP comes back with the new SSID/password)
  sendJson(String("{\"ok\":true,\"reboot\":") + (reboot ? "true" : "false") + ",\"apSsid\":\"" + cfg.apSsid + "\"}");
  if (reboot) { storeFlush(); rebootPending = true; rebootAt = millis() + 1500; }
}

static void handleTime() {
  JsonDocument b;
  deserializeJson(b, srv.arg("plain"));
  uint32_t t = b["t"] | 0;
  // Automatic: accept the phone's clock only when we have no better source.
  // Manual "Set time" (force + admin password) always wins.
  bool force = b["force"] | false;
  bool used = false;
  if (force) { if (!authed(&b)) return; setEpoch(t, "manual"); used = t > 1700000000; }
  else if (t > 1700000000 && (!timeValid() || String(timeSource()) == "browser")) { setEpoch(t, "browser"); used = true; }
  sendJson(String("{\"used\":") + (used ? "true" : "false") + "}");
}

static void handleWr01() {
  JsonDocument b;
  deserializeJson(b, srv.arg("plain"));
  if (!authed(&b)) return;
  JsonDocument out;
  JsonArray arr = out["replies"].to<JsonArray>();
  // either {"cmd":"?20"} or {"cmds":["!20=32","!19=1","!1000=1000"]}
  if (b["cmds"].is<JsonArray>()) {
    for (JsonVariant c : b["cmds"].as<JsonArray>()) {
      JsonObject o = arr.add<JsonObject>();
      o["cmd"] = c.as<String>(); o["reply"] = wrCommand(c.as<String>(), 900);
    }
  } else {
    JsonObject o = arr.add<JsonObject>();
    o["cmd"] = b["cmd"].as<String>(); o["reply"] = wrCommand(b["cmd"].as<String>(), 1500);
  }
  String s; serializeJson(out, s);
  sendJson(s);
}

static void handleWeatherGet() {
  File f = LittleFS.open("/wx.json", "r");
  if (!f) { sendJson("{\"error\":\"no cached forecast\"}", 404); return; }
  if (!net.wxFetched) { File t = LittleFS.open("/wx.t", "r"); if (t) { net.wxFetched = t.readString().toInt(); t.close(); } }
  cors();
  srv.sendHeader("X-Fetched", String(net.wxFetched));
  srv.streamFile(f, "application/json");
  f.close();
}

static void handleWeatherPost() {
  // posted by a phone that fetched Open-Meteo over its mobile data; ?t= is when it was fetched
  bool ok = netStoreWeather(srv.arg("plain"), strtoul(srv.arg("t").c_str(), nullptr, 10));
  sendJson(ok ? "{\"ok\":true}" : "{\"ok\":false}", ok ? 200 : 400);
}

static void handleStorage() {
  if (!authed()) return;
  FSInfo fi; platFsInfo(fi);
  JsonDocument d;
  d["total"] = fi.totalBytes; d["used"] = fi.usedBytes;
  d["minuteDays"] = 14; d["hourDays"] = 731;
  storeCapacity(d["hist"].to<JsonObject>());
  storeBoots(d["boots"].to<JsonArray>(), 8);
  String s; serializeJson(d, s); sendJson(s);
}

static void handleStatus() {
  if (!authed()) return;
  FSInfo fi; platFsInfo(fi);
  JsonDocument d;
  d["fw"] = FW_VERSION;
#if defined(ESP32)
  d["chipModel"] = PLAT_CHIP; d["board"] = PLAT_BOARD;
#endif
 d["built"] = __DATE__ " " __TIME__;
#ifdef ENABLE_GSM
  d["gsmBuild"] = true;
#endif
  extern uint32_t diagLoopMaxMs, diagSlowCount; extern char diagSlowStage[12];
  d["loopMaxMs"] = diagLoopMaxMs; d["slowStage"] = diagSlowStage; d["slowCount"] = diagSlowCount; d["aota"] = aotaUp;
  d["up"] = millis() / 1000; d["reset"] = platResetReason();
  d["heap"] = ESP.getFreeHeap(); d["maxBlock"] = platMaxBlock(); d["frag"] = platHeapFrag();
  d["chip"] = platChipId(); d["flash"] = platFlashSize(); d["sketch"] = ESP.getSketchSize(); d["sketchFree"] = ESP.getFreeSketchSpace();
  d["cpu"] = ESP.getCpuFreqMHz();
  d["fsTotal"] = fi.totalBytes; d["fsUsed"] = fi.usedBytes;
  d["apSsid"] = cfg.apSsid; d["apIp"] = WiFi.softAPIP().toString(); d["clients"] = WiFi.softAPgetStationNum(); d["ch"] = WiFi.channel();
  d["mac"] = WiFi.softAPmacAddress();
  d["sta"] = net.staOk; d["staSsid"] = cfg.staSsid; d["staIp"] = net.staIp; d["rssi"] = net.staRssi;
  d["staState"] = staPhaseName(); d["gw"] = net.staGw; d["inet"] = net.staInet; d["staErr"] = net.staErr;
  d["wifiMode"] = wifiModeName(); d["apUp"] = net.apUp; d["apFallback"] = net.apFallback;
  d["staReconnects"] = net.staReconnects; d["excl"] = net.excl;
  d["staDiscReason"] = net.staDiscReason; d["staDiscReasonTxt"] = net.staDiscReasonTxt;
  d["kaMiss"] = netKeepaliveMiss();
  {
    JsonArray da = d["disc"].to<JsonArray>();
    for (int i = 0; i < netDiscCount(); i++) {
      uint32_t up, ep, dur; uint16_t rs; int rssi; const char* tx;
      if (!netDiscGet(i, up, ep, rs, rssi, dur, tx)) break;
      JsonObject o = da.add<JsonObject>();
      o["up"] = up; o["t"] = ep; o["r"] = rs; o["txt"] = tx; o["rssi"] = rssi; o["dur"] = dur;
    }
  }
  d["mdns"] = cfg.hostname + ".local";
  if (!net.apUp) { d["apIp"] = ""; d["clients"] = 0; }
  d["gsm"] = net.gsmOn; d["gsmReg"] = net.gsmReg; d["gsmData"] = net.gsmData; d["csq"] = net.gsmCsq; d["op"] = net.gsmOp; d["ginfo"] = net.gsmInfo;
  d["t"] = (uint32_t)nowEpoch(); d["tv"] = timeValid(); d["ts"] = timeSource();
  d["link"] = wrLinkOk(); d["age"] = wr.lastFrameMs ? (long)((millis() - wr.lastFrameMs) / 1000) : -1;
  d["src"] = String(wr.kind ? wr.kind : '-'); d["baud"] = wr.baud; d["frames"] = wr.frames; d["bad"] = wr.badLines;
  d["vaneFault"] = wr.f.hasInst && wr.f.inst.dir == 0;  // manual p.15: 0 = invalid / vane unplugged
  d["alm"] = digitalRead(PIN_WR_ALM) == LOW;
  d["minutesInRam"] = storeMinuteCount();
  { String rr = platResetReason(); d["resetInfo"] = (rr == "Exception" || rr.indexOf("Watchdog") >= 0) ? platResetInfo().substring(0, 160) : String(""); }
  storeCapacity(d["hist"].to<JsonObject>());
  String s; serializeJson(d, s); sendJson(s);
}

static void handleClear() {
  JsonDocument b;
  deserializeJson(b, srv.arg("plain"));
  if (!authed(&b)) return;
  if (b["confirm"].as<String>() != "DELETE") { sendJson("{\"error\":\"type DELETE to confirm\"}", 400); return; }
  String what = b["what"] | "history";
  bool hist = what == "history" || what == "all", rain = what == "rain" || what == "all";
  storeClear(hist, rain);
  if (what == "all") { LittleFS.remove("/wx.json"); }
  String extra;
  if (b["wr01"] | false) extra = wrCommand("!1000=1", 800);  // WR-01 command register: 1 = reset rain count (manual p.12)
  sendJson("{\"ok\":true}");
}


static bool serveWeb(String uri) {
  if (!uri.length() || uri == "/") uri = "/index.htm";
  if (uri.endsWith("/")) uri += "index.htm";
  if (uri[0] == '/') uri.remove(0, 1);
  const WebAsset* a = findWebAsset(uri.c_str());
  if (a) {
    markSeen();
    srv.sendHeader("Content-Encoding", "gzip");
    srv.sendHeader("Cache-Control", "max-age=300");
    srv.send_P(200, a->mime, (PGM_P)a->data, a->len);
    return true;
  }
  String p = String("/www/") + uri;
  if (LittleFS.exists(p + ".gz")) p += ".gz";
  if (!LittleFS.exists(p)) return false;
  File f = LittleFS.open(p, "r");
  if (!f) return false;
  markSeen();
  srv.streamFile(f, "text/html");
  f.close();
  return true;
}

static void handleWifiScan() {
  if (!authed()) return;
  markSeen();
  const char* st = wifiScanState();
  bool refresh = srv.hasArg("refresh") ? srv.arg("refresh") == "1" : (strcmp(st, "idle") == 0);
  if (refresh && strcmp(st, "scanning") != 0) {
    wifiScanStart();
    st = wifiScanState();
  }
  JsonDocument d;
  d["state"] = st;
  d["note"] = PLAT_CHIP " is 2.4 GHz only; 5 GHz networks will not appear.";
  if (strcmp(st, "done") == 0) wifiScanFill(d["networks"].to<JsonArray>());
  String s; serializeJson(d, s); sendJson(s);
}

static void handleWifiSta() {
  JsonDocument b;
  deserializeJson(b, srv.arg("plain"));
  if (!authed(&b)) return;
  bool saveOnly = b["saveOnly"] | false;
  String ssid = b["ssid"] | "";
  String pass = b["pass"] | "";
  if (!wifiStaConnect(ssid, pass, saveOnly)) { sendJson("{\"error\":\"SSID required\"}", 400); return; }
  JsonDocument d;
  d["ok"] = true; d["saved"] = true; d["saveOnly"] = saveOnly;
  d["state"] = staPhaseName(); d["ssid"] = cfg.staSsid;
  String s; serializeJson(d, s); sendJson(s);
}

static void handleWifiForget() {
  JsonDocument b;
  deserializeJson(b, srv.arg("plain"));
  if (!authed(&b)) return;
  wifiStaForget();
  sendJson("{\"ok\":true}");
}

static void handleWifiMode() {
  markSeen();
  JsonDocument b;
  deserializeJson(b, srv.arg("plain"));
  if (!authed(&b)) return;
  String m = b["mode"] | "";
  if (!wifiModeSet(m)) { sendJson("{\"error\":\"mode must be both, ap, or sta\"}", 400); return; }
  JsonDocument d;
  d["ok"] = true;
  d["mode"] = wifiModeName();
  d["apUp"] = wifiApUp();
  d["staIp"] = net.staIp;
  d["apIp"] = "192.168.4.1";
  d["mdns"] = cfg.hostname + ".local";
  d["apSsid"] = cfg.apSsid;
  d["staSsid"] = cfg.staSsid;
  String s; serializeJson(d, s); sendJson(s);
}

static bool isOurHost() {
  String h = srv.hostHeader();
  return h.length() == 0 || h == WiFi.softAPIP().toString() || h == cfg.hostname + ".local" || h == cfg.hostname ||
         (net.staOk && h == net.staIp) || h.startsWith("192.168.4.1");
}

static void handleNotFound() {
  // Captive portal: OS connectivity checks to other hosts get redirected to the dashboard
  if (cfg.captive && isApClient() && !isOurHost()) {
    srv.sendHeader("Location", "http://192.168.4.1/", true);
    srv.send(302, "text/plain", "");
    return;
  }
  if (srv.uri().startsWith("/api/")) { sendJson("{\"error\":\"not found\"}", 404); return; }
  if (serveWeb(srv.uri()) || serveWeb("/index.htm")) return;
  srv.send(404, "text/plain", "Dashboard files missing");
}

// ---------------- OTA (HTTP upload) ----------------
// Replaces ESP8266HTTPUpdateServer so the upload uses the session token / lockout and verifies the MD5
// the browser computed. Flash layout 4m2m (eagle.flash.4m2m.ld): 0x000000-0x200000 is code space; the core writes
// the new image into the free space after the running sketch (ESP.getFreeSketchSpace(), ~1.3 MB with a 733 KB
// sketch) and the bootloader copies it over the old one on reboot.
// LittleFS (0x200000-0x3FA000) and EEPROM (0x3FB000) are not touched by a firmware upload.
static struct { bool authOk = false, fs = false, started = false; String err; size_t got = 0; uint32_t t0 = 0; } ota;
static size_t otaMaxSketch() { return (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000; }
static bool otaAuth() {
  if (!cfg.adminPass.length()) return true;
  String a = authProvided(nullptr);
  if (tokenSlot(a, true) >= 0) return true;
  if (lockout.isLocked(millis())) return false;
  if (srv.header("Authorization").length()) {           // curl -u admin:pass / old dashboard
    if (srv.authenticate("admin", cfg.adminPass.c_str())) { lockout.success(); return true; }
    noteFail("/update");
    return false;
  }
  return passCheck(a, "/update");
}
static void otaUploadChunk() {
  HTTPUpload& up = srv.upload();
  if (up.status == UPLOAD_FILE_START) {
    ota = decltype(ota)();
    ota.t0 = millis();
    ota.authOk = otaAuth();
    if (!ota.authOk) { ota.err = "auth"; return; }
    ota.fs = srv.arg("type") == "filesystem" || up.name == "filesystem";
    size_t declared = srv.arg("size").toInt();
    storeFlush();
#if defined(ESP8266)
    WiFiUDP::stopAll();
#endif
    bool ok;
    if (ota.fs) {
      size_t fsSize = platFsPartSize();
      if (declared && declared > fsSize) { ota.err = "filesystem image larger than the LittleFS partition"; return; }
      LittleFS.end();
      ok = Update.begin(fsSize, PLAT_U_FS);
    } else {
      size_t mx = otaMaxSketch();
      if (declared && declared > mx) { ota.err = "image " + String(declared) + " B is larger than the free OTA space " + String(mx) + " B"; return; }
      ok = Update.begin(mx, U_FLASH);
    }
    if (!ok) { ota.err = PLAT_UPDATE_ERR(); return; }
    String md5 = srv.arg("md5");
    if (md5.length() == 32) Update.setMD5(md5.c_str());
    ota.started = true;
    Serial.printf("[ota] upload %s %s (%u B declared, md5 %s)\n", ota.fs ? "filesystem" : "firmware", up.filename.c_str(), (unsigned)declared, md5.length() == 32 ? md5.c_str() : "none");
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (!ota.started || ota.err.length()) return;
    if (!ota.fs && ota.got == 0 && up.currentSize && up.buf[0] != 0xE9) { ota.err = "not an " PLAT_CHIP " firmware image (bad magic byte)"; Update.end(false); ota.started = false; return; }
    if (Update.write(up.buf, up.currentSize) != up.currentSize) { ota.err = PLAT_UPDATE_ERR(); return; }
    ota.got += up.currentSize;
  } else if (up.status == UPLOAD_FILE_END) {
    if (!ota.started || ota.err.length()) return;
    if (!Update.end(true)) ota.err = PLAT_UPDATE_ERR();
    Serial.printf("[ota] %u B in %lu ms: %s\n", (unsigned)ota.got, (unsigned long)(millis() - ota.t0), ota.err.length() ? ota.err.c_str() : "OK");
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    if (ota.started) Update.end(false);
    ota.err = "upload aborted";
  }
  delay(0);
}
static void otaUploadDone() {
  if (!ota.authOk) { sendJson(lockJson(lockout.isLocked(millis()) ? "admin sign-in locked" : "admin password required"), 401); return; }
  if (ota.err.length()) {
    if (ota.fs && !LittleFS.begin()) Serial.println("[ota] LittleFS remount failed");
    String e = ota.err; e.replace("\"", "'");
    sendJson("{\"error\":\"" + e + "\"}", 500); return;
  }
  if (!ota.started) { sendJson("{\"error\":\"no file received\"}", 400); return; }
  sendJson("{\"ok\":true,\"bytes\":" + String(ota.got) + ",\"md5\":\"" + Update.md5String() + "\"}");
  rebootPending = true; rebootAt = millis() + 1500;
}
static void handleOtaInfo() {
  if (!authed()) return;
  JsonDocument d;
  d["sketch"] = ESP.getSketchSize(); d["free"] = ESP.getFreeSketchSpace(); d["max"] = otaMaxSketch();
  d["md5"] = ESP.getSketchMD5(); d["flash"] = platFlashSize();
  d["fs"] = (uint32_t)platFsPartSize(); d["arduinoOta"] = true; d["host"] = cfg.hostname;
  d["fw"] = FW_VERSION;
  String o; serializeJson(d, o); sendJson(o);
}

// ---------------- ArduinoOTA (espota / PlatformIO "upload_protocol = espota") ----------------
// Password = admin password. A wrong password counts toward the lockout; while locked the OTA port is not serviced.
static void arduinoOtaBegin() {
  ArduinoOTA.setHostname(cfg.hostname.c_str());
  ArduinoOTA.setPort(8266);
  if (cfg.adminPass.length()) ArduinoOTA.setPassword(cfg.adminPass.c_str());
  ArduinoOTA.setRebootOnSuccess(true);
  ArduinoOTA.onStart([] { storeFlush(); if (ArduinoOTA.getCommand() == PLAT_U_FS) LittleFS.end(); Serial.println("[aota] start"); });
  ArduinoOTA.onError([](ota_error_t e) {
    Serial.printf("[aota] error %u\n", (unsigned)e);
    if (e == OTA_AUTH_ERROR) {
      bool nowLocked = lockout.fail(millis());
      if (nowLocked) notifyAdmin("lock", "Last try via ArduinoOTA.");
      else notifyAdmin("fail", "Via ArduinoOTA, " + String(lockout.attemptsLeft(millis())) + " attempts left.");
    }
  });
#if defined(ESP8266)
  ArduinoOTA.begin(false);   // mDNS is run by netsvc; advertise the OTA service there
  if (MDNS.isRunning()) MDNS.enableArduino(8266, cfg.adminPass.length() > 0);
#else
  ArduinoOTA.setMdnsEnabled(false);   // mDNS is run by netsvc; advertise the OTA service there
  ArduinoOTA.begin();
  MDNS.enableArduino(8266, cfg.adminPass.length() > 0);
#endif
  aotaUp = true;
}

// ---------------- notifications ----------------
static void handleNotifyTest() {
  JsonDocument b; deserializeJson(b, srv.arg("plain"));
  if (!authed(&b)) return;
  String err; uint16_t seq = notifyTest(err);
  if (!seq) { sendJson("{\"error\":\"" + err + "\"}", 400); return; }
  sendJson("{\"ok\":true,\"seq\":" + String(seq) + "}");
}
static void handleNotifyStatus() {
  if (!authed()) return;
  JsonDocument d; notifyStatus(d.to<JsonObject>());
  String o; serializeJson(d, o); sendJson(o);
}

void webBegin() {
#if defined(ESP8266)
  srv.collectHeaders("X-Auth", "Host", "Authorization");
#else
  static const char* hdrKeys[] = {"X-Auth", "Host", "Authorization"};
  srv.collectHeaders(hdrKeys, 3);
#endif
  // Steal the socket for SSE so the HTTP server does not later parse/close it (half-open / timeout).
#if defined(ESP8266)
  srv.addHook([](const String& method, const String& url, WiFiClient* client, ESP8266WebServer::ContentTypeFunction) -> ESP8266WebServer::ClientFuture {
    if (url == "/update" && method == "POST") storeFlush();   // pending minute records reach flash before an OTA
    if (url != "/api/stream") return ESP8266WebServer::CLIENT_REQUEST_CAN_CONTINUE;
    // Drain the rest of the request headers, then hand the client to handleStream via a temp bind.
    uint32_t t0 = millis();
    client->setTimeout(200);
    while (client->connected() && millis() - t0 < 400) {
      String line = client->readStringUntil('\n');
      if (line.length() <= 1 || line == "\r") break;
    }
    // Re-enter the existing handler by assigning the current client — we write on *client directly.
    int slot = -1;
    for (int i = 0; i < SSE_MAX; i++) if (!sse[i] || !sse[i].connected()) { slot = i; break; }
    if (slot < 0 || ESP.getFreeHeap() < 9000) {
      client->print(F("HTTP/1.1 503 Service Unavailable\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: 23\r\n\r\n{\"error\":\"stream busy\"}"));
      client->stop();
      return ESP8266WebServer::CLIENT_MUST_STOP;
    }
    client->setNoDelay(true);
    client->print(F("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\nConnection: keep-alive\r\nX-Accel-Buffering: no\r\n\r\nretry: 3000\n\n"));
    sse[slot] = *client;
    sseOk[slot] = millis();
    ssePush(slot);
    captiveMarkSeen(client->remoteIP());
    return ESP8266WebServer::CLIENT_IS_GIVEN;
  });
#endif
  srv.on("/api/live", HTTP_GET, handleLive);
  srv.on("/api/stream", HTTP_GET, handleStream);  // fallback if the hook is skipped
  // OS connectivity probes (paths are matched whatever the Host header says)
  srv.on("/generate_204", [] { probe(0); });            // Android / Chrome
  srv.on("/gen_204", [] { probe(0); });
  srv.on("/hotspot-detect.html", [] { probe(1); });     // iOS / macOS
  srv.on("/library/test/success.html", [] { probe(1); });
  srv.on("/connecttest.txt", [] { probe(2); });         // Windows 10/11
  srv.on("/redirect", [] { portalRedirect(); });         // Windows follow-up
  srv.on("/ncsi.txt", [] { probe(3); });                // older Windows
  srv.on("/success.txt", [] { probe(4); });             // Firefox
  srv.on("/canonical.html", [] { probe(4); });
  srv.on("/api/history", HTTP_GET, [] { handleHistory(false); });
  srv.on("/api/history.csv", HTTP_GET, [] { handleHistory(true); });
  srv.on("/api/login", HTTP_POST, handleLogin);
  srv.on("/api/logout", HTTP_POST, handleLogout);
  srv.on("/api/session", HTTP_GET, handleSession);
  srv.on("/api/config", HTTP_GET, handleConfigGet);
  srv.on("/api/config", HTTP_POST, handleConfigPost);
  srv.on("/api/time", HTTP_POST, handleTime);
  srv.on("/api/wr01", HTTP_POST, handleWr01);
  srv.on("/api/weather", HTTP_GET, handleWeatherGet);
  srv.on("/api/weather", HTTP_POST, handleWeatherPost);
  srv.on("/api/storage", HTTP_GET, handleStorage);
  auto restart = [] {
    if (!authed()) return;
    sendJson("{\"ok\":true}"); storeFlush(); rebootPending = true; rebootAt = millis() + 800;
  };
  srv.on("/api/restart", HTTP_POST, restart);
  srv.on("/api/reboot", HTTP_POST, restart);  // alias
  srv.on("/api/status", HTTP_GET, handleStatus);
  srv.on("/api/wifi/scan", HTTP_GET, handleWifiScan);
  srv.on("/api/wifi/sta", HTTP_POST, handleWifiSta);
  srv.on("/api/wifi/forget", HTTP_POST, handleWifiForget);
  srv.on("/api/wifi/mode", HTTP_POST, handleWifiMode);
  srv.on("/", HTTP_GET, [] { if (!serveWeb("/index.htm")) srv.send(404, "text/plain", "missing"); });
  srv.on("/api/clear", HTTP_POST, handleClear);
  // firmware images (GSM build only — see tools/gzip_web.py for why wifi.bin is not stored)
  srv.on("/firmware/manifest.json", HTTP_GET, [] {
    if (!authed()) return;
    File f = LittleFS.open("/firmware/manifest.json", "r");
    if (!f) { sendJson("{\"error\":\"no firmware manifest\"}", 404); return; }
    srv.streamFile(f, "application/json"); f.close();
  });
  srv.on("/firmware/firmware-gsm.bin", HTTP_GET, [] {
    if (!authed()) return;
    File f = LittleFS.open("/firmware/firmware-gsm.bin", "r");
    if (!f) { srv.send(404, "text/plain", "firmware-gsm.bin is not stored on this station"); return; }
    srv.sendHeader("Content-Disposition", "attachment; filename=\"firmware-gsm.bin\"");
    srv.streamFile(f, "application/octet-stream"); f.close();
  });
  srv.onNotFound(handleNotFound);
  srv.on("/update", HTTP_POST, otaUploadDone, otaUploadChunk);   // OTA firmware / LittleFS upload (token or basic auth)
  srv.on("/update", HTTP_GET, [] { srv.sendHeader("Location", "/#tools"); srv.send(302, "text/plain", "Use Maintenance > Firmware update"); });
  srv.on("/api/ota", HTTP_GET, handleOtaInfo);
  srv.on("/api/authstate", HTTP_GET, handleAuthState);
  srv.on("/api/notify/test", HTTP_POST, handleNotifyTest);
  srv.on("/api/notify/status", HTTP_GET, handleNotifyStatus);
  srv.begin();
  // ArduinoOTA (UDP 8266 + mDNS records) costs heap; this board runs with only ~13 kB free, so it is started
  // later and only when memory allows (web upload under Maintenance always works).
}

void webLoop() {
  static bool aotaTried = false;
  if (!aotaTried && millis() > 90000UL && !aotaUp) {
    aotaTried = true;
    if (ESP.getFreeHeap() >= 17000 && platMaxBlock() >= 12000) arduinoOtaBegin();
    else Serial.printf("[aota] not started: heap %u max block %u (needs 17000/12000); use the web firmware upload\n", ESP.getFreeHeap(), platMaxBlock());
  }
  srv.handleClient();
  if (aotaUp && !lockout.isLocked(millis())) ArduinoOTA.handle();
  sseLoop();
  if (rebootPending && millis() > rebootAt) ESP.restart();
}
