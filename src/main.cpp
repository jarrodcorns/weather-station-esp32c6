// Sedgefield Wind - ESP8266 / ESP32-C3 / ESP32-C6 hotspot dashboard for the Argent Data WR-01 wind/rain interface
#include <Arduino.h>
#include <LittleFS.h>
#include "pins.h"
#include "settings.h"
#include "wr01.h"
#include "store.h"
#include "netsvc.h"
#include "webapi.h"
#include "notify.h"
#include "platform.h"

static void onSample(const WrFrame& f) {
  storeSample(f, wrApplyOffset(f.inst.dir));
  ledWrite(!ledRead());  // blink on every WR-01 report
}

static void heapLog(const char* stage) {
  Serial.printf("[heap] %-14s free %5u  maxBlock %5u\n", stage, ESP.getFreeHeap(), platMaxBlock());
}

void setup() {
  Serial.begin(115200);  // USB serial stays free for logs
  delay(50);
#if defined(ESP8266)
  Serial.printf("\n\nSedgefield Wind %s\n", FW_VERSION);
#else
  Serial.printf("\n\nSedgefield Wind %s (%s)\n", FW_VERSION, PLAT_CHIP);
#endif
  heapLog("boot");
  if (PIN_LED >= 0) pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_FLASH_BTN, INPUT_PULLUP);
  ledWrite(!PIN_LED_ON);
  if (!LittleFS.begin()) {
    Serial.println("[fs] mount failed - formatting");
    LittleFS.format();
    LittleFS.begin();
  }
  heapLog("littlefs");
  cfg.load();
  heapLog("cfg.load");
  storeBegin();
  heapLog("storeBegin");
  wrOnSample(onSample);
  wrBegin();
  heapLog("wrBegin");
  netBegin();
  heapLog("netBegin");
  webBegin();
  heapLog("webBegin");
  Serial.printf("[main] ready, heap %u (max block %u). Join Wi-Fi '%s' and open http://192.168.4.1\n", ESP.getFreeHeap(), platMaxBlock(), cfg.apSsid.c_str());
}

// Hold the NodeMCU FLASH button (GPIO0) for 6 s while running -> restore default
// hotspot SSID/password, admin password, clear home Wi-Fi, then restart.
// (Do not hold it while plugging in/resetting: GPIO0 low at boot = flash mode.)
static void checkFactoryButton() {
  static uint32_t downSince = 0;
  if (millis() < 3000) return;  // ignore the boot phase
  if (digitalRead(PIN_FLASH_BTN) == LOW) {
    if (!downSince) downSince = millis();
    uint32_t held = millis() - downSince;
    ledWrite((millis() / (held > 3000 ? 80 : 300)) % 2);  // blink faster as it nears reset
    if (held > 6000) {
      Serial.println("[main] FLASH held 6 s: restoring default Wi-Fi + admin password");
      cfg.resetNetwork();
      for (int i = 0; i < 20; i++) { ledWrite(i % 2); delay(50); }
      ESP.restart();
    }
  } else downSince = 0;
}

// Loop stage timing (1.2.9 fix): any stage that blocks the loop for > 250 ms is logged on serial and the worst one is
// published in /api/status (loopMaxMs / slowStage), so a stalled web server can be traced to its cause.
uint32_t diagLoopMaxMs = 0, diagSlowCount = 0;
char diagSlowStage[12] = "";
static uint32_t diagWinStart = 0;
static inline void stage(const char* name, uint32_t t0) {
  uint32_t d = millis() - t0;
  if (d > diagLoopMaxMs) { diagLoopMaxMs = d; strlcpy(diagSlowStage, name, sizeof(diagSlowStage)); }
  if (d > 250) { diagSlowCount++; Serial.printf("[slow] %s took %lu ms (heap %u)\n", name, (unsigned long)d, ESP.getFreeHeap()); }
}

void loop() {
  static uint32_t lastHeapLog = 0;
  uint32_t t;
  if (millis() - diagWinStart > 300000UL) { diagWinStart = millis(); diagLoopMaxMs = 0; diagSlowStage[0] = 0; }   // worst case of the last 5 min
  if (millis() - lastHeapLog > 60000) { lastHeapLog = millis(); heapLog("running"); }
  checkFactoryButton();
  t = millis(); wrLoop();     stage("wr", t);
  t = millis(); webLoop();    stage("web", t);               // web first: a viewer's request is never queued behind storage/net work
  t = millis(); storeLoop();  stage("store", t);
  t = millis(); netLoop();    stage("net", t);
  t = millis(); webLoop();    stage("web", t);
  t = millis(); notifyLoop(); stage("notify", t);
  t = millis(); wrLoop();     stage("wr", t);
}
