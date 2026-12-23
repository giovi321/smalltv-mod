// MqttClient.cpp — see MqttClient.h for the contract and the wire topics.
#include "MqttClient.h"
#include "config.h"
#if WITH_HA
#include <PubSubClient.h>
#include <new>
#include "Platform.h"   // brings in WiFi.h / ESP8266WiFi.h per target
#include "Net.h"
#include "HaScreens.h"
#include "DebouncedSave.h"
#include "IramHeap.h"

// Defined in main.cpp — re-resolve effective brightness now (the same call the
// web UI's /api/config handler makes after a save).
extern void appApplyBrightness();
// Defined in main.cpp — every mode frees what it can rebuild (a running theme
// on the ESP8266), as before the web UI's settings save.
extern void appRelease();

// Reconnect backoff: 5 s after a failure, doubling up to a 60 s cap; reset on
// a successful connect.
#define MQTT_RETRY_MIN_MS  5000UL
#define MQTT_RETRY_MAX_MS 60000UL

// Delay between the last brightness/set command and the saveSettings() write:
// a dragged slider can flap, so the flash write waits for quiet.
#define MQTT_SAVE_DEBOUNCE_MS 5000UL
// A write that failed (out of memory) is tried again this much later. Each
// try can free the running theme, so not more often than this.
#define MQTT_SAVE_RETRY_MS 30000UL

static Settings*    S = nullptr;

// Everything the connection needs, from mqttAlloc() at boot and only when
// Home Assistant is wanted, so an image with it compiled in but off does not
// pay for it (#134): the socket, the client and its receive buffer
// (MQTT_MAX_PACKET_SIZE bytes, taken by its constructor), the broker snapshot
// and the topics.
struct MqttHeap {
  WiFiClient   tcp;    // before `mqtt`, which is built on it
  PubSubClient mqtt;

  // Snapshot of what the current connection (or attempt) was made with; a save
  // from the web UI that changes any of it forces a reconnect.
  char     connHost[MAX_HA_HOST_LEN] = "";
  uint16_t connPort = 0;
  char     connUser[MAX_HA_USER_LEN] = "";
  char     connPass[MAX_HA_PASS_LEN] = "";

  // Topics built once from the hostname at mqttBegin(): a hostname change comes
  // with a WiFi change, which reboots, so they can't go stale within a boot.
  char availTopic[96];    // smalltv/<hostname>/availability (also the LWT)
  char screenSub[104];    // smalltv/<hostname>/screen/+
  char stateTopic[104];   // smalltv/<hostname>/brightness
  char setTopic[112];     // smalltv/<hostname>/brightness/set
  char discTopic[128];    // homeassistant/number/smalltv_<hostname>_brightness/config

  // Subscribed to screenSub on the current connection. It follows the screen
  // store, which is given back while Home Assistant is not shown (HaBoot.h).
  bool screensSubscribed = false;

  MqttHeap() : mqtt(tcp) {}
};
#if SMALLTV_IRAM_HEAP
// The second heap is sized for the client and its buffer (IramHeap.h).
static_assert(sizeof(MqttHeap) == IRAM_MQTT_BYTES, "update IRAM_MQTT_BYTES in IramHeap.h");
static_assert(MQTT_MAX_PACKET_SIZE == IRAM_MQTT_BUF_BYTES, "update IRAM_MQTT_BUF_BYTES in IramHeap.h");
#endif
static MqttHeap* H = nullptr;
// &H->mqtt, or null: mqttLoop(), mqttConnected() and mqttPublish() check it.
static PubSubClient* g_mqtt = nullptr;

static uint32_t g_backoffMs   = MQTT_RETRY_MIN_MS;
static uint32_t g_nextAttempt = 0;

static int      g_pubBrightness = -1;   // last value sent to the state topic
static bool     g_haOnline = false;     // HA announced a restart: re-announce
static DebouncedSave g_save(MQTT_SAVE_DEBOUNCE_MS, MQTT_SAVE_RETRY_MS);   // brightness/set

// The screen topic follows the store: subscribed while there is one, so the
// broker sends its retained screens when the store comes back, and not
// otherwise, so no screen is received only to be dropped. A call the client
// refuses is made again at the next loop.
static void followScreenStore() {
  const bool want = haScreensHeld();
  if (want == H->screensSubscribed) return;
  if (want ? g_mqtt->subscribe(H->screenSub) : g_mqtt->unsubscribe(H->screenSub)) H->screensSubscribed = want;
}

static bool brokerChanged() {
  return H->connPort != S->ha.brokerPort
      || strncmp(H->connHost, S->ha.brokerHost.c_str(), MAX_HA_HOST_LEN)
      || strncmp(H->connUser, S->ha.brokerUser.c_str(), MAX_HA_USER_LEN)
      || strncmp(H->connPass, S->ha.brokerPass.c_str(), MAX_HA_PASS_LEN);
}

// Retained plain-integer state publish. g_pubBrightness is only updated on a
// successful publish, so a failed one is retried by the loop's compare.
static void publishState() {
  char buf[4];
  snprintf(buf, sizeof(buf), "%u", (unsigned)S->brightness);
  if (g_mqtt->publish(H->stateTopic, buf, /*retained=*/true))
    g_pubBrightness = (int)S->brightness;
}

// Home Assistant MQTT discovery: one `number` entity bound to the set/state
// topics, availability via the existing LWT topic. A pathological hostname
// that would truncate the JSON simply skips the publish (state/command topics
// still work; only auto-discovery is lost).
static void publishDiscovery() {
  char payload[512];
  int n = snprintf(payload, sizeof(payload),
    "{\"name\":\"Brightness\",\"uniq_id\":\"smalltv_%s_brightness\","
    "\"cmd_t\":\"%s\",\"stat_t\":\"%s\","
    "\"min\":0,\"max\":100,\"step\":1,\"mode\":\"auto\","
    "\"avty_t\":\"%s\",\"pl_avail\":\"online\",\"pl_not_avail\":\"offline\","
    "\"dev\":{\"ids\":\"smalltv_%s\",\"name\":\"SmallTV %s\",\"mf\":\"SmallTV\"}}",
    S->hostname.c_str(), H->setTopic, H->stateTopic, H->availTopic,
    S->hostname.c_str(), S->hostname.c_str());
  if (n < 0 || (size_t)n >= sizeof(payload)) return;
  g_mqtt->publish(H->discTopic, payload, /*retained=*/true);
}

// Brightness command: a plain integer 0..100 (NOT JSON). Non-numeric payloads
// and trailing garbage are ignored; out-of-range values are clamped. Applied
// through the same resolver the web UI uses and persisted on the debounce
// timer, so a flapping slider costs at most one flash write per quiet spell.
static void onBrightnessSet(const uint8_t* payload, unsigned int len) {
  char buf[8];
  if (!len || len >= sizeof(buf)) return;
  memcpy(buf, payload, len);
  buf[len] = 0;
  char* end;
  long v = strtol(buf, &end, 10);
  if (end == buf) return;                       // not a number at all
  while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') end++;
  if (*end) return;                             // trailing garbage
  uint8_t val = (uint8_t)constrain((int)v, 0, 100);
  if (S->brightness == val) return;             // no change, nothing to do
  S->brightness = val;
  appApplyBrightness();                         // respects night/auto/manual
  g_save.request(millis());                     // persist once the flap stops
  // The state publish happens from mqttLoop()'s poll-and-compare, same as a
  // web UI change — one code path covers both sources.
}

static void onMessage(char* topic, uint8_t* payload, unsigned int len) {
  if (!strcmp(topic, H->setTopic)) { onBrightnessSet(payload, len); return; }
  // HA announces its restart as "online" on homeassistant/status: the config
  // and state re-send runs from the loop, not from inside this callback.
  if (!strcmp(topic, "homeassistant/status")) {
    if (len == 6 && !memcmp(payload, "online", 6)) g_haOnline = true;
    return;
  }
  // smalltv/<hostname>/screen/<slot> — the slot is everything after the last
  // '/', used as-is (no case folding; the docs' examples are all lowercase).
  const char* slash = strrchr(topic, '/');
  if (!slash || !slash[1]) return;
  haScreensApply(slash + 1, payload, len);
}

bool mqttAlloc() {
  if (H) return true;
  // On the ESP8266 the client and its receive buffer go to the second heap
  // (IramHeap.h) when that has room for both: they are touched only when a
  // message arrives or is sent, and about 1.5 KB then stay free in data RAM.
  H = iramFirst(sizeof(MqttHeap) + MQTT_MAX_PACKET_SIZE, []() -> MqttHeap* {
    // The nothrow form: this core has no exceptions, and a plain `new` that
    // fails panics.
    MqttHeap* h = new (std::nothrow) MqttHeap();
    // PubSubClient's constructor takes its buffer with malloc and says nothing
    // when that fails. 2.8.0 records the size even then, so getBufferSize()
    // cannot tell; setBufferSize() returns whether a buffer is there. With one,
    // asking again for the same size keeps it (realloc to the same size); with
    // none, it is a second try at the malloc. Without the buffer every message
    // would be dropped, so that counts as no memory.
    if (h && !h->mqtt.setBufferSize(MQTT_MAX_PACKET_SIZE)) {
      delete h;
      h = nullptr;
    }
    return h;
  });
  if (!H) return false;
  g_mqtt = &H->mqtt;
  g_mqtt->setCallback(onMessage);
  return true;
}

void mqttFree() {
  delete H;
  H = nullptr;
  g_mqtt = nullptr;
}

void mqttBegin(Settings& s) {
  S = &s;
  if (!H) return;   // Home Assistant off at boot: no topics to build
  snprintf(H->availTopic, sizeof(H->availTopic), "smalltv/%s/availability", S->hostname.c_str());
  snprintf(H->screenSub, sizeof(H->screenSub), "smalltv/%s/screen/+", S->hostname.c_str());
  snprintf(H->stateTopic, sizeof(H->stateTopic), "smalltv/%s/brightness", S->hostname.c_str());
  snprintf(H->setTopic, sizeof(H->setTopic), "smalltv/%s/brightness/set", S->hostname.c_str());
  snprintf(H->discTopic, sizeof(H->discTopic),
           "homeassistant/number/smalltv_%s_brightness/config", S->hostname.c_str());
}

bool mqttConnected() { return g_mqtt && g_mqtt->connected(); }

bool mqttPublish(const char* topic, const char* payload, bool retained) {
  if (!mqttConnected()) return false;
  return g_mqtt->publish(topic, payload, retained);
}

void mqttLoop() {
  haScreensService();   // debounced persist, even with no broker configured

  // Debounced brightness persist, also with no broker configured: a command
  // that arrived just before the broker was cleared still lands. The other
  // save paths (web UI) write immediately and don't touch this timer — a
  // later debounced write then simply rewrites the same current settings.
  if (!S) return;
  g_save.service(millis(), [] {
    appRelease();   // building the file's document needs heap a theme holds
    return saveSettings(*S);
  });

  // No client: Home Assistant was off at boot (no broker host then), or the
  // heap had no room, or this is safe mode. A host set since then waits for
  // the next boot, which is when the memory is taken (HaBoot.h).
  if (!g_mqtt) return;

  // No broker configured: the feature is off. Dropping an existing connection
  // here is what turns a cleared broker host into a clean disconnect.
  if (!S->ha.brokerHost.length()) {
    if (g_mqtt->connected()) g_mqtt->disconnect();
    H->connHost[0] = 0;    // counts as "changed" when a host is set again
    return;
  }

  // Only connect while the station is up (never in AP/setup mode).
  if (netMode() != NET_STA || !netConnected()) {
    if (g_mqtt->connected()) g_mqtt->disconnect();
    return;
  }

  if (g_mqtt->connected()) {
    if (brokerChanged()) g_mqtt->disconnect();   // reconnect below, next tick
    else {
      followScreenStore();
      g_mqtt->loop();
      // An HA restart ("online" on homeassistant/status) re-sends the
      // discovery config and forces a state republish.
      if (g_haOnline) {
        g_haOnline = false;
        publishDiscovery();
        g_pubBrightness = -1;
      }
      // Poll-and-compare: any settings.brightness change (web UI, MQTT
      // command, config import) is announced exactly once; an unchanged value
      // is never republished.
      if ((int)S->brightness != g_pubBrightness) publishState();
      return;
    }
  }

  // Disconnected. A settings change retries immediately; failures back off.
  uint32_t now = millis();
  if (brokerChanged()) g_nextAttempt = now;
  if ((int32_t)(now - g_nextAttempt) < 0) return;
  g_nextAttempt = now + g_backoffMs;
  // Double the backoff up to the cap (written out: ESP8266's min() template
  // rejects the mixed uint32_t/unsigned-long types).
  if (g_backoffMs < MQTT_RETRY_MAX_MS / 2) g_backoffMs *= 2;
  else g_backoffMs = MQTT_RETRY_MAX_MS;

  strlcpy(H->connHost, S->ha.brokerHost.c_str(), sizeof(H->connHost));
  H->connPort = S->ha.brokerPort;
  strlcpy(H->connUser, S->ha.brokerUser.c_str(), sizeof(H->connUser));
  strlcpy(H->connPass, S->ha.brokerPass.c_str(), sizeof(H->connPass));

  g_mqtt->setServer(H->connHost, H->connPort);
  // PubSubClient::connect() registers the LWT (retained "offline") and does a
  // synchronous TCP connect — a dead broker IP can stall the loop for the
  // TCP timeout here, once per backoff interval.
  if (!g_mqtt->connect(S->hostname.c_str(),
                      H->connUser[0] ? H->connUser : nullptr,
                      H->connPass[0] ? H->connPass : nullptr,
                      H->availTopic, 0, true, "offline")) {
    return;
  }

  g_backoffMs = MQTT_RETRY_MIN_MS;
  // Both availability messages are retained, so a `mosquitto_sub -C 1` always
  // gets the current state immediately (docs verify it that way).
  g_mqtt->publish(H->availTopic, "online", /*retained=*/true);
  // Brightness entity: discovery config + current state, both retained.
  publishDiscovery();
  publishState();
  H->screensSubscribed = false;   // a new connection has no subscription
  followScreenStore();
  g_mqtt->subscribe(H->setTopic);
  g_mqtt->subscribe("homeassistant/status");
  g_mqtt->loop();
}

#endif  // WITH_HA
