// NutriGuard sequential reader controller. Calibration is required for analytical verdicts.
#include "settings.h"
#include "calibration.h"
#include "optics.h"
#include "ledger.h"
#include <Arduino.h>
#include <Adafruit_SH110X.h>
#include <Adafruit_MCP23X17.h>
#include <RTClib.h>
#include <WiFi.h>
#include <sys/time.h>
Adafruit_SH1106G oled(128, 64, &Wire, -1);
Adafruit_MCP23X17 buttons;
RTC_DS3231 rtc;
bool clockPresent = false, pwmReady = false, displayReady = false;
volatile bool opened = false;
void IRAM_ATTR lidOpened() { opened = true; }
enum class Step { Menu, Slot, Heat, White, UV, Save, Result, Fault, HardwareFault };
Step step = Step::HardwareFault;
unsigned category = 0, resultPage = 0;
Strip strip{};
assay::RGB raw[assay::Count], norm[assay::Count], uv[assay::Count];
uint16_t flags = 0;
uint32_t entered = 0, stable = 0, lastTherm = 0, lastDraw = 0, lastPoll = 0, lastSync = 0;
bool dwellStarted = false;
bool uploaded = false;
void off() {
  if (pwmReady) {
    ledcWrite(pins::HeatChannel, 0);
    ledcWrite(pins::WhiteChannel, 0);
    ledcWrite(pins::UvChannel, 0);
  }
}
void show(const String &title, const String &message) {
  Serial.println(title + " | " + message);
  if (!displayReady) {
    return;
  }
  oled.clearDisplay();
  oled.setCursor(0, 0);
  oled.setTextColor(SH110X_WHITE);
  oled.setTextSize(1);
  oled.println(title);
  oled.drawFastHLine(0, 11, 128, SH110X_WHITE);
  oled.setCursor(0, 16);
  oled.println(message);
  oled.display();
}
void fault(const String &msg) {
  off();
  step = Step::Fault;
  show("INVALID / STOPPED", msg + "\nReset to return");
}
void menu() {
  off();
  step = Step::Menu;
  show("Food category", String(category + 1) + "/7 " + assay::Foods[category] +
                            "\n\nLeft / Right\nSelect to confirm");
}
bool closed() { return digitalRead(pins::Lid) == LOW; }
bool safe() { return closed() && !opened; }
uint32_t nowUTC() {
  time_t t = time(nullptr);
  return t >= 1704067200LL && t < 4102444800LL ? uint32_t(t) : 0;
}
float temperature() {
  uint32_t mv = 0;
  for (int i = 0; i < 8; i++) {
    mv += analogReadMilliVolts(pins::Ntc);
  }
  float v = mv / 8.f;
  if (v < 80 || v > 3050) {
    return NAN;
  }
  float r = limits::Rpull * v / (limits::RailMv - v);
  return 1.f / (1.f / 298.15f + logf(r / limits::R25) / limits::Beta) - 273.15f;
}
uint8_t edges() {
  static uint8_t last = 0, debounced = 0;
  static uint32_t changed = 0;
  uint8_t val = (~buttons.readGPIOAB()) & 15;
  if (val != last) {
    last = val;
    changed = millis();
  }
  if (val == debounced || millis() - changed < 35) {
    return 0;
  }
  uint8_t edge = val & ~debounced;
  debounced = val;
  return edge;
}
void result() {
  step = Step::Result;
  String text = assay::Foods[category];
  unsigned matches = 0;
  for (int d = 0; d < assay::Count; d++) {
    if (flags & assay::zoneBit(d)) {
      matches++;
    }
  }
  if (matches) {
    unsigned idx = 0;
    for (int d = 0; d < assay::Count; d++) {
      if (flags & assay::zoneBit(d)) {
        if (idx++ == resultPage % matches) {
          text += "\n" + String(assay::Names[d]);
          break;
        }
      }
    }
  } else {
    text += "\nSelected panel clear";
  }
  text += uploaded ? "\nUploaded" : "\nSaved / sync queued";
  if (matches > 1) {
    text += "\nRight: next finding";
  }
  show(flags ? "SCREENING: FAIL" : "SCREENING: PASS", text);
}
void verify() {
  if (millis() - entered > limits::SlotWaitMs) {
    fault("Card / shutter timeout");
    return;
  }
  if (!closed() || millis() - lastPoll < 250) {
    return;
  }
  lastPoll = millis();
  opened = false;
  if (!safe() || !readStrip(strip) || !safe()) {
    return;
  }
  if (hasPending(strip)) {
    if (!finishCard(strip, flags, category)) {
      fault("Card journal recovery failed");
      return;
    }
    resultPage = 0;
    uploaded = false;
    result();
    return;
  }
  uint32_t utc = nowUTC();
  if (!utc) {
    fault("Set trusted UTC clock");
    return;
  }
  if (utc >= strip.expiry) {
    fault("Expired strip");
    return;
  }
  if (strip.state) {
    fault("Used / interrupted strip");
    return;
  }
  if (!(strip.mask & assay::zoneBit(category))) {
    fault("Incompatible strip");
    return;
  }
  const auto &p = profiles[category];
  if (!assay::ready(p, category) || p.lot != strip.lot || p.sensorPID != opticsPID()) {
    fault("Calibration required for lot / camera");
    return;
  }
  if (!safe() || !writeStrip(strip, 1, category, 0) || !safe()) {
    fault("Cannot reserve strip");
    return;
  }
  step = Step::Heat;
  entered = millis();
  lastTherm = entered - 100;
  dwellStarted = false;
  show("Incubation", "Warming to 37 C");
}
void heat() {
  if (millis() - lastTherm < 100) {
    return;
  }
  lastTherm = millis();
  float t = temperature();
  if (!isfinite(t) || t < 0 || t >= limits::TripC) {
    fault("Thermal cutoff / sensor");
    return;
  }
  const auto &p = profiles[category];
  if (millis() - entered > limits::WarmupMs + p.dwellMs) {
    fault("Thermal timeout");
    return;
  }
  if (t >= limits::TargetC - limits::ToleranceC && t <= limits::TargetC + limits::ToleranceC) {
    if (!dwellStarted) {
      dwellStarted = true;
      stable = millis();
    }
    if (millis() - stable >= p.dwellMs) {
      off();
      step = Step::White;
      show("Optics", "Capturing white frame");
      return;
    }
  } else {
    dwellStarted = false;
  }
  if (!safe()) {
    fault("Shutter opened");
    return;
  }
  const int duty = constrain(int(45.f + 80.f * (limits::TargetC - t)), 0, 255);
  ledcWrite(pins::HeatChannel, duty);
  if (millis() - lastDraw > 750) {
    lastDraw = millis();
    show("Incubation", String(t, 1) + " C\nStable " +
                           String(dwellStarted ? (millis() - stable) / 1000 : 0) + " s");
  }
}
bool initHardware() {
  if (!Wire.begin(pins::Sda, pins::Scl, 100000)) {
    return false;
  }
  Wire.setTimeOut(35);
  displayReady = oled.begin(pins::OLED, true);
  if (!displayReady || !buttons.begin_I2C(pins::Keys)) {
    return false;
  }
  for (int i = 0; i < 4; i++) {
    buttons.pinMode(i, INPUT_PULLUP);
  }
  clockPresent = rtc.begin();
  if (clockPresent && !rtc.lostPower()) {
    auto date = rtc.now();
    if (date.isValid() && date.year() >= 2024) {
      timeval tv{(time_t)date.unixtime(), 0};
      settimeofday(&tv, nullptr);
    }
  }
  if (!ledgerBegin() || !cardBegin() || !opticsBegin()) {
    return false;
  }
  const int gp[] = {pins::Heater, pins::White, pins::Uv};
  const int ch[] = {pins::HeatChannel, pins::WhiteChannel, pins::UvChannel};
  for (int i = 0; i < 3; i++) {
    if (!ledcSetup(ch[i], 5000, 8)) {
      return false;
    }
    ledcWrite(ch[i], 0);
    ledcAttachPin(gp[i], ch[i]);
  }
  pwmReady = true;
  return true;
}
void setup() {
  pinMode(pins::Heater, OUTPUT);
  digitalWrite(pins::Heater, LOW);
  pinMode(pins::White, OUTPUT);
  digitalWrite(pins::White, LOW);
  pinMode(pins::Uv, OUTPUT);
  digitalWrite(pins::Uv, LOW);
  pinMode(pins::Lid, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(pins::Lid), lidOpened, RISING);
  Serial.begin(115200);
  analogSetPinAttenuation(pins::Ntc, ADC_11db);
  if (!initHardware()) {
    off();
    show("Hardware setup failed", "Check OLED, FS, RFID, camera / PSRAM. Reboot after repair.");
    return;
  }
  if (WIFI_NAME[0]) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(WIFI_NAME, WIFI_PASSWORD);
    configTime(0, 0, "pool.ntp.org", "time.google.com");
  }
  menu();
}
void loop() {
  delay(4);
  if (step == Step::HardwareFault) {
    return;
  }
  if ((step == Step::Heat || step == Step::White || step == Step::UV || step == Step::Save) &&
      !safe()) {
    fault("Shutter opened");
    return;
  }
  uint8_t pressed = edges();
  if (pressed & 8) {
    menu();
    return;
  }
  const auto &p = profiles[category];
  switch (step) {
  case Step::Menu:
    if (pressed & 3) {
      category = (category + ((pressed & 1) ? 6 : 1)) % 7;
      menu();
    }
    if (pressed & 4) {
      if (!RFID_KEY_CONFIGURED) {
        fault("Provision RFID key");
        break;
      }
      entered = millis();
      step = Step::Slot;
      show("Insert strip", "Close shutter. Reading RFID...");
    }
    break;
  case Step::Slot:
    verify();
    break;
  case Step::Heat:
    heat();
    break;
  case Step::White:
    if (!captureDots(p, false, raw, safe) || !assay::normalize(p, raw, norm)) {
      fault("White / blank / control invalid");
      break;
    }
    step = Step::UV;
    show("Optics", "Reading fluorescence");
    break;
  case Step::UV:
    if (!captureDots(p, true, uv, safe) || !assay::evaluate(p, category, raw, norm, uv, flags)) {
      fault("UV / optical range invalid");
      break;
    }
    step = Step::Save;
    break;
  case Step::Save: {
    off();
    uint32_t stamp = nowUTC();
    if (!stamp || stamp >= strip.expiry) {
      fault("Clock / expiry invalid");
      break;
    }
    if (!stageResult(strip, category, flags, stamp, p, raw, uv)) {
      fault("Local journal failed");
      break;
    }
    if (!safe() || !finishCard(strip, flags, category)) {
      fault("Reseat same card to finish save");
      break;
    }
    resultPage = 0;
    uploaded = false;
    result();
    break;
  }
  case Step::Result:
    if (pressed & 2) {
      resultPage++;
      result();
    }
    break;
  default:
    break;
  }
  if ((step == Step::Menu || step == Step::Result) && millis() - lastSync > 20000) {
    lastSync = millis();
    const String synced = syncOne();
    if (step == Step::Result && synced.length() && synced == recordId(strip)) {
      uploaded = true;
      result();
    }
  }
}
