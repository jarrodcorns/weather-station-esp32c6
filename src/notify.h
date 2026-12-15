#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

// Push notifications (ntfy.sh and optional Telegram). Messages are queued from anywhere
// (web handlers included) and sent from loop(), one at a time, so a handler never blocks on TLS.
void notifyLoop();
// Admin sign-in events: kind = "ok" | "fail" | "lock". Ignored unless nOn && nAdmin.
void notifyAdmin(const char* kind, const String& detail);
// Queue a test message regardless of the trigger toggles. Returns its sequence number (0 = nothing configured).
uint16_t notifyTest(String& err);
void notifyStatus(JsonObject o);
