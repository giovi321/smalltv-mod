#include "UsageClient.h"
#include "TlsGate.h"
#include "TlsCost.h"
#include "Platform.h"
#include "WaitingStream.h"
#include <ArduinoJson.h>
#include <math.h>

static UsageData g_usage;
static uint32_t  g_nextPollMs = 0;
static bool      g_inited = false;

// ---------------------------------------------------------------------------
void usageInit(const Settings& s) {
  (void)s;
  g_usage.clear();
  g_nextPollMs = millis();
  g_inited = true;
}

void usageForceRefresh() { g_nextPollMs = millis(); }

const UsageData& usageGet() { return g_usage; }

bool usageFresh(uint32_t withinMs) {
  return g_usage.valid && (millis() - g_usage.lastOkMs) <= withinMs;
}

// ---- prompt activity ---------------------------------------------------------
// Kept apart from g_usage: usageInit() clears that on every settings save.
static UsageActivity g_act = ACT_IDLE;
static uint32_t      g_actSinceMs = 0;

bool usageSetActivity(const String& state) {
  UsageActivity a;
  if (state == "running")   a = ACT_RUNNING;
  else if (state == "done") a = ACT_DONE;
  else if (state == "idle") a = ACT_IDLE;
  else return false;
  g_act = a;
  g_actSinceMs = millis();
  return true;
}

UsageActivity usageActivity() {
  uint32_t age = millis() - g_actSinceMs;
  if ((g_act == ACT_RUNNING && age > USAGE_ACT_RUNNING_MS) ||
      (g_act == ACT_DONE && age > USAGE_ACT_DONE_MS))
    g_act = ACT_IDLE;
  return g_act;
}

// ---- parse: usage contract -------------------------------------------------
// { "s":29, "sr":142, "w":4, "wr":9876, "st":"allowed", "ok":true }
//   s  = 5h utilization %        sr = minutes until 5h reset
//   w  = 7d utilization %        wr = minutes until 7d reset
//   st = rate-limit status       ok = false => explicit "no data"
static void usageFilter(JsonDocument& f) {
  f["s"] = true; f["sr"] = true; f["w"] = true;
  f["wr"] = true; f["st"] = true; f["ok"] = true;
}

static bool applyUsageDoc(UsageData& d, JsonDocument& doc) {
  if (doc["ok"].is<bool>() && doc["ok"].as<bool>() == false) return false;
  if (!doc["s"].is<float>() && !doc["s"].is<int>()) return false;   // require at least session %

  d.sessionPct      = constrain(doc["s"].as<float>(), 0.0f, 100.0f);
  d.weeklyPct       = constrain(doc["w"] | 0.0f, 0.0f, 100.0f);
  d.sessionResetMin = doc["sr"] | 0;
  d.weeklyResetMin  = doc["wr"] | 0;
  strlcpy(d.status, doc["st"] | "", sizeof(d.status));

  d.valid = true;
  d.error = false;
  d.lastOkMs = millis();
  return true;
}

static bool parseUsage(UsageData& d, Stream& stream) {
  JsonDocument filter; usageFilter(filter);
  JsonDocument doc;
  if (deserializeJson(doc, stream, DeserializationOption::Filter(filter))) return false;
  return applyUsageDoc(d, doc);
}

// Pushed payload (POST /api/usage): same contract, parsed from a String body.
bool usageApply(const String& body) {
  JsonDocument filter; usageFilter(filter);
  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) return false;
  return applyUsageDoc(g_usage, doc);
}

// ---- one HTTP(S) GET + parse (mirrors StockClient::fetchUrl) ----------------
static bool fetchUsage(const Settings& s) {
  const String& url = s.usage.usageUrl;
  if (url.length() < 8) return false;
  bool https = url.startsWith("https://");

  TlsCostScope cost;   // diagnostic build (TlsCost.h): before the client, so it outlives it
  std::unique_ptr<NetClient> client;
  if (https) {
    if (!tlsHeapReady(2048)) return false;   // total + largest block + Wi-Fi SDK reserve (TlsGate.h); skip, don't crash
    cost.begin(TC_USAGE, 2048);
    client.reset(platformMakeSecureClient(2048));   // LAN / self-hosted endpoint
  } else {
    client.reset(new WiFiClient());
  }

  HTTPClient http;
  http.setTimeout(s.httpTimeout);
  http.setReuse(false);
  // HTTP/1.0 so the server can't reply with chunked framing: parseUsage reads the
  // raw stream via getStream(), which neither core de-chunks (same as StockClient).
  http.useHTTP10(true);
  if (!http.begin(*client, url)) return false;
  http.addHeader("Accept", "application/json");

  int code = http.GET();
  tlsCostCode(code);
  if (code != HTTP_CODE_OK) { http.end(); return false; }

  WaitingStream body(http.getStream(), s.httpTimeout);   // see WaitingStream.h
  bool ok = parseUsage(g_usage, body);
  http.end();
  return ok;
}

// ---------------------------------------------------------------------------
void usageService(const Settings& s) {
  if (!g_inited) usageInit(s);
  if ((int32_t)(millis() - g_nextPollMs) < 0) return;

  if (!fetchUsage(s)) g_usage.error = true;   // keep stale data, flag the error

  g_nextPollMs = millis() + (uint32_t)s.usage.pollSec * 1000UL;
}
