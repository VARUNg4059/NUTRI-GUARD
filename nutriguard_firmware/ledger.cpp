#include "ledger.h"
#include "settings.h"
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
String recordId(const Strip &s) {
  char lot[9];
  snprintf(lot, sizeof(lot), "%08lX", (unsigned long)s.lot);
  return String(lot) + "-" + stripId(s);
}
static String path(const Strip &s, const char *ext) { return "/" + recordId(s) + ext; }
bool ledgerBegin() { return LittleFS.begin(false); }
bool hasPending(const Strip &s) { return LittleFS.exists(path(s, ".tag")); }
bool stageResult(const Strip &s, unsigned category, uint16_t flags, uint32_t timestamp,
                 const assay::Profile &p, const assay::RGB white[], const assay::RGB uv[]) {
  String pending = path(s, ".tag"), queued = path(s, ".out");
  if (LittleFS.exists(pending) || LittleFS.exists(queued)) {
    return false;
  }
  DynamicJsonDocument json(6144);
  json["schema"] = 1;
  json["id"] = recordId(s);
  json["strip_id"] = stripId(s);
  json["batch_id"] = s.lot;
  json["expires_utc"] = s.expiry;
  json["observed_utc"] = timestamp;
  json["category"] = category;
  json["food"] = assay::Foods[category];
  json["profile_revision"] = p.revision;
  json["sensor_pid"] = p.sensorPID;
  json["flag_mask"] = flags;
  json["result"] = flags ? "FAIL" : "PASS";
  auto findings = json.createNestedArray("findings");
  for (int i = 0; i < assay::Count; i++) {
    if (flags & assay::zoneBit(i)) {
      findings.add(assay::Names[i]);
    }
  }
  auto zones = json.createNestedArray("dots");
  for (int i = 0; i < assay::Count; i++) {
    auto d = zones.createNestedObject();
    d["name"] = assay::Names[i];
    auto w = d.createNestedArray("white");
    w.add(white[i].r);
    w.add(white[i].g);
    w.add(white[i].b);
    auto u = d.createNestedArray("uv");
    u.add(uv[i].r);
    u.add(uv[i].g);
    u.add(uv[i].b);
  }
  if (json.overflowed()) {
    return false;
  }
  // Single writer. Only a fully written, parseable record can enter the pending journal.
  auto f = LittleFS.open("/stage.tmp", "w");
  if (!f) {
    return false;
  }
  const size_t expected = measureJson(json), written = serializeJson(json, f);
  f.flush();
  f.close();
  if (written != expected) {
    return false;
  }
  f = LittleFS.open("/stage.tmp", "r");
  if (!f || f.size() != expected) {
    return false;
  }
  json.clear();
  bool ok = !deserializeJson(json, f) && json["id"].as<String>() == recordId(s);
  f.close();
  return ok && LittleFS.rename("/stage.tmp", pending);
}
bool finishCard(const Strip &s, uint16_t &flags, unsigned &category) {
  String name = path(s, ".tag");
  auto f = LittleFS.open(name, "r");
  if (!f) {
    return false;
  }
  DynamicJsonDocument j(6144);
  bool valid = !deserializeJson(j, f);
  f.close();
  if (!valid || j["id"].as<String>() != recordId(s) ||
      j["expires_utc"].as<uint32_t>() != s.expiry) {
    return false;
  }
  const unsigned storedCategory = j["category"] | 999u;
  const unsigned storedFlags = j["flag_mask"] | 0xffffu;
  if (storedCategory >= assay::Categories || (storedFlags & ~assay::Mask[storedCategory])) {
    return false;
  }
  category = storedCategory;
  flags = storedFlags;
  if (!writeStrip(s, flags ? 3 : 2, category, flags)) {
    return false;
  }
  return LittleFS.rename(name, path(s, ".out"));
}
String syncOne() {
  if (WiFi.status() != WL_CONNECTED || !ROOT_CA[0] || !API_TOKEN[0] ||
      !String(API_URL).startsWith("https://")) {
    return String();
  }
  static String previous;
  auto dir = LittleFS.open("/");
  String name, first;
  for (auto f = dir.openNextFile(); f; f = dir.openNextFile()) {
    String test = f.path();
    if (test.endsWith(".out")) {
      if (!first.length() || test < first) {
        first = test;
      }
      if (test > previous && (!name.length() || test < name)) {
        name = test;
      }
    }
  }
  dir.close();
  if (!name.length()) {
    name = first;
  }
  if (!name.length()) {
    return String();
  }
  previous = name;
  auto f = LittleFS.open(name, "r");
  if (!f) {
    return String();
  }
  String body = f.readString();
  f.close();
  if (!body.length()) {
    return String();
  }
  String id = name.substring(1, name.length() - 4);
  WiFiClientSecure tls;
  tls.setCACert(ROOT_CA);
  tls.setHandshakeTimeout(4);
  HTTPClient http;
  http.setConnectTimeout(3000);
  http.setTimeout(3500);
  if (!http.begin(tls, API_URL)) {
    return String();
  }
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Authorization", String("Bearer ") + API_TOKEN);
  http.addHeader("Idempotency-Key", id);
  int status = http.POST(body);
  if (status == 200 || status == 201) {
    StaticJsonDocument<192> ack;
    if (!deserializeJson(ack, http.getString()) && ack["id"].as<String>() == id &&
        ack["stored"] == true) {
      if (LittleFS.remove(name)) {
        http.end();
        return id;
      }
    }
  }
  http.end();
  return String();
}
