#pragma once
// Pin plan per board. Change the numbers for your own board here (or override any of them with
// -D PIN_WR_RX=... in platformio.ini build_flags); nothing else in the code hard-codes a pin.
// Every pin is a plain GPIO number on the ESP32 boards.
//
// PIN_LED_ON is the level that lights the LED (LOW for the usual active-low on-board LEDs).

#if defined(ESP8266)
// ---- NodeMCU v2/v3 (ESP-12E/F, CH340/CH9102) pin plan ----
// Avoid boot-strap pins D3(GPIO0), D4(GPIO2), D8(GPIO15) and keep RX/TX (GPIO3/1)
// for the USB serial monitor / flashing.
#ifndef PIN_WR_RX
#define PIN_WR_RX      D5   // GPIO14 <- WR-01 "TX"  (3.3 V TTL out)
#endif
#ifndef PIN_WR_TX
#define PIN_WR_TX      D6   // GPIO12 -> WR-01 "RX"  (3.3 V only, not 5 V tolerant)
#endif
#ifndef PIN_WR_ALM
#define PIN_WR_ALM     D7   // GPIO13 <- WR-01 "ALM" (open drain, optional, uses INPUT_PULLUP)
#endif
#define PIN_GSM_RX     D1   // GPIO5  <- modem TXD
#define PIN_GSM_TX     D2   // GPIO4  -> modem RXD
#define PIN_GSM_PWRKEY D0   // GPIO16 -> modem PWRKEY (optional; via NPN if board needs active low)
#define PIN_LED        LED_BUILTIN  // GPIO2 (D4), active low
#define PIN_FLASH_BTN  D3   // GPIO0 'FLASH' button (to GND). Hold 6 s after boot = Wi-Fi/admin reset
#define PIN_LABEL_RX   "D5 / GPIO14"
#define PIN_LABEL_TX   "D6 / GPIO12"
#define PIN_LABEL_ALM  "D7 / GPIO13"

#elif defined(CONFIG_IDF_TARGET_ESP32C3)
// ---- ESP32-C3 SuperMini / ESP32-C3-DevKitM-1 (4 MB flash) ----
// Avoided: GPIO2, GPIO8, GPIO9 (strapping), GPIO11-17 (SPI flash), GPIO18/19 (native USB),
// GPIO20/21 (UART0 = ROM boot log / flashing). GPIO3/4/5 are plain GPIOs on both boards and sit
// next to each other on the SuperMini header. The WR-01 uses the hardware UART1 (Serial1).
#ifndef PIN_WR_RX
#define PIN_WR_RX      4    // GPIO4 <- WR-01 "TX"
#endif
#ifndef PIN_WR_TX
#define PIN_WR_TX      5    // GPIO5 -> WR-01 "RX" (3.3 V)
#endif
#ifndef PIN_WR_ALM
#define PIN_WR_ALM     3    // GPIO3 <- WR-01 "ALM" (open drain, INPUT_PULLUP)
#endif
#ifndef PIN_LED
#define PIN_LED        8    // SuperMini blue LED (active low). On the DevKitM-1 GPIO8 is the RGB LED data line (harmless)
#endif
#define PIN_FLASH_BTN  9    // BOOT button (to GND). Hold 6 s after boot = Wi-Fi/admin reset
#define PIN_LABEL_RX   "GPIO4"
#define PIN_LABEL_TX   "GPIO5"
#define PIN_LABEL_ALM  "GPIO3"

#elif defined(CONFIG_IDF_TARGET_ESP32C6)
// ---- ESP32-C6-DevKitC-1 / ESP32-C6 SuperMini (4 MB or larger flash) ----
// Avoided: GPIO4, GPIO5, GPIO8, GPIO9, GPIO15 (strapping: MTMS, MTDI, GPIO8/9, GPIO15),
// GPIO12/13 (native USB), GPIO16/17 (UART0 = boot log / flashing), GPIO24-30 (SPI flash).
// (The earlier RX5/TX4 idea used two strapping pins, so it was dropped.) GPIO18/19/20 are plain
// GPIOs broken out on both the DevKitC-1 and the SuperMini. The WR-01 uses UART1 (Serial1).
#ifndef PIN_WR_RX
#define PIN_WR_RX      20   // GPIO20 <- WR-01 "TX"
#endif
#ifndef PIN_WR_TX
#define PIN_WR_TX      19   // GPIO19 -> WR-01 "RX" (3.3 V)
#endif
#ifndef PIN_WR_ALM
#define PIN_WR_ALM     18   // GPIO18 <- WR-01 "ALM" (open drain, INPUT_PULLUP)
#endif
#ifndef PIN_LED
#define PIN_LED        -1   // no plain LED on the DevKitC-1 (GPIO8 is an RGB LED). Set e.g. 15 for the SuperMini's LED
#endif
#define PIN_FLASH_BTN  9    // BOOT button (to GND). Hold 6 s after boot = Wi-Fi/admin reset
#define PIN_LABEL_RX   "GPIO20"
#define PIN_LABEL_TX   "GPIO19"
#define PIN_LABEL_ALM  "GPIO18"

#else
#error "No pin plan for this board in pins.h"
#endif

#ifndef PIN_LED_ON
#define PIN_LED_ON     LOW
#endif

// LED helpers that do nothing when PIN_LED is -1.
static inline void ledWrite(int level) { if (PIN_LED >= 0) digitalWrite(PIN_LED, level); }
static inline int ledRead() { return PIN_LED >= 0 ? digitalRead(PIN_LED) : 0; }
