// HaBoot.cpp — see HaBoot.h.
#include "HaBoot.h"
#if WITH_HA
#include "HaScreens.h"
#include "MqttClient.h"
#include "IramHeap.h"

static HaState g_state = HA_STATE_OFF;
static bool     g_storeShort = false;   // shown, but the heap had no room for the store
static uint32_t g_storeTry = 0;         // millis() of the last try

HaState haBoot(bool wanted, bool safeMode) {
  g_storeShort = false;
  haScreensFree();   // started over: nothing from an earlier call is kept
  mqttFree();
  if (!wanted) return g_state = HA_STATE_OFF;
  // Safe mode takes nothing: the web UI there must keep every byte for an
  // update, and the loop that would use Home Assistant does not run.
  if (safeMode) return g_state = HA_STATE_SAFE_MODE;
  // On the ESP8266 the second heap exists only from here (IramHeap.h): there
  // is none before, so these two are in it ahead of any TLS buffer, whenever
  // the first connection starts.
  iramHeapBegin();
  g_state = HA_STATE_NO_MEMORY;
  // The store first: it is the big block (about 5.8 KB on the ESP8266).
  if (haScreensAlloc()) {
    if (mqttAlloc()) g_state = HA_STATE_READY;
    else haScreensFree();   // all or nothing: a store without a client is dead weight
  }
  return g_state;
}

HaState haState() { return g_state; }

void haStoreSync(bool shown) {
  if (g_state != HA_STATE_READY) return;   // nothing held, nothing to follow
  if (!haStoreWanted(shown)) {
    g_storeShort = false;
    haScreensRelease();   // writes a pending change first; harmless without a store
    return;
  }
  if (haScreensHeld()) return;
  const uint32_t now = millis();
  if (g_storeShort && (uint32_t)(now - g_storeTry) < 1000) return;
  g_storeTry = now;
  g_storeShort = !haScreensAlloc();
  // The saved screens at once; MqttClient.cpp sees the store and subscribes,
  // and the broker's retained copies follow.
  if (!g_storeShort) haScreensBegin();
}

const char* haProblem(bool wantedNow) {
  if (wantedNow) {
    switch (g_state) {
      case HA_STATE_NO_MEMORY: return "memory";
      case HA_STATE_SAFE_MODE: return "safe";
      case HA_STATE_OFF:       return "reboot";   // switched on since boot
      case HA_STATE_READY:     return g_storeShort ? "memory" : nullptr;
    }
  }
  // Switched off since boot: the memory is given back at the next boot. When
  // the boot found no room there is nothing held and nothing to restart for.
  return g_state == HA_STATE_READY ? "reboot" : nullptr;
}
#endif  // WITH_HA
