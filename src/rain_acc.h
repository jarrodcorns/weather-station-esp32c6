#pragma once
// Pure (no Arduino) rain-total integrator for the WR-01 tipping bucket.
// The WR-01 exposes a running rain_total in mm. We turn that into deltas,
// ignoring single-frame spikes and large "reset" jumps that used to inflate "today".
#include <stdint.h>
#include <math.h>

#ifndef RAIN_DEFAULT_TIP_MM
#define RAIN_DEFAULT_TIP_MM 0.2794f
#endif

struct RainAcc {
  float last = -1;       // last accepted rain_total (mm); < 0 = not locked yet
  float pending = -1;    // candidate from unconfirmed frame(s)
  uint8_t pendN = 0;     // consistent frames seen for `pending`
  float today = 0;       // mm since local midnight (caller may overwrite via recompute)
  uint32_t tips = 0;     // accepted tips since boot
  uint32_t tipsToday = 0;
  uint32_t seq = 0;      // increments on every accepted tip event (for the live pulse)
};

struct RainDelta {
  float add = 0;         // mm to add to the minute accumulator
  bool tip = false;
  uint32_t tips = 0;
  const char* ev = nullptr;  // "lock" | "tip" | "hold" | "spike" | "reset" | "reset-add"
};

static inline float rainTipMm(float tipMm) {
  return (tipMm >= 0.05f && tipMm <= 5.0f) ? tipMm : RAIN_DEFAULT_TIP_MM;
}

static inline uint32_t rainTipsFromMm(float mm, float tipMm) {
  int n = (int)floorf(mm / tipMm + 0.5f);
  if (n < 1) n = 1;
  return (uint32_t)n;
}

// Hourly-equivalent rate from tips in a window, fading to 0 after the last tip.
static inline float rainRateMmH(float mmWindow, uint32_t windowSec, uint32_t secSinceLast) {
  if (mmWindow <= 0.0001f || windowSec == 0) return 0;
  if (secSinceLast >= windowSec) return 0;
  float rate = mmWindow / (float)windowSec * 3600.0f;
  return rate * (1.0f - (float)secSinceLast / (float)windowSec);
}

// Feed one WR-01 rain_total reading (mm). Returns a delta to apply, or add=0.
inline RainDelta rainAccept(RainAcc& st, float total, float tipMm) {
  RainDelta o;
  if (!(total >= 0)) return o;
  tipMm = rainTipMm(tipMm);
  const float maxDelta = tipMm * 10.0f + 0.05f;  // <= 10 tips in one frame
  const float eps = tipMm * 0.25f;               // rounding slop (~0.07 mm)

  auto same = [&](float a, float b) { return fabsf(a - b) <= eps; };
  auto clearPend = [&]() { st.pending = -1; st.pendN = 0; };
  auto hold = [&](float v) {
    if (st.pending >= 0 && same(v, st.pending)) st.pendN++;
    else { st.pending = v; st.pendN = 1; }
  };

  if (st.last < 0) {
    // First observations after boot: lock the current total, do not add it
    // (it may include rain from before today / before this boot).
    hold(total);
    if (st.pendN >= 2) { st.last = total; clearPend(); o.ev = "lock"; }
    else o.ev = "hold";
    return o;
  }

  float d = total - st.last;
  if (d > eps) {
    hold(total);
    o.ev = "hold";
    if (st.pendN < 2) return o;
    d = total - st.last;
    clearPend();
    if (d > maxDelta) {
      // Confirmed jump that is not a plausible burst of tips: adopt the new
      // total so we resync, but do not add it to today.
      st.last = total;
      o.ev = "spike";
      return o;
    }
    if (d > eps) {
      o.add = d;
      o.tips = rainTipsFromMm(d, tipMm);
      o.tip = true;
      st.last = total;
      st.today += d;
      st.tips += o.tips;
      st.tipsToday += o.tips;
      st.seq++;
      o.ev = "tip";
    }
    return o;
  }

  if (d < -eps) {
    // Apparent counter reset (WR-01 power-cycle, !1000=1, or a drop after a spike).
    hold(total);
    o.ev = "hold";
    if (st.pendN < 2) return o;
    clearPend();
    st.last = total;
    // Only add the new total if it is a small number of tips that could have
    // arrived between the reset and this confirmed reading. A large "new total"
    // is treated as a resync, not as rainfall.
    if (total > eps && total <= maxDelta) {
      o.add = total;
      o.tips = rainTipsFromMm(total, tipMm);
      o.tip = true;
      st.today += o.add;
      st.tips += o.tips;
      st.tipsToday += o.tips;
      st.seq++;
      o.ev = "reset-add";
    } else {
      o.ev = "reset";
    }
    return o;
  }

  // Unchanged (or within slop): the pending candidate, if any, was a blip.
  clearPend();
  return o;
}
