// HaBoot.cpp — see HaBoot.h.
#include "HaBoot.h"
#if WITH_HA
#include "HaScreens.h"
#include "MqttClient.h"
#include "IramHeap.h"

static HaState g_state = HA_STATE_OFF;

HaState haBoot(bool wanted, bool safeMode) {
  haScreensFree();   // started over: nothing from an earlier call is kept
  mqttFree();
  if (!wanted) return g_state = HA_STATE_OFF;
  // Safe mode takes nothing: the web UI there must keep every byte for an
  // update, and the loop that would use Home Assistant does not run.
  if (safeMode) return g_state = HA_STATE_SAFE_MODE;
  // On the ESP8266 the second heap exists only from here, sized for these
  // two (IramHeap.h): there is none before, so no TLS buffer can be in it
  // ahead of them, whenever the first connection starts.
  iramHeapBegin();
  g_state = HA_STATE_NO_MEMORY;
  // The store first: it is the big block (about 5.8 KB on the ESP8266).
  if (haScreensAlloc()) {
    if (mqttAlloc()) g_state = HA_STATE_READY;
    else haScreensFree();   // all or nothing: a store without a client is dead weight
  }
  // Whatever of the second heap these did not take must not go to TLS.
  iramHeapClose();
  return g_state;
}

HaState haState() { return g_state; }

const char* haProblem(bool wantedNow) {
  if (wantedNow) {
    switch (g_state) {
      case HA_STATE_NO_MEMORY: return "memory";
      case HA_STATE_SAFE_MODE: return "safe";
      case HA_STATE_OFF:       return "reboot";   // switched on since boot
      case HA_STATE_READY:     return nullptr;
    }
  }
  // Switched off since boot: the memory is given back at the next boot. When
  // the boot found no room there is nothing held and nothing to restart for.
  return g_state == HA_STATE_READY ? "reboot" : nullptr;
}
#endif  // WITH_HA
