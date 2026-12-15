#pragma once
#include <Arduino.h>

struct WebAsset {
  const char* path;
  const char* mime;
  const uint8_t* data;
  size_t len;
};
const WebAsset* findWebAsset(const char* path);
