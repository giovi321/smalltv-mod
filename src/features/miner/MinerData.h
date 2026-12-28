#pragma once
#include <ArduinoJson.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

namespace miner {
// Only literal private IPv4 addresses. Never accept a URL, DNS name or port.
inline bool localIP(const char* p) {
  unsigned oct[4] = {};
  for (int i = 0; i < 4; ++i) {
    const char* start = p;
    while (*p >= '0' && *p <= '9') {
      if (p - start >= 3) return false;
      oct[i] = oct[i]*10 + (*p++ - '0');
    }
    if (start == p || oct[i] > 255 || (p-start > 1 && *start == '0')) return false;
    if (i < 3 && *p++ != '.') return false;
  }
  return !*p && oct[3] && oct[3] != 255 &&
    (oct[0] == 10 || (oct[0] == 192 && oct[1] == 168) ||
     (oct[0] == 172 && oct[1] >= 16 && oct[1] <= 31));
}

struct Reading {
  float th = NAN, asic = NAN, vrm = NAN, watts = NAN, ping = NAN, rejects = NAN;
  uint32_t blocks = 0;
  uint8_t counter = 0;
  char model[15] = "Miner";
};

struct Alert {
  uint32_t previous = 0;
  uint8_t source = 0;
  bool pending = false;
  void observe(const Reading& r, bool enabled) {
    if (!enabled) pending = false;
    if (!r.counter) return;
    if (enabled && r.counter == source && r.blocks > previous) pending = true;
    previous = r.blocks;
    source = r.counter;
  }
};

inline float number(JsonVariantConst v) {
  if (!v.is<float>()) return NAN;
  float n = v.as<float>();
  return isfinite(n) && n >= 0 ? n : NAN;
}

template<class Input> bool decode(Input& input, Reading& r, const char** reason = nullptr) {
  JsonDocument keep, doc;
  for (const char* key : {"deviceModel","ASICModel","hashRate_10m","temp","vrTemp","power",
                          "lastpingrtt","responseTime","sharesAccepted","sharesRejected",
                          "foundBlocks","totalFoundBlocks","blockFound"}) keep[key] = true;
  if (keep.overflowed()) {
    if (reason) *reason = "Filter memory";
    return false;
  }
  const auto err = deserializeJson(doc, input, DeserializationOption::Filter(keep),
                                   DeserializationOption::NestingLimit(8));
  if (err || doc.overflowed()) {
    if (reason) *reason = err ? err.c_str() : "JSON memory";
    return false;
  }
  r.th = number(doc["hashRate_10m"]) / 1000.0f;
  r.asic = number(doc["temp"]);
  r.vrm = number(doc["vrTemp"]);
  r.watts = number(doc["power"]);
  r.ping = number(doc["lastpingrtt"]);
  if (!isfinite(r.ping)) r.ping = number(doc["responseTime"]);
  if (!isfinite(r.th)) {
    if (reason) *reason = "No hashRate_10m";
    return false;
  }
  const float good = number(doc["sharesAccepted"]), bad = number(doc["sharesRejected"]);
  if (good + bad > 0) r.rejects = 100.0f * bad / (good + bad);
  if (doc["totalFoundBlocks"].is<uint32_t>()) r.counter = 1;
  else if (doc["foundBlocks"].is<uint32_t>()) r.counter = 2;
  else if (doc["blockFound"].is<uint32_t>()) r.counter = 3;
  if (r.counter) {
    const char* key = r.counter == 1 ? "totalFoundBlocks" : r.counter == 2 ? "foundBlocks" : "blockFound";
    r.blocks = doc[key].as<uint32_t>();
  }
  const char* model = doc["deviceModel"] | (doc["ASICModel"] | "AxeOS");
  for (unsigned i = 0; i < sizeof(r.model)-1 && model[i]; ++i) {
    r.model[i] = (model[i] >= 32 && model[i] <= 126) ? model[i] : '?';
    r.model[i+1] = 0;
  }
  return true;
}
} // namespace miner
