// Pre-set phone-hotspot credentials, used ONLY when no saved STA network exists
// (fresh board / no EEPROM record / migrating from an older firmware without one).
// Behaves like "Save only": the board keeps retrying with backoff until it is in range.
//
// Copy this file to src/default_sta.h (git-ignored) and put your own network there,
// or leave the empty strings to start with no pre-set network (join it later from Settings -> Wi-Fi).
#pragma once
#define DEFAULT_STA_SSID ""
#define DEFAULT_STA_PASS ""
