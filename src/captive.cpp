#include "captive.h"
#include "settings.h"
#if defined(ESP8266)
#include <ESP8266WiFi.h>
#endif
#include <WiFiUdp.h>
#include "platform.h"

static WiFiUDP udp;
struct Seen { uint32_t ip; uint32_t ms; };
static Seen seen[12];

void captiveMarkSeen(uint32_t ip) {
  int slot = 0;
  for (int i = 0; i < 12; i++) {
    if (seen[i].ip == ip) { slot = i; break; }
    if (seen[i].ms < seen[slot].ms) slot = i;
  }
  seen[slot].ip = ip; seen[slot].ms = millis() | 1;
}
bool captiveSeen(uint32_t ip) {
  for (auto& s : seen) if (s.ip == ip && s.ms && millis() - s.ms < 7200000UL) return true;
  return false;
}

static const char* const PROBES[] = {
  "connectivitycheck.gstatic.com", "connectivitycheck.android.com", "clients1.google.com", "clients3.google.com",
  "clients.l.google.com", "www.google.com", "play.googleapis.com", "captive.apple.com", "www.apple.com",
  "www.appleiphonecell.com", "www.itools.info", "www.ibook.info", "www.airport.us", "www.thinkdifferent.us",
  "msftconnecttest.com", "www.msftconnecttest.com", "ipv6.msftconnecttest.com", "msftncsi.com", "www.msftncsi.com",
  "detectportal.firefox.com", "nmcheck.gnome.org", "connectivity-check.ubuntu.com", "network-test.debian.org", "cp.cloudflare.com"};

void captiveBegin() { udp.begin(53); }
void captiveStop() { udp.stop(); }

void captiveLoop() {
  int n = udp.parsePacket();
  if (n <= 0) return;
  uint8_t q[256];
  if (n > (int)sizeof(q) || n < 17) { PLAT_UDP_DISCARD(udp); return; }
  udp.read(q, n);
  if (q[2] & 0x80) return;                                    // a response, ignore
  if (((q[4] << 8) | q[5]) != 1 || (q[2] & 0x78)) return;    // exactly one standard query
  // decode QNAME
  char name[100]; int ni = 0, p = 12;
  while (p < n && q[p]) {
    int l = q[p++];
    if (l > 63 || p + l >= n) return;
    if (ni && ni < 98) name[ni++] = '.';
    for (int i = 0; i < l && ni < 98; i++) name[ni++] = tolower(q[p + i]);
    p += l;
  }
  name[ni] = 0; p++;
  if (p + 4 > n) return;
  uint16_t qtype = (q[p] << 8) | q[p + 1];
  int qend = p + 4;

  uint32_t client = udp.remoteIP();
  // Never answer DNS on the STA / phone-hotspot side — that would hijack or stall lookups
  // (including weather.local via the phone's own DNS) and look like a timeout.
  IPAddress rip = udp.remoteIP();
  if (rip[0] != 192 || rip[1] != 168 || rip[2] != 4) return;
  String host = cfg.hostname; host.toLowerCase();
  bool ours = !strcmp(name, host.c_str()) || (!strncmp(name, host.c_str(), host.length()) && !strcmp(name + host.length(), ".local"));
  bool probe = false;
  if (cfg.captive) for (auto d : PROBES) if (!strcmp(name, d)) { probe = true; break; }
  // phone-data mode: after the dashboard was opened, let this phone's checks fail -> "no internet" Wi-Fi
  if (probe && !cfg.probeOnline && captiveSeen(client)) probe = false;
  bool answer = ours || probe;

  uint8_t r[256 + 16];
  memcpy(r, q, qend);
  r[2] = 0x84 | (q[2] & 0x01);          // response, authoritative, keep RD
  r[3] = answer ? 0x00 : 0x05;          // NOERROR / REFUSED
  r[6] = 0; r[7] = (answer && (qtype == 1 || qtype == 255)) ? 1 : 0;
  r[8] = r[9] = r[10] = r[11] = 0;
  int len = qend;
  if (r[7]) {
    const uint8_t a[] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 10, 0, 4, 192, 168, 4, 1};   // A 192.168.4.1, TTL 10 s
    memcpy(r + len, a, sizeof(a)); len += sizeof(a);
  }
  udp.beginPacket(udp.remoteIP(), udp.remotePort());
  udp.write(r, len);
  udp.endPacket();
}
