#include "card.h"
#include "pin_definitions.h"
#include "settings.h"
#include <MFRC522.h>
#include <SPI.h>
#include <cstring>
namespace {
MFRC522 dev(pins::ReaderCS, 0xff);
struct Session {
  ~Session() {
    dev.PICC_HaltA();
    dev.PCD_StopCrypto1();
  }
};
uint32_t le32(const byte *p) {
  return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
uint16_t crc(const byte *p, int n) {
  uint16_t x = 0xffff;
  while (n--) {
    x ^= uint16_t(*p++) << 8;
    for (int i = 0; i < 8; i++) {
      x = (x & 0x8000) ? (x << 1) ^ 0x1021 : x << 1;
    }
  }
  return x;
}
bool selectTag() {
  byte atqa[2], n = 2;
  dev.PCD_StopCrypto1();
  if (dev.PICC_WakeupA(atqa, &n) != MFRC522::STATUS_OK || !dev.PICC_ReadCardSerial()) {
    return false;
  }
  if (dev.PICC_GetType(dev.uid.sak) != MFRC522::PICC_TYPE_MIFARE_1K ||
      (dev.uid.size != 4 && dev.uid.size != 7)) {
    return false;
  }
  MFRC522::MIFARE_Key k;
  memcpy(k.keyByte, RFID_KEY_A, 6);
  return dev.PCD_Authenticate(MFRC522::PICC_CMD_MF_AUTH_KEY_A, 4, &k, &dev.uid) ==
         MFRC522::STATUS_OK;
}
bool block(byte address, byte *out) {
  byte data[18], n = 18;
  if (dev.MIFARE_Read(address, data, &n) != MFRC522::STATUS_OK || n < 16) {
    return false;
  }
  memcpy(out, data, 16);
  return true;
}
bool decode(Strip &s) {
  byte a[16], b[16];
  if (!block(4, a) || !block(5, b) || memcmp(a, "NG01", 4) || a[13] != 0 ||
      crc(a, 14) != (a[14] | uint16_t(a[15]) << 8)) {
    return false;
  }
  s = {};
  s.len = dev.uid.size;
  memcpy(s.uid, dev.uid.uidByte, s.len);
  s.lot = le32(a + 4);
  s.expiry = le32(a + 8);
  s.mask = a[12];
  if (!s.lot || !s.expiry || !s.mask || (s.mask & 128)) {
    return false;
  }
  bool empty = true;
  for (byte v : b) {
    if (v) {
      empty = false;
    }
  }
  if (empty) {
    return true;
  }
  if (b[0] != 0x4e || b[1] != 1 || b[2] < 1 || b[2] > 3 || b[3] >= 7 || b[6] != s.len ||
      memcmp(b + 7, s.uid, s.len) || crc(b, 14) != (b[14] | uint16_t(b[15]) << 8)) {
    return false;
  }
  s.state = b[2];
  s.category = b[3];
  s.flags = b[4] | uint16_t(b[5]) << 8;
  return true;
}
} // namespace
bool cardBegin() {
  SPI.begin(pins::SpiClock, pins::Miso, pins::Mosi, pins::ReaderCS);
  dev.PCD_Init();
  byte v = dev.PCD_ReadRegister(MFRC522::VersionReg);
  return v != 0 && v != 0xff;
}
bool readStrip(Strip &s) {
  Session session;
  return RFID_KEY_CONFIGURED && selectTag() && decode(s);
}
String stripId(const Strip &s) {
  char out[15] = {};
  for (unsigned i = 0; i < s.len; i++) {
    snprintf(out + 2 * i, 3, "%02X", s.uid[i]);
  }
  return String(out);
}
bool writeStrip(const Strip &s, byte state, byte category, uint16_t flags) {
  Session session;
  Strip current{};
  if (!selectTag() || !decode(current) || current.len != s.len ||
      memcmp(current.uid, s.uid, s.len) || current.lot != s.lot || current.expiry != s.expiry ||
      current.mask != s.mask) {
    return false;
  }
  if (current.state == state) {
    return current.category == category && current.flags == flags;
  }
  if ((state == 1 && current.state != 0) ||
      (state > 1 && (current.state != 1 || current.category != category))) {
    return false;
  }
  byte b[16] = {0x4e, 1, state, category, byte(flags), byte(flags >> 8), s.len};
  memcpy(b + 7, s.uid, s.len);
  uint16_t sum = crc(b, 14);
  b[14] = sum;
  b[15] = sum >> 8;
  byte back[16];
  return dev.MIFARE_Write(5, b, 16) == MFRC522::STATUS_OK && block(5, back) && !memcmp(b, back, 16);
}
