#pragma once
#include <Arduino.h>
struct Strip {
  uint8_t uid[7], len, mask;
  uint32_t lot, expiry;
  uint8_t state, category;
  uint16_t flags;
};
bool cardBegin();
bool readStrip(Strip &s);
bool writeStrip(const Strip &s, uint8_t state, uint8_t category, uint16_t flags);
String stripId(const Strip &s);
