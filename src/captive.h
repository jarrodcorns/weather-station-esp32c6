#pragma once
// Captive portal: our own tiny DNS + the "seen client" table shared with the web server.
//
// How phones are handled (see the Help page in the dashboard):
//  * A phone that has not opened the dashboard yet: OS connectivity checks (generate_204,
//    hotspot-detect, connecttest...) resolve to 192.168.4.1 and get a redirect, so the phone
//    pops up its "sign in to network" window showing the dashboard.
//  * Once the phone has loaded the dashboard it is remembered (by IP, 2 h).
//    - default "phone data" mode (probeOnline = false): its checks now fail cleanly, so the
//      phone marks this Wi-Fi as "connected, no internet", keeps it, and sends internet traffic
//      over mobile data - which is how the browser reaches Open-Meteo for the forecast.
//    - probeOnline = true: its checks get the expected "success" answers, so the phone treats
//      the Wi-Fi as normal and never nags (but then it will not use mobile data alongside).
//  * Every other hostname gets DNS REFUSED (no fake address), so a phone that does use this
//    DNS fails fast instead of hanging, and the OS can fall back to mobile data.
#include <Arduino.h>
void captiveBegin();
void captiveStop();
void captiveLoop();
void captiveMarkSeen(uint32_t ip);
bool captiveSeen(uint32_t ip);
