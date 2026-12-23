// HaBoot.h — Home Assistant memory, taken once at boot (features/ha).
//
// The screen store (HaScreens) and the MQTT client with its receive buffer
// (MqttClient) are big, and the ESP8266 has little heap. They used to be
// static, so every device carried them whether it used Home Assistant or not.
// Now haBoot() takes them from the heap at the start of setup(), before the
// display, the Wi-Fi and the web server fragment it, and only when Home
// Assistant is wanted. If the heap says no, Home Assistant stays off and the
// state says why; the device does not crash.
//
// "Wanted" is one rule, the one the web page has always shown: a broker host is
// set (see haWanted). There is no other switch. Changing the host between two
// hosts still takes effect at once (the client reconnects). Switching Home
// Assistant on or off, that is, filling or clearing the host, takes effect at
// the next boot, because that is when the memory is taken or given back.
#pragma once
#include "config.h"
#if WITH_HA
#include "Settings.h"

enum HaState : uint8_t {
  HA_STATE_OFF,         // not wanted at boot: nothing was taken
  HA_STATE_READY,       // store and client are in memory
  HA_STATE_NO_MEMORY,   // wanted, but the heap had no room; nothing is held
  HA_STATE_SAFE_MODE,   // wanted, but the last boot crashed: kept out, like the rest of the loop
};

// Home Assistant is wanted when a broker host is set.
inline bool haWanted(const Settings& s) { return s.ha.brokerHost.length() > 0; }

// Call once, at the start of setup() right after the settings are loaded.
// (Called again it starts over: it gives back what it holds first.)
HaState haBoot(bool wanted, bool safeMode);
HaState haState();

// The screen store while Home Assistant is not shown (#254). The store is
// HA_MAX_SCREENS screens in one block: 4 x 1,448 B = 5,792 B on the ESP8266,
// where a standard image with a broker set was short of the heap an HTTPS
// fetch needs (TlsGate.h) by about that much. There it is held only while
// Home Assistant is the display mode or a page of the carousel (`shown`, from
// main.cpp: appHaShown), as the ticker's price block is (#204). The MQTT
// client stays: brightness and availability work as before.
//
// While the store is given back the device does not subscribe to the screen
// topic, and a screen that arrives anyway is dropped before it is parsed.
// Nothing is lost that was published with the retain flag, as the docs ask:
// when Home Assistant is shown again the store is taken, loads
// /ha_screens.json and the client subscribes again, so the broker sends its
// retained copies, exactly as after a boot. A slot deleted on the broker
// meanwhile comes back from the file, as it does on a device that was off.
// The ESP32 images have the heap and keep the store whenever a broker is set.
#if defined(SMALLTV_FAMILY_ESP8266)
constexpr bool kHaStoreOnDemand = true;
#else
constexpr bool kHaStoreOnDemand = false;
#endif
constexpr bool haStoreWanted(bool shown, bool onDemand = kHaStoreOnDemand) { return shown || !onDemand; }

// Take or give back the store to follow `shown`. Does nothing unless the boot
// left Home Assistant ready, so a device without a broker host, in safe mode
// or without room at boot is as before. Call after haBoot() in setup() and
// from loop(): a store that finds no room is tried again once a second, and
// haProblem() says "memory" meanwhile.
void haStoreSync(bool shown);

// What the web page should tell the user, or nullptr when there is nothing to
// say. `wantedNow` is haWanted() of the settings as they are now, which can
// differ from what the boot saw if the host was changed since.
//   "memory"  wanted, but the boot found no room (restart; leave the host blank to stop trying),
//             or the store found none when Home Assistant was put on screen later (a restart takes it first)
//   "safe"    wanted, but the device is in safe mode after a crash
//   "reboot"  the setting changed since boot: restart to switch it on or off
const char* haProblem(bool wantedNow);
#endif  // WITH_HA
