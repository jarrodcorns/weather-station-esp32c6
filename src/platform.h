#pragma once
// Thin platform layer: the same sources build for the ESP8266 (NodeMCU), ESP32-C3 and ESP32-C6.
// Everything chip-specific that the rest of the firmware needs goes through here, so the ESP8266
// build compiles to exactly the same calls it always made.
#include <Arduino.h>

#if defined(ESP8266)
  #include <ESP8266WiFi.h>
  // (ESP8266mDNS.h / flash_hal.h are included only by netsvc.cpp / webapi.cpp, exactly as before the port)
  #define WebSrv ESP8266WebServer   // store.h / webapi.cpp include <ESP8266WebServer.h> themselves
  #define PLAT_CHIP "ESP8266"
  #define PLAT_BOARD "esp8266"
  // Plain macros so the ESP8266 build compiles to exactly the calls it made before the port.
  #define platMaxBlock()        ESP.getMaxFreeBlockSize()
  #define platHeapFrag()        ESP.getHeapFragmentation()
  #define platResetReason()     ESP.getResetReason()
  #define platResetInfo()       ESP.getResetInfo()
  #define platChipId()          String(ESP.getChipId(), HEX)
  #define platFlashSize()       ESP.getFlashChipRealSize()
  #define platRandom()          ESP.random()
  #define platWifiNoSleep()     WiFi.setSleepMode(WIFI_NONE_SLEEP)
  #define platWifiMaxTxPower()  WiFi.setOutputPower(20.5f)
  #define platSetHostname(h)    WiFi.hostname(h)
  #define platFsPartSize()      ((size_t)FS_end - (size_t)FS_start)
  #define platAvailForWrite(c)  (c).availableForWrite()
  #define platFsInfo(fi)        LittleFS.info(fi)
  #define PLAT_U_FS U_FS
  #define PLAT_UDP_DISCARD(u) (u).flush()
  #define PLAT_UPDATE_ERR() Update.getErrorString()
#elif defined(ESP32)
  #include <LittleFS.h>
  #include <WiFi.h>
  #include <WebServer.h>
  #include <ESPmDNS.h>
  #include <esp_system.h>
  #include <esp_heap_caps.h>
  #include <esp_partition.h>
  #include <esp_mac.h>
  #include <lwip/sockets.h>
  typedef WebServer WebSrv;
  #if defined(CONFIG_IDF_TARGET_ESP32C3)
    #define PLAT_CHIP "ESP32-C3"
    #define PLAT_BOARD "esp32c3"
  #elif defined(CONFIG_IDF_TARGET_ESP32C6)
    #define PLAT_CHIP "ESP32-C6"
    #define PLAT_BOARD "esp32c6"
  #else
    #define PLAT_CHIP "ESP32"
    #define PLAT_BOARD "esp32"
  #endif
  static inline uint32_t platMaxBlock() { return heap_caps_get_largest_free_block(MALLOC_CAP_8BIT); }
  static inline uint32_t platHeapFrag() {
    uint32_t f = ESP.getFreeHeap(), m = platMaxBlock();
    return f ? 100 - (m * 100UL) / f : 0;
  }
  // Reset reasons use the same words as the ESP8266 core so the dashboard / boot log read the same.
  static inline String platResetReason() {
    switch (esp_reset_reason()) {
      case ESP_RST_POWERON:   return "Power On";
      case ESP_RST_EXT:       return "External System";
      case ESP_RST_SW:        return "Software/System restart";
      case ESP_RST_PANIC:     return "Exception";
      case ESP_RST_INT_WDT:   return "Hardware Watchdog";
      case ESP_RST_TASK_WDT:  return "Software Watchdog";
      case ESP_RST_WDT:       return "Hardware Watchdog";
      case ESP_RST_DEEPSLEEP: return "Deep-Sleep Wake";
      case ESP_RST_BROWNOUT:  return "Brownout";
      case ESP_RST_USB:       return "USB reset";
      case ESP_RST_JTAG:      return "JTAG reset";
      default:                return "Unknown";
    }
  }
  static inline String platResetInfo() { return "esp_reset_reason " + String((int)esp_reset_reason()); }
  static inline String platChipId() { return String((uint32_t)(ESP.getEfuseMac() >> 24) & 0xFFFFFF, HEX); }
  static inline uint32_t platFlashSize() { return ESP.getFlashChipSize(); }
  static inline uint32_t platRandom() { return esp_random(); }
  static inline void platWifiNoSleep() { WiFi.setSleep(false); }
  static inline void platWifiMaxTxPower() { WiFi.setTxPower(WIFI_POWER_19_5dBm); }
  static inline void platSetHostname(const String& h) { WiFi.setHostname(h.c_str()); }
  static inline size_t platFsPartSize() {
    const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
    return p ? p->size : 0;
  }
  // ESP8266-style FSInfo so the same "FSInfo fi; platFsInfo(fi);" code works on both chips.
  struct FSInfo { size_t totalBytes = 0, usedBytes = 0; };
  static inline void platFsInfo(FSInfo& fi) { fi.totalBytes = LittleFS.totalBytes(); fi.usedBytes = LittleFS.usedBytes(); }
  // ESP32 NetworkClient does not implement availableForWrite(); ask lwIP whether the socket can take data now.
  static inline int platAvailForWrite(WiFiClient& c) {
    int fd = c.fd();
    if (fd < 0) return 0;
    fd_set s; FD_ZERO(&s); FD_SET(fd, &s);
    struct timeval tv = {0, 0};
    return select(fd + 1, nullptr, &s, nullptr, &tv) > 0 ? 1436 : 0;
  }
  #define PLAT_U_FS U_SPIFFS
  #define PLAT_UDP_DISCARD(u) (u).clear()
  #define PLAT_UPDATE_ERR() String(Update.errorString())
  #ifndef ENC_TYPE_NONE
  #define ENC_TYPE_NONE WIFI_AUTH_OPEN
  #endif
  #ifdef ENABLE_GSM
    #error "The GSM (4G modem) build is ESP8266-only for now. Build the wifi env for ESP32-C3 / ESP32-C6."
  #endif
#else
  #error "Unsupported chip: build for ESP8266, ESP32-C3 or ESP32-C6"
#endif
