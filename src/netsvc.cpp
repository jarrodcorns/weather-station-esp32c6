#include "netsvc.h"
#include "settings.h"
#include "store.h"
#include "wr01.h"
#include "pins.h"
#include "platform.h"
#if defined(ESP8266)
#include <ESP8266mDNS.h>
#endif
#include "captive.h"
#if defined(ESP8266)
#include <WiFiClientSecureBearSSL.h>
typedef BearSSL::WiFiClientSecure SslClient;
#else
#include <WiFiClientSecure.h>
typedef WiFiClientSecure SslClient;   // mbedTLS on ESP32
#endif
#include <memory>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include "webapi.h"

#ifdef ENABLE_GSM
#if defined(GSM_MODEM_SIM7600)
#define TINY_GSM_MODEM_SIM7600
#else
#define TINY_GSM_MODEM_A7672X
#endif
#define TINY_GSM_RX_BUFFER 512
#include <TinyGsmClient.h>
#include <SoftwareSerial.h>
static SoftwareSerial gsmSerial;
static TinyGsm modem(gsmSerial);
static TinyGsmClient gsmClient(modem, 0);
#ifdef TINY_GSM_MODEM_A7672X
static TinyGsmClientSecure gsmClientSsl(modem, 1);  // A7672X: TLS in the modem
#define GSM_HAS_SSL 1
#endif
#endif

NetStatus net;
static uint32_t lastWx = 0, lastUp = 0, lastStaCheck = 0;
static bool wxWanted = true;
static const char* WX_FILE = "/wx.json";

// STA reconnect / "save only" state — never restarts the AP.
static uint32_t staStartMs = 0, staNextTry = 0, lastInetCheck = 0;
static uint32_t staBackoff = 5000;
static bool saveOnlyMode = false;
static int scanStatus = -2;  // -2 idle, -1 running, >=0 done, -3 failed
static bool apUp = false;
static bool apFallback = false;
static uint32_t staLostAt = 0;     // when STA last went down / boot without a link
static uint32_t staOkSince = 0;    // when the current STA session became stable
static bool scanDroppedSta = false;
#if defined(ESP8266)
static WiFiEventHandler hDisc, hGotIp;
#endif

// Exclusive Wi-Fi: own hotspot (AP) runs ONLY while the phone hotspot (STA) has no IP.
static const uint32_t AP_DEBOUNCE_MS   = 20000UL;   // STA must be down this long before the AP comes back (no flapping on blips)
static const uint32_t AP_DROP_GRACE_MS = 3000UL;    // after STA gets an IP, keep the AP this long so HTTP replies finish
static const uint32_t RETRY_AP_UP_MS   = 45000UL;   // STA retry cadence while AP is up (every retry hops channels briefly)
static const uint32_t RETRY_AP_UP_CLIENTS_MS = 120000UL;  // ...and slower while phones are on our AP
static uint32_t staUpAt = 0;        // when STA got its IP (for the AP drop grace)
static uint32_t radioApplyAt = 0;   // deferred mode apply so the HTTP reply gets out first
static uint32_t kaLast = 0, kaReplyAt = 0; static uint8_t kaMiss = 0;
static WiFiUDP kaUdp;
static bool mdnsUp = false;
// ESP8266 mDNS must be told when the AP interface comes or goes; the ESP32 responder follows the netifs itself.
static inline void mdnsApChanged() {
#if defined(ESP8266)
  if (mdnsUp) MDNS.notifyAPChange();
#endif
}

// ---- RAM disconnect log (newest last) ----
struct DiscEntry { uint32_t up; uint32_t t; uint16_t reason; int16_t rssi; uint32_t dur; };
static DiscEntry discLog[10]; static uint8_t discN = 0, discHead = 0;
static void discPush(uint16_t reason, int rssi, uint32_t dur) {
  DiscEntry& e = discLog[discHead];
  e.up = millis() / 1000; e.t = timeValid() ? (uint32_t)nowEpoch() : 0; e.reason = reason; e.rssi = (int16_t)rssi; e.dur = dur;
  discHead = (discHead + 1) % 10; if (discN < 10) discN++;
}

static const char* discReasonTxt(uint32_t r) {
  switch (r) {
    case 1: return "unspecified";
    case 2: return "auth expire";
    case 3: return "auth leave";
    case 4: return "assoc expire";
    case 5: return "assoc too many";
    case 8: return "assoc leave";
    case 15: return "4-way handshake timeout";
    case 200: return "beacon timeout";
    case 201: return "AP not found";
    case 202: return "auth fail";
    case 203: return "assoc fail";
    case 204: return "handshake timeout";
    default: return "other";
  }
}

const char* wifiModeName() {
  if (cfg.wifiMode == "ap") return "ap";
  if (cfg.wifiMode == "sta") return "sta";
  return "both";
}

bool wifiApUp() { return apUp; }

static bool wantSta() {
  return wifiModeName()[0] != 'a' && cfg.staSsid.length() > 0;  // not AP-only
}

static void apStart(const char* why) {
  WiFiMode_t cur = WiFi.getMode();
  bool staToo = wantSta();
  if (staToo && cur != WIFI_AP_STA) WiFi.mode(WIFI_AP_STA);
  else if (!staToo && cur != WIFI_AP) WiFi.mode(WIFI_AP);
  IPAddress ip(192, 168, 4, 1), mask(255, 255, 255, 0);
  WiFi.softAPConfig(ip, ip, mask);
  int ch = (net.staOk && WiFi.channel() >= 1) ? WiFi.channel() : cfg.apChannel;
  bool ok = WiFi.softAP(cfg.apSsid.c_str(), cfg.apPass.length() >= 8 ? cfg.apPass.c_str() : nullptr, ch, false, 4);
  apUp = ok;
  net.apUp = apUp;
  // While the AP is up every STA scan/begin hops channels and kicks AP clients, so we drive retries
  // ourselves (slow cadence) instead of the SDK's tight auto-reconnect loop.
  WiFi.setAutoReconnect(false);
  platWifiNoSleep();
  Serial.printf("[net] AP '%s' at %s ch=%d (%s)%s\n",
                cfg.apSsid.c_str(), WiFi.softAPIP().toString().c_str(), ch, why, ok ? "" : " FAILED");
  captiveBegin();
  mdnsApChanged();
}

static void apStop(const char* why) {
  if (!apUp && !(WiFi.getMode() & WIFI_AP)) return;
  Serial.printf("[net] stopping AP (%s)\n", why);
  captiveStop();
  WiFi.softAPdisconnect(true);
  if (wantSta()) WiFi.mode(WIFI_STA);
  apUp = false;
  net.apUp = false;
  net.apClients = 0;
  WiFi.setAutoReconnect(true);   // alone on the radio the SDK's own reconnect is the fastest recovery
  platWifiNoSleep();
  mdnsApChanged();
}

static void setFallback(bool on, const char* why) {
  apFallback = on;
  net.apFallback = on;
  net.apFallbackMsg = on ? String(why ? why : "") : String("");
}

bool netOnline() { return net.staOk || net.gsmData; }
void netRequestWeather() { wxWanted = true; }

const char* staPhaseName() {
  switch (net.staPhase) {
    case STA_CONNECTING: return "connecting";
    case STA_WAIT:       return "waiting";
    case STA_OK:         return "connected";
    case STA_FAIL:       return "failed";
    default:             return "off";
  }
}

static void staKick() {
  if (!wantSta()) return;
  if (WiFi.status() == WL_CONNECTED) return;  // never begin() while already joined
  // A previous attempt that timed out is cleaned up first; an in-flight handshake is never aborted.
  if (staStartMs && WiFi.status() != WL_IDLE_STATUS) { WiFi.disconnect(false); delay(10); }
  if (cfg.staPass.length()) WiFi.begin(cfg.staSsid.c_str(), cfg.staPass.c_str());
  else                      WiFi.begin(cfg.staSsid.c_str());
  WiFi.setAutoReconnect(!apUp);
  staStartMs = millis();
  staNextTry = 0;
  Serial.printf("[net] STA begin '%s'\n", cfg.staSsid.c_str());
}

static void staScheduleRetry() {
  if (apUp) staBackoff = (net.apClients > 0) ? RETRY_AP_UP_CLIENTS_MS : RETRY_AP_UP_MS;  // gentle: each try hops channels
  else      staBackoff = (staBackoff >= 15000UL) ? 15000UL : (staBackoff * 2);             // 5 s, 10 s, 15 s while the AP is not up yet
  staNextTry = millis() + staBackoff;
  Serial.printf("[net] STA retry in %lus\n", staBackoff / 1000UL);
}

static void staCheckInet() {
  if (!net.staOk) { net.staInet = false; return; }
  // Infer from NTP / weather first so we rarely need a blocking probe.
  if (net.wxFetched && millis() - net.wxFetched < 30UL * 60000UL) { net.staInet = true; return; }
  time_t now = time(nullptr);
  if (now > 1700000000) { net.staInet = true; return; }
  if (lastInetCheck && millis() - lastInetCheck < 30000UL) return;
  if (webSseCount() > 0) return;  // no blocking probe while a phone is on the live stream
  lastInetCheck = millis();
  WiFiClient c;
  c.setTimeout(1200);
  bool ok = c.connect(IPAddress(1, 1, 1, 1), 443) || c.connect(IPAddress(8, 8, 8, 8), 53);
  if (ok) c.stop();
  net.staInet = ok;
}

void wifiScanStart() {
  if (scanStatus == -1) return;  // already running
  // A scan on ESP8266 can briefly drop STA; remember so we reconnect immediately after.
  if (wantSta() && WiFi.status() != WL_CONNECTED && staStartMs && (millis() - staStartMs < 15000UL))
    return;  // don't interrupt a handshake
  scanDroppedSta = (WiFi.status() == WL_CONNECTED);
  WiFi.scanDelete();
  int r = WiFi.scanNetworks(true, true);  // async, include hidden
  if (r == WIFI_SCAN_FAILED) scanStatus = -3;
  else if (r >= 0)           scanStatus = r;
  else                       scanStatus = -1;  // WIFI_SCAN_RUNNING or start pending
}

const char* wifiScanState() {
  if (scanStatus == -1) return "scanning";
  if (scanStatus == -3) return "failed";
  if (scanStatus >= 0)  return "done";
  return "idle";
}

int wifiScanFill(JsonArray arr) {
  if (scanStatus < 0) return -1;
  int n = scanStatus;
  // Sort by RSSI (scan results are usually already roughly sorted).
  struct Row { int i; int rssi; };
  Row rows[32];
  int m = min(n, 32);
  for (int i = 0; i < m; i++) { rows[i].i = i; rows[i].rssi = WiFi.RSSI(i); }
  for (int a = 0; a < m; a++)
    for (int b = a + 1; b < m; b++)
      if (rows[b].rssi > rows[a].rssi) { Row t = rows[a]; rows[a] = rows[b]; rows[b] = t; }
  for (int k = 0; k < m; k++) {
    int i = rows[k].i;
    JsonObject o = arr.add<JsonObject>();
    o["ssid"] = WiFi.SSID(i);
    o["rssi"] = WiFi.RSSI(i);
    o["ch"] = WiFi.channel(i);
    int enc = WiFi.encryptionType(i);
    o["enc"] = (enc != ENC_TYPE_NONE);
    o["hidden"] = (WiFi.SSID(i).length() == 0);
  }
  return m;
}

bool wifiStaConnect(const String& ssid, const String& pass, bool saveOnly) {
  String s = ssid; s.trim();
  if (!s.length()) return false;
  bool keepPass = (pass.length() == 0 && cfg.staSsid == s && cfg.staPass.length() > 0);
  cfg.staSsid = s;
  if (!keepPass) cfg.staPass = pass;
  if (!cfg.save()) Serial.println("[net] warning: failed to persist STA credentials");
  else Serial.printf("[net] STA credentials saved to EEPROM (%s)\n", s.c_str());
  saveOnlyMode = saveOnly;
  staBackoff = 5000;
  net.staErr = "";
  net.staOk = false;
  net.staInet = false;
  net.staIp = "";
  net.staGw = "";
  net.staPhase = saveOnly ? STA_WAIT : STA_CONNECTING;
  if (WiFi.status() == WL_CONNECTED && WiFi.SSID() != s) WiFi.disconnect(false);  // switching network
  staStartMs = 0;
  staLostAt = millis() ? millis() : 1;
  staKick();
  return true;
}

void wifiStaForget() {
  cfg.staSsid = "";
  cfg.staPass = "";
  cfg.save();
  saveOnlyMode = false;
  staBackoff = 5000;
  staNextTry = 0;
  net.staPhase = STA_OFF;
  net.staOk = false;
  net.staInet = false;
  net.staIp = "";
  net.staGw = "";
  net.staRssi = 0;
  net.staErr = "";
  net.staCh = 0;
  WiFi.disconnect(false);
  staLostAt = 0; staUpAt = 0;
  if (!apUp) apStart("phone hotspot forgotten");   // nothing to join any more: own hotspot must be up
  Serial.println("[net] STA forgotten");
}

#ifndef WL_WRONG_PASSWORD
#define WL_WRONG_PASSWORD ((wl_status_t)7)
#endif

static void staClearLink() {
  net.staOk = false; net.staInet = false; net.staIp = ""; net.staGw = ""; net.staRssi = 0;
}

static void staPoll() {
  // Advance async scan without blocking the web server.
  if (scanStatus == -1) {
    int r = WiFi.scanComplete();
    if (r == WIFI_SCAN_FAILED) scanStatus = -3;
    else if (r >= 0) {
      scanStatus = r;
      if (scanDroppedSta && wantSta() && WiFi.status() != WL_CONNECTED) {
        scanDroppedSta = false;
        staKick();  // scan likely dropped STA
      }
    }
  }

  net.apClients = apUp ? WiFi.softAPgetStationNum() : 0;
  net.apUp = apUp;
  net.apFallback = apFallback;

  if (!wantSta()) {
    if (net.staPhase != STA_OFF) {
      net.staPhase = STA_OFF; staClearLink(); net.staErr = (wifiModeName()[0] == 'a') ? "AP only" : "";
      WiFi.disconnect(false);
    }
    return;
  }
  if (!cfg.staSsid.length()) {
    if (net.staPhase != STA_OFF) { net.staPhase = STA_OFF; staClearLink(); net.staErr = ""; }
    return;
  }

  wl_status_t st = WiFi.status();
  if (st == WL_CONNECTED) {
    if (!net.staOk) {
      wxWanted = true;
      staBackoff = 5000;
      saveOnlyMode = false;
      staStartMs = 0;
      staNextTry = 0;
      staLostAt = 0;
      staOkSince = millis();
      staUpAt = millis() ? millis() : 1;
      kaMiss = 0; kaLast = 0;
      Serial.printf("[net] STA %s rssi=%d gw=%s ch=%d\n",
                    WiFi.localIP().toString().c_str(), WiFi.RSSI(),
                    WiFi.gatewayIP().toString().c_str(), WiFi.channel());
    }
    net.staOk = true;
    net.staPhase = STA_OK;
    net.staIp = WiFi.localIP().toString();
    net.staGw = WiFi.gatewayIP().toString();
    net.staRssi = WiFi.RSSI();
    net.staCh = WiFi.channel();
    net.staErr = "";
    staCheckInet();
    // NOTE (1.2.9): do NOT call setEpoch(time()) here. This branch runs every 500 ms; settimeofday() with a
    // whole-second value dropped the sub-second part each time and froze the wall clock (history stopped).
    return;
  }

  if (st == WL_WRONG_PASSWORD) {
    staClearLink();
    net.staPhase = STA_FAIL;
    net.staErr = "wrong password";
    staStartMs = 0;
    staNextTry = 0;  // credentials stay saved; user must Connect again
    return;
  }

  bool inFlight = staStartMs && (millis() - staStartMs < 20000UL);
  bool noSsid   = (st == WL_NO_SSID_AVAIL);
  bool failed   = (st == WL_CONNECT_FAILED) || (staStartMs && !inFlight);

  if (inFlight && !noSsid && st != WL_CONNECT_FAILED) {
    // Still associating. saveOnly keeps the "waiting" label so pre-config looks settled.
    net.staPhase = saveOnlyMode ? STA_WAIT : STA_CONNECTING;
    return;
  }

  if (inFlight || failed || noSsid) {
    staClearLink();
    staStartMs = 0;
    if (saveOnlyMode || noSsid) {
      net.staPhase = STA_WAIT;
      net.staErr = "";
    } else {
      net.staPhase = STA_FAIL;
      net.staErr = (st == WL_CONNECT_FAILED) ? "connect failed" : "not found";
    }
    if (!staNextTry) staScheduleRetry();
  }

  // Background retry with backoff. Auto-reconnect is also on; we only begin() again after the backoff.
  if (net.staErr != "wrong password" && staNextTry && (int32_t)(millis() - staNextTry) >= 0) {
    net.staPhase = saveOnlyMode ? STA_WAIT : STA_CONNECTING;
    staKick();
  } else if (net.staPhase != STA_FAIL) {
    net.staPhase = STA_WAIT;
  }
}

// Exclusive Wi-Fi policy (both / sta modes): AP off as soon as STA has an IP, AP back after a debounce
// when STA is down. Also keeps net.excl (dashboard text) up to date.
static void exclusiveWatch() {
  const char m = wifiModeName()[0];
  if (m == 'a' || !wantSta()) {
    setFallback(false, nullptr);
    net.excl = "ap";
    static uint32_t lastApTry = 0;
    if (!apUp && millis() - lastApTry > 5000UL) { lastApTry = millis(); apStart("no phone hotspot to join"); }
    return;
  }
  if (net.staOk) {
    if (!staUpAt) staUpAt = millis() ? millis() : 1;
    if (apUp && millis() - staUpAt >= AP_DROP_GRACE_MS) {
      Serial.printf("[net] STA has IP %s -> own hotspot off (exclusive Wi-Fi)\n", net.staIp.c_str());
      apStop("exclusive: STA connected");
    }
    setFallback(false, nullptr);
    net.excl = apUp ? "sta_grace" : "sta";
    return;
  }
  staUpAt = 0;
  if (!staLostAt) staLostAt = millis() ? millis() : 1;
  if (!apUp && millis() - staLostAt >= AP_DEBOUNCE_MS) {
    Serial.printf("[net] STA down for %lus -> own hotspot on, retrying '%s' every %lus\n",
                  (unsigned long)((millis() - staLostAt) / 1000UL), cfg.staSsid.c_str(), (unsigned long)(RETRY_AP_UP_MS / 1000UL));
    apStart("STA unreachable");
    staBackoff = RETRY_AP_UP_MS;
    staNextTry = millis() + RETRY_AP_UP_MS;   // SDK auto-reconnect is now off: our own slow retry takes over
    if (!staNextTry) staNextTry = 1;
  }
  if (apUp) {
    setFallback(true, (String("Own hotspot on, looking for ") + cfg.staSsid + " - it switches off by itself once the phone hotspot connects").c_str());
    net.excl = "searching";
  } else {
    setFallback(false, nullptr);
    net.excl = "joining";
  }
}

// Tiny UDP DNS query to the gateway every 25 s: keeps the phone hotspot seeing traffic from us
// (idle-client timeouts / ARP aging) and tells us if the gateway has gone silent.
static void staKeepalive() {
  if (!net.staOk) return;
  int n = kaUdp.parsePacket();
  while (n > 0) { PLAT_UDP_DISCARD(kaUdp); kaReplyAt = millis(); kaMiss = 0; n = kaUdp.parsePacket(); }
  if (kaLast && millis() - kaLast < 25000UL) return;
  if (kaLast && kaReplyAt < kaLast) { if (kaMiss < 250) kaMiss++; if (kaMiss == 3) Serial.println("[net] keepalive: gateway silent for 3 probes"); }
  kaLast = millis() ? millis() : 1;
  IPAddress gw = WiFi.gatewayIP();
  if (!(uint32_t)gw) return;
  static const uint8_t q[] = {0x4B, 0x41, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, 0,
                              4, 'p', 'o', 'o', 'l', 3, 'n', 't', 'p', 3, 'o', 'r', 'g', 0, 0, 1, 0, 1};
  kaUdp.beginPacket(gw, 53);
  kaUdp.write(q, sizeof(q));
  kaUdp.endPacket();
}

struct Url { bool tls = false; String host, path; uint16_t port = 80; };

static bool parseUrl(const String& u, Url& out) {
  out = Url{};
  String s = u;
  if (s.startsWith("https://")) { out.tls = true; out.port = 443; s.remove(0, 8); }
  else if (s.startsWith("http://")) { out.tls = false; out.port = 80; s.remove(0, 7); }
  else return false;
  int slash = s.indexOf('/'), colon = s.indexOf(':');
  if (colon > 0 && (slash < 0 || colon < slash)) {
    out.host = s.substring(0, colon);
    out.port = (uint16_t)s.substring(colon + 1, slash < 0 ? s.length() : slash).toInt();
    out.path = slash < 0 ? "/" : s.substring(slash);
  } else {
    out.host = slash < 0 ? s : s.substring(0, slash);
    out.path = slash < 0 ? "/" : s.substring(slash);
  }
  return out.host.length() > 0;
}

static int httpGet(Client& c, const Url& u, File* sink, uint32_t timeoutMs = 20000) {
  c.setTimeout(timeoutMs);
  if (!c.connect(u.host.c_str(), u.port)) return -1;
  c.print(String("GET ") + u.path + " HTTP/1.0\r\nHost: " + u.host +
          "\r\nUser-Agent: SedgefieldWind/" FW_VERSION "\r\nConnection: close\r\n\r\n");
  uint32_t start = millis();
  while (c.connected() && !c.available() && millis() - start < timeoutMs) delay(10);
  String line = c.readStringUntil('\n');
  int sp = line.indexOf(' ');
  int code = sp > 0 ? line.substring(sp + 1).toInt() : 0;
  while (c.connected() || c.available()) {
    String h = c.readStringUntil('\n');
    if (h == "\r" || h.length() == 0) break;
    if (millis() - start > timeoutMs) break;
  }
  uint8_t buf[256];
  while (c.connected() || c.available()) {
    int n = c.read(buf, sizeof(buf));
    if (n > 0) { if (sink) sink->write(buf, n); }
    else { delay(5); if (!c.available()) break; }
    if (millis() - start > timeoutMs) break;
  }
  c.stop();
  return code;
}

static WiFiClient wifiCli;
// TLS client is created ON DEMAND and destroyed after each request. A BearSSL client
// allocates a ~6.2 KB private stack (StackThunk) as soon as it is constructed, which a
// static instance would hold for the whole uptime (1.2.0 root cause #2).
static std::unique_ptr<SslClient> sslCli;
struct ClientGuard { ~ClientGuard() { sslCli.reset(); } };  // frees TLS memory on every return path

static Client* pickClient(bool tls) {
  if (net.staOk) {
    if (!tls) return &wifiCli;
    // The server's Certificate record is ~3.4 KB (no MFLN), so the RX buffer must be >= 4 KB.
    // 4 KB + 0.5 KB + BearSSL ctx + 6.2 KB stack thunk ~ 14 KB; refuse rather than OOM-crash.
    if (ESP.getFreeHeap() < 18000 || platMaxBlock() < 7000) {
      net.wxErr = "low memory";
      Serial.printf("[net] TLS skipped: heap %u max block %u\n", ESP.getFreeHeap(), platMaxBlock());
      return nullptr;
    }
    sslCli.reset(new SslClient());
    sslCli->setInsecure();
#if defined(ESP8266)
    sslCli->setBufferSizes(4096, 512);
#endif
    return sslCli.get();
  }
#ifdef ENABLE_GSM
  if (net.gsmData) {
    if (!tls) return &gsmClient;
#ifdef GSM_HAS_SSL
    return &gsmClientSsl;
#endif
    net.wxErr = "no TLS client";
    return nullptr;
  }
#endif
  if (tls) net.wxErr = "no TLS client";
  return nullptr;
}

// Small HTTP(S) POST for notifications (ntfy / Telegram). Blocking (~1-3 s on TLS); called from loop only.
// Returns the HTTP status, or <0: -1 bad URL, -2 no client / low memory, -3 connect failed.
int netPost(const String& url, const String& body, const char* ctype, const String& extraHdr, uint32_t timeoutMs) {
  Url u;
  if (!parseUrl(url, u)) return -1;
  ClientGuard guard;
  String keepErr = net.wxErr;          // pickClient reports into wxErr; don't let a push failure show up as a forecast error
  Client* c = pickClient(u.tls);
  net.wxErr = keepErr;
  if (!c) return -2;
  c->setTimeout(timeoutMs);
  if (!c->connect(u.host.c_str(), u.port)) { c->stop(); return -3; }
  String h;
  h.reserve(220 + extraHdr.length());
  h = String("POST ") + u.path + " HTTP/1.0\r\nHost: " + u.host + "\r\nUser-Agent: SedgefieldWind/" FW_VERSION
      "\r\nConnection: close\r\nContent-Type: " + ctype + "\r\nContent-Length: " + String(body.length()) + "\r\n" + extraHdr + "\r\n";
  c->print(h);
  c->print(body);
  uint32_t start = millis();
  while (c->connected() && !c->available() && millis() - start < timeoutMs) delay(10);
  String line = c->readStringUntil('\n');
  int sp = line.indexOf(' ');
  int code = sp > 0 ? line.substring(sp + 1).toInt() : 0;
  c->stop();
  return code;
}

static String wxUrl() {
  // Built on the heap in pieces: the old 640-byte snprintf buffer lived on the 4 KB task stack.
  String u;
  u.reserve(560);
  u = F("https://api.open-meteo.com/v1/forecast?latitude=");
  u += String(cfg.lat, 4); u += F("&longitude="); u += String(cfg.lon, 4);
  u += F("&current=temperature_2m,relative_humidity_2m,wind_speed_10m,wind_direction_10m,wind_gusts_10m,weather_code,pressure_msl,cloud_cover"
         "&hourly=temperature_2m,dew_point_2m,wind_speed_10m,wind_speed_80m,wind_direction_10m,wind_direction_80m,wind_gusts_10m,precipitation_probability,precipitation,cape,cloud_cover_low,weather_code"
         "&daily=sunrise,sunset&past_hours=12&forecast_hours=24&forecast_days=2&wind_speed_unit=ms&timezone=Africa%2FJohannesburg");
  return u;
}

static void fetchWeather() {
  net.wxErr = "";
  // A TLS fetch needs ~18 kB free; below that skip at once (no URL, no file, no TLS context) and let the phone supply the forecast.
  if (net.staOk && (ESP.getFreeHeap() < 18000 || platMaxBlock() < 7000)) { net.wxErr = "low memory"; return; }
  Url u;
  if (!parseUrl(wxUrl(), u)) { net.wxErr = "bad url"; return; }
  ClientGuard guard;
  Client* c = pickClient(u.tls);
  if (!c) { if (!net.wxErr.length()) net.wxErr = "offline"; return; }
  LittleFS.remove("/wx.tmp");
  File f = LittleFS.open("/wx.tmp", "w");
  if (!f) { net.wxErr = "fs"; return; }
  int code = httpGet(*c, u, &f);
  f.close();
  if (code != 200) {
    LittleFS.remove("/wx.tmp");
    net.wxErr = code < 0 ? "connect" : (String("HTTP ") + code);
    return;
  }
  LittleFS.remove(WX_FILE);
  LittleFS.rename("/wx.tmp", WX_FILE);
  uint32_t fetched = (uint32_t)nowEpoch();
  if (fetched < 1700000000) fetched = millis() / 1000;
  net.wxFetched = fetched;
  File t = LittleFS.open("/wx.t", "w");
  if (t) { t.print(fetched); t.close(); }
}

bool netStoreWeather(const String& body, uint32_t fetched) {
  if (body.length() < 20 || body.indexOf("hourly") < 0) return false;
  File f = LittleFS.open(WX_FILE, "w");
  if (!f) return false;
  f.print(body);
  f.close();
  if (!fetched) fetched = (uint32_t)nowEpoch();
  net.wxFetched = fetched;
  File t = LittleFS.open("/wx.t", "w");
  if (t) { t.print(fetched); t.close(); }
  net.wxErr = "";
  return true;
}

static String fmt(float v, int d) { return String(v, d); }

static String buildUploadUrl() {
  String u = cfg.upUrl;
  const WrFrame& fr = wr.f;
  float s = fr.inst.speed;
  float g = fr.p2m.gust;
  if (fr.p10m.gust > g) g = fr.p10m.gust;
  if (fr.custom.gust > g) g = fr.custom.gust;
  if (g < s) g = s;
  int d = wrApplyOffset(fr.inst.dir);
  const RainStats& rs = rainStats();
  auto sub = [&](const char* k, const String& v) { u.replace(k, v); };
  sub("{wind_ms}", fmt(s, 2)); sub("{gust_ms}", fmt(g, 2));
  sub("{wind_kmh}", fmt(s * 3.6f, 1)); sub("{gust_kmh}", fmt(g * 3.6f, 1));
  sub("{wind_kts}", fmt(s * 1.943844f, 1)); sub("{gust_kts}", fmt(g * 1.943844f, 1));
  sub("{wind_mph}", fmt(s * 2.236936f, 1)); sub("{gust_mph}", fmt(g * 2.236936f, 1));
  sub("{dir}", String(d));
  sub("{rain_1h_mm}", fmt(fr.rain1h, 2)); sub("{rain_today_mm}", fmt(rs.today, 2));
  sub("{rain_1h_in}", fmt(fr.rain1h / 25.4f, 3)); sub("{rain_today_in}", fmt(rs.today / 25.4f, 3));
  sub("{epoch}", String((uint32_t)nowEpoch()));
  return u;
}

static void doUpload() {
  if (!cfg.upUrl.length()) return;
  Url u;
  if (!parseUrl(buildUploadUrl(), u)) { net.upCode = -1; return; }
  ClientGuard guard;
  Client* c = pickClient(u.tls);
  if (!c) { net.upCode = -2; return; }
  int code = httpGet(*c, u, nullptr);
  net.upCode = code;
  net.upLast = (uint32_t)nowEpoch();
  if (code >= 200 && code < 300) net.upCount++;
}

#ifdef ENABLE_GSM
static uint32_t gsmNext = 0; static int gsmStage = 0;

static void gsmBegin() {
  if (!cfg.gsmEnabled) { net.gsmOn = false; return; }
  pinMode(PIN_GSM_PWRKEY, OUTPUT);
  // explicit ISR buffer: the default (256*10*4 = 10 KB) is far too much heap
  gsmSerial.begin(cfg.gsmBaud, SWSERIAL_8N1, PIN_GSM_RX, PIN_GSM_TX, false, 256, 1024);
  net.gsmOn = true; net.gsmReg = false; net.gsmData = false;
  gsmStage = 0;
  gsmNext = millis() + 1500;
}

static void gsmLoop() {
  if (!cfg.gsmEnabled || !net.gsmOn) return;
  if ((int32_t)(millis() - gsmNext) < 0) return;
  switch (gsmStage) {
    case 0:
      if (!modem.init()) {
        net.gsmInfo = "modem not responding";
        gsmNext = millis() + 8000;
        return;
      }
      modem.sendAT(GF("+IPR="), cfg.gsmBaud);
      modem.waitResponse();
      net.gsmInfo = modem.getModemInfo();
      gsmStage = 1;
      gsmNext = millis() + 400;
      break;
    case 1:
      if (cfg.simPin.length()) modem.simUnlock(cfg.simPin.c_str());
      gsmStage = 2;
      gsmNext = millis() + 400;
      break;
    case 2:
      net.gsmCsq = modem.getSignalQuality();
      net.gsmOp = modem.getOperator();
      net.gsmReg = modem.isNetworkConnected();
      if (!net.gsmReg) { gsmNext = millis() + 5000; return; }
      gsmStage = 3;
      gsmNext = millis() + 200;
      break;
    case 3:
      if (!modem.gprsConnect(cfg.apn.c_str(),
                             cfg.apnUser.length() ? cfg.apnUser.c_str() : "",
                             cfg.apnPass.length() ? cfg.apnPass.c_str() : "")) {
        net.gsmData = false;
        gsmStage = 2;
        gsmNext = millis() + 10000;
        return;
      }
      net.gsmData = true;
      net.gsmIp = modem.getLocalIP();
      wxWanted = true;
      {
        modem.sendAT(GF("+CCLK?"));
        if (modem.waitResponse(2000, GF("+CCLK: \"")) == 1) {
          String clk = modem.stream.readStringUntil('"');
          int yr, mo, dy, hh, mm, ss;
          if (sscanf(clk.c_str(), "%d/%d/%d,%d:%d:%d", &yr, &mo, &dy, &hh, &mm, &ss) >= 6) {
            if (yr < 100) yr += 2000;
            time_t e = 0;
            // treat as UTC if the offset is present after seconds; otherwise SAST (UTC+2)
            int tzH = 0; const char* p = strchr(clk.c_str(), '+');
            if (!p) p = strchr(clk.c_str(), '-');
            if (p && p > clk.c_str()) tzH = atoi(p);  // modem gives quarter-hours sometimes; A7670 usually ±tz in 15min units? use hours
            struct tm tmv = {};
            tmv.tm_year = yr - 1900; tmv.tm_mon = mo - 1; tmv.tm_mday = dy;
            tmv.tm_hour = hh; tmv.tm_min = mm; tmv.tm_sec = ss;
            e = mktime(&tmv);  // treated as local (SAST on this box / ESP with TZ unset ≈ UTC)
            if (e > 1700000000) setEpoch((uint32_t)e, "gsm");
          }
        }
      }
      gsmStage = 4;
      gsmNext = millis() + 15000;
      break;
    default:
      net.gsmReg = modem.isNetworkConnected();
      net.gsmData = modem.isGprsConnected();
      net.gsmCsq = modem.getSignalQuality();
      if (net.gsmOp.length() == 0) net.gsmOp = modem.getOperator();
      if (net.gsmData) net.gsmIp = modem.getLocalIP();
      if (!net.gsmData) gsmStage = 2;
      gsmNext = millis() + 15000;
      break;
  }
}
#endif


void wifiApplyRadio() {
  const char* m = wifiModeName();
  Serial.printf("[net] applying wifiMode=%s (exclusive: own hotspot only while the phone hotspot is down)\n", m);
  if (m[0] == 'a' || !wantSta()) {   // station hotspot only
    setFallback(false, nullptr);
    if (WiFi.status() == WL_CONNECTED || WiFi.status() == WL_IDLE_STATUS) WiFi.disconnect(false);
    net.staPhase = STA_OFF; staClearLink(); net.staErr = (m[0] == 'a') ? "AP only" : "";
    staLostAt = 0; staOkSince = 0; staUpAt = 0;
    if (!apUp) apStart("AP only");
    else { WiFi.mode(WIFI_AP); platWifiNoSleep(); }
    net.excl = "ap";
    return;
  }
  // both / sta: identical exclusive behaviour. STA joins first; exclusiveWatch() raises/drops the AP.
  setFallback(false, nullptr);
  staBackoff = 5000;
  if (WiFi.status() == WL_CONNECTED) {
    if (!staUpAt) staUpAt = millis() ? millis() : 1;   // already joined: AP (if up) drops after the grace
  } else {
    staLostAt = millis() ? millis() : 1;
    if (apUp) WiFi.mode(WIFI_AP_STA); else WiFi.mode(WIFI_STA);
    platWifiNoSleep();
    staStartMs = 0;
    staKick();
  }
}

bool wifiModeSet(const String& mode) {
  String m = mode; m.trim(); m.toLowerCase();
  if (m != "both" && m != "ap" && m != "sta") return false;
  if (m == "sta" && !cfg.staSsid.length()) {
    Serial.println("[net] cannot use STA-only: no phone-hotspot SSID saved");
    return false;
  }
  cfg.wifiMode = m;
  if (!cfg.save()) Serial.println("[net] warning: failed to persist wifiMode");
  radioApplyAt = millis() + 600;   // let the HTTP reply leave first (the switch can move/drop our own AP)
  if (!radioApplyAt) radioApplyAt = 1;
  return true;
}

#if defined(ESP32)
static volatile bool pendingDisc = false;
static volatile uint32_t pendingDiscReason = 0;
static void staDisc(uint32_t reason) {
  net.staReconnects++;
  net.staDiscReason = reason;
  net.staDiscReasonTxt = String(discReasonTxt(reason)) + " (" + String(reason) + ")";
  uint32_t dur = staOkSince ? (millis() - staOkSince) / 1000UL : 0;
  discPush(reason, net.staRssi, dur);
  staClearLink();
  staOkSince = 0;
  staUpAt = 0;
  if (!staLostAt) staLostAt = millis() ? millis() : 1;
  if (net.staPhase == STA_OK || net.staPhase == STA_CONNECTING) net.staPhase = STA_WAIT;
  Serial.printf("[net] STA disconnect reason %u (%s) count=%u after %lus up=%lus heap=%u\n",
                reason, discReasonTxt(reason), net.staReconnects, (unsigned long)dur, (unsigned long)(millis() / 1000UL), ESP.getFreeHeap());
}
#endif

void netBegin() {
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  platSetHostname(cfg.hostname);
  platWifiNoSleep();
  platWifiMaxTxPower();      // max TX power (the default is already high; set explicitly so it never sags)

#if defined(ESP8266)
  hDisc = WiFi.onStationModeDisconnected([](const WiFiEventStationModeDisconnected& ev) {
    net.staReconnects++;
    net.staDiscReason = ev.reason;
    net.staDiscReasonTxt = String(discReasonTxt(ev.reason)) + " (" + String(ev.reason) + ")";
    uint32_t dur = staOkSince ? (millis() - staOkSince) / 1000UL : 0;
    discPush(ev.reason, net.staRssi, dur);
    staClearLink();
    staOkSince = 0;
    staUpAt = 0;
    if (!staLostAt) staLostAt = millis() ? millis() : 1;
    if (net.staPhase == STA_OK || net.staPhase == STA_CONNECTING) net.staPhase = STA_WAIT;
    Serial.printf("[net] STA disconnect reason %u (%s) count=%u after %lus up=%lus heap=%u\n",
                  ev.reason, discReasonTxt(ev.reason), net.staReconnects, (unsigned long)dur, (unsigned long)(millis() / 1000UL), ESP.getFreeHeap());
  });
  hGotIp = WiFi.onStationModeGotIP([](const WiFiEventStationModeGotIP& ev) {
    Serial.printf("[net] STA got IP %s\n", ev.ip.toString().c_str());
  });
#else
  // Runs in the Wi-Fi event task: only record the reason; netLoop() does the bookkeeping in the loop task.
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) { pendingDiscReason = info.wifi_sta_disconnected.reason; pendingDisc = true; }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) {
    Serial.printf("[net] STA got IP %s\n", IPAddress(info.got_ip.ip_info.ip.addr).toString().c_str());
  }, ARDUINO_EVENT_WIFI_STA_GOT_IP);
#endif

  if (wantSta()) {
    // Exclusive Wi-Fi: join the phone hotspot first, own hotspot only if that has not worked after the debounce.
    WiFi.mode(WIFI_STA);
    platWifiNoSleep();
    apUp = false; net.apUp = false;
    staLostAt = millis() ? millis() : 1;
    net.excl = "joining";
    Serial.printf("[net] joining '%s' first; own hotspot starts in %lus if that fails\n",
                  cfg.staSsid.c_str(), (unsigned long)(AP_DEBOUNCE_MS / 1000UL));
  } else {
    WiFi.mode(WIFI_AP);
    apStart(wifiModeName());
    net.excl = "ap";
  }

  if (wantSta()) {
    saveOnlyMode = true;
    net.staPhase = STA_WAIT;
    staBackoff = 5000;
    staKick();
    Serial.printf("[net] STA waiting for '%s'\n", cfg.staSsid.c_str());
  }
#if defined(ESP32)
  platWifiMaxTxPower();   // ESP32: TX power can only be set once the radio is running
#endif
#if defined(ESP8266)
  if (MDNS.begin(cfg.hostname)) {
#else
  if (MDNS.begin(cfg.hostname.c_str())) {
#endif
 MDNS.addService("http", "tcp", 80); mdnsUp = true; }
  configTime(0, 0, "pool.ntp.org", "time.google.com");
#ifdef ENABLE_GSM
  gsmBegin();
#endif
}

void netLoop() {
#if defined(ESP32)
  if (pendingDisc) { pendingDisc = false; staDisc(pendingDiscReason); }
#endif
  if (apUp) captiveLoop();
#if defined(ESP8266)
  MDNS.update();
#endif
  if (millis() - lastStaCheck > 500) {
    lastStaCheck = millis();
    staPoll();
    exclusiveWatch();
    staKeepalive();
  }
  if (radioApplyAt && (int32_t)(millis() - radioApplyAt) >= 0) { radioApplyAt = 0; wifiApplyRadio(); }
#ifdef ENABLE_GSM
  gsmLoop();
#endif
  if (!netOnline()) return;
  uint32_t wxEvery = (uint32_t)max(10, cfg.wxIntervalMin) * 60000UL;
  int viewers = webSseCount();
  if (cfg.wxEnabled && (wxWanted || millis() - lastWx > wxEvery)) {
    // TLS handshake blocks the web server for 1-5 s and can miss Wi-Fi beacons.
    // Skip while phones are on the live stream, unless the forecast is already stale (~interval)
    // and at least 60 s have passed since the last attempt / boot (lets the dashboard attach first).
    bool stale = !lastWx || (millis() - lastWx > wxEvery);
    if (viewers > 0 && !stale) {
      /* keep wxWanted, try again when viewers leave */
    } else if (viewers > 0 && lastWx == 0 && millis() < 60000UL) {
      /* first minute: let SSE/clients settle */
    } else {
      wxWanted = false; lastWx = millis();
      fetchWeather();
    }
  }
  if (cfg.upEnabled && millis() - lastUp > (uint32_t)max(60, cfg.upIntervalSec) * 1000UL) {
    if (viewers == 0) { lastUp = millis(); doUpload(); }
  }
}

int netDiscCount() { return discN; }
// i = 0 is the newest entry.
bool netDiscGet(int i, uint32_t& upSec, uint32_t& epoch, uint16_t& reason, int& rssi, uint32_t& durSec, const char*& txt) {
  if (i < 0 || i >= discN) return false;
  const DiscEntry& e = discLog[(discHead + 10 - 1 - i) % 10];
  upSec = e.up; epoch = e.t; reason = e.reason; rssi = e.rssi; durSec = e.dur; txt = discReasonTxt(e.reason);
  return true;
}
uint8_t netKeepaliveMiss() { return kaMiss; }
