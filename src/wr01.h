#pragma once
#include <Arduino.h>
#include "wr01_parse.h"

// Live state of the WR-01 link (values already corrected by cfg.vaneOffset).
struct WrLive {
  WrFrame f;                 // latest merged frame
  uint32_t lastFrameMs = 0;  // millis() of last valid frame
  uint32_t frames = 0, badLines = 0;
  uint32_t baud = 0;
  char kind = 0;             // 'J','C','M'
  int rawDir = -1;           // instant dir before offset
};

extern WrLive wr;
void wrBegin();
void wrLoop();                       // call often
bool wrLinkOk();
// Send a plain-text command (manual p.5) and collect the reply for `waitMs`.
String wrCommand(const String& cmd, uint32_t waitMs = 1200);
// Callback for each new instantaneous sample (1 Hz typ.)
typedef void (*WrSampleCb)(const WrFrame& f);
void wrOnSample(WrSampleCb cb);
int wrApplyOffset(int dir);          // 1..360 -> corrected 0..359, -1 invalid
