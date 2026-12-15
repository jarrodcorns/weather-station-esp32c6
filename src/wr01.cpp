#include "wr01.h"
#include "pins.h"
#include "settings.h"
#include "gust_ok.h"
#if defined(ESP8266)
#include <SoftwareSerial.h>
static SoftwareSerial ss;
#else
#include "platform.h"
static HardwareSerial& ss = Serial1;   // ESP32: hardware UART1 on any pins (pins.h)
#endif

WrLive wr;
static char line[400];
static size_t lineLen = 0;
static WrSampleCb sampleCb = nullptr;
static uint32_t lastGoodMs = 0, lastBaudSwitch = 0, lastPoll = 0, lastInstLineMs = 0;
static const uint32_t BAUDS[] = {115200, 9600, 19200, 38400, 57600, 14400, 4800};
static int baudIdx = -1;
static bool modbus = false;
static uint8_t mbBuf[64];
static size_t mbLen = 0;

void wrOnSample(WrSampleCb cb) { sampleCb = cb; }

static void openPort(uint32_t baud) {
  ss.end();
  // 512 byte RX buffer: one JSON report is ~260 bytes.
  // IMPORTANT: pass the ISR (edge) buffer size explicitly. The default is
  // bufCapacity*(2+databits) = 5120 uint32 = 20 KB of heap, which starved the heap in 1.2.0.
#if defined(ESP8266)
  ss.begin(baud, SWSERIAL_8N1, PIN_WR_RX, PIN_WR_TX, false, 512, 1024);   // 1024 edge slots = 4 KB (was 6 KB)
#else
  ss.setRxBufferSize(1024);
  ss.begin(baud, SERIAL_8N1, PIN_WR_RX, PIN_WR_TX);
#endif
  wr.baud = baud;
  lineLen = 0;
  Serial.printf("[wr01] serial %lu baud (%s)\n", (unsigned long)baud, modbus ? "modbus" : "text");
}

void wrBegin() {
  modbus = cfg.wrMode == "modbus";
  pinMode(PIN_WR_ALM, INPUT_PULLUP);
  openPort(cfg.wrBaud);
  lastGoodMs = lastBaudSwitch = millis();
}

bool wrLinkOk() { return wr.lastFrameMs && millis() - wr.lastFrameMs < 10000; }

int wrApplyOffset(int dir) {
  if (dir <= 0 || dir > 360) return -1;  // 0 = invalid per manual
  float d = fmodf(dir + cfg.vaneOffset + 720.0f, 360.0f);
  return (int)lroundf(d) % 360;
}

static void calibrate(WrFrame& in) {
  const float k = cfg.speedFactor, r = cfg.rainPerTip / 0.2794f;  // WR-01 counts 0.2794 mm/tip by default
  WrPeriod* ps[] = {&in.inst, &in.p2m, &in.p10m, &in.custom};
  for (auto p : ps) { if (p->speed > 0) p->speed *= k; if (p->gust > 0) p->gust *= k; }
  if (in.rain1h > 0) in.rain1h *= r;
  if (in.rain24h > 0) in.rain24h *= r;
  if (in.rainTotal > 0) in.rainTotal *= r;
  // Drop impossible / spiky gusts (and speeds) so they never reach the live view or the flyability window.
  float ref = -1;
  WrPeriod* psan[] = {&in.inst, &in.p2m, &in.p10m, &in.custom};
  bool hs[] = {in.hasInst, in.has2m, in.has10m, in.hasCustom};
  for (int i = 0; i < 4; i++) if (hs[i] && psan[i]->speed > ref) ref = psan[i]->speed;
  for (int i = 0; i < 4; i++) {
    if (!hs[i]) continue;
    if (psan[i]->speed >= 0 && !avgPlausible(psan[i]->speed)) psan[i]->speed = -1;
    if (!gustPlausible(psan[i]->gust, ref)) psan[i]->gust = -1;
  }
}

static SpeedFilter instFilter;

static void merge(WrFrame in, bool sample) {
  calibrate(in);
  // Skip a garbled instant sample (impossible value or a one-frame spike); the rest of the minute still records.
  if (in.hasInst && !instFilter.accept(in.inst.speed)) { in.hasInst = false; sample = false; wr.badLines++; }
  WrFrame& f = wr.f;
  if (in.hasInst) { f.inst = in.inst; f.hasInst = true; }
  if (in.has2m) { f.p2m = in.p2m; f.has2m = true; }
  if (in.has10m) { f.p10m = in.p10m; f.has10m = true; }
  if (in.hasCustom) { f.custom = in.custom; f.hasCustom = true; }
  if (in.hasRain) {
    f.rain1h = in.rain1h; f.rain24h = in.rain24h; f.rainTotal = in.rainTotal;
    f.lastRainMin = in.lastRainMin; f.hasRain = true;
  }
  f.kind = in.kind;
  wr.kind = in.kind;
  wr.lastFrameMs = lastGoodMs = millis();
  wr.frames++;
  if (in.hasInst) wr.rawDir = in.inst.dir;
  if (sample && sampleCb) sampleCb(f);
}

static void handleLine() {
  line[lineLen] = 0;
  char* s = line;
  while (*s == ' ' || *s == '\r' || *s == '\n') s++;
  if (!*s) return;
  WrFrame f;
  if (*s == '{') {
    if (wrParseJson(s, f)) { merge(f, f.hasInst); return; }
  } else if (wrParseCsv(s, f)) {
    // CSV: one line per averaging period. Sample on "I" line, or on any line
    // if instantaneous lines are disabled.
    if (f.hasInst) lastInstLineMs = millis();
    bool sample = f.hasInst || millis() - lastInstLineMs > 5000;
    if (!f.hasInst && sample) { f.inst = f.has2m ? f.p2m : f.custom; f.hasInst = true; }
    merge(f, sample);
    return;
  }
  wr.badLines++;
}

static void textLoop() {
  while (ss.available()) {
    int c = ss.read();
    if (c == '\n') { handleLine(); lineLen = 0; }
    else if (c >= 0 && lineLen < sizeof(line) - 1) line[lineLen++] = (char)c;
    else if (lineLen >= sizeof(line) - 1) lineLen = 0;  // overflow, resync
  }
}

static void modbusLoop() {
  while (ss.available() && mbLen < sizeof(mbBuf)) mbBuf[mbLen++] = ss.read();
  if (mbLen >= 43) {
    WrFrame f;
    // find the frame start (auto text reports may be interleaved)
    for (size_t i = 0; i + 43 <= mbLen; i++) {
      if (mbDecodeBank0(mbBuf + i, mbLen - i, cfg.mbAddr, f)) { merge(f, true); mbLen = 0; break; }
    }
  }
  if (millis() - lastPoll >= 1000) {  // 1 Hz poll of input registers 1..19
    lastPoll = millis();
    mbLen = 0;
    while (ss.available()) ss.read();
    uint8_t req[8];
    mbBuildRead(cfg.mbAddr, 1, 19, req);
    ss.write(req, 8);
  }
}

void wrLoop() {
  if (modbus) modbusLoop(); else textLoop();
  // Auto-baud: if nothing valid for 6 s, cycle through the supported rates (manual p.11)
  if (cfg.wrAutoBaud && millis() - lastGoodMs > 6000 && millis() - lastBaudSwitch > 6000) {
    lastBaudSwitch = millis();
    baudIdx = (baudIdx + 1) % (sizeof(BAUDS) / sizeof(BAUDS[0]));
    openPort(BAUDS[baudIdx]);
  }
}

String wrCommand(const String& cmd, uint32_t waitMs) {
  // Any command pauses auto reports for 3 s (manual p.5)
  while (ss.available()) ss.read();
  ss.print(cmd);
  ss.print("\r\n");
  String out;
  uint32_t t0 = millis();
  while (millis() - t0 < waitMs) {
    while (ss.available()) {
      char c = ss.read();
      if (out.length() < 600) out += c;
    }
    delay(5);
    yield();
  }
  lineLen = 0;
  return out;
}
