// The warm night tint setting (clock.nightWarm): off by default, the JSON round
// trip a settings save and the System tab backup go through, and a config from
// before the setting. Built with the stand-in core headers of the fuzz target
// (see tests/warm/run.sh).
#include <ESP8266WiFi.h>
#include <LittleFS.h>
#include "Settings.h"
#include <ArduinoJson.h>
#include <stdio.h>

// Stand-ins the real Settings.cpp links against (as in tests/sun/test_settings.cpp).
FSClass LittleFS;
EspClass ESP;

static int g_failed = 0, g_checks = 0;
#define CHECK(cond, ...)                                                   \
  do {                                                                     \
    g_checks++;                                                            \
    if (!(cond)) {                                                         \
      g_failed++;                                                          \
      printf("FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond);               \
      printf(__VA_ARGS__);                                                 \
      printf("\n");                                                        \
    }                                                                      \
  } while (0)

static void apply(Settings& s, const char* json) {
  JsonDocument doc;
  if (deserializeJson(doc, json)) { printf("bad test json: %s\n", json); g_failed++; return; }
  settingsApplyJson(s, doc.as<JsonObjectConst>());
}

int main() {
  Settings s;
  s.setDefaults();
  CHECK(!s.clock.nightWarm, "off by default");

  // A save from the settings page.
  apply(s, "{\"clock\":{\"nightEnabled\":true,\"nightWarm\":true}}");
  CHECK(s.clock.nightWarm, "a save turns it on");
  apply(s, "{\"clock\":{\"nightLevel\":20}}");
  CHECK(s.clock.nightWarm, "a save without the key leaves it alone");
  apply(s, "{\"clock\":{\"nightWarm\":1}}");
  CHECK(s.clock.nightWarm, "a number is not a bool: ignored");
  apply(s, "{\"clock\":{\"nightWarm\":\"false\"}}");
  CHECK(s.clock.nightWarm, "a string is not a bool: ignored");
  apply(s, "{\"clock\":{\"nightWarm\":false}}");
  CHECK(!s.clock.nightWarm, "a save turns it off");

  // The file and the backup (with secrets), and the web API output (without).
  s.clock.nightWarm = true;
  JsonDocument file;
  settingsToJson(s, file.to<JsonObject>(), true);
  Settings back;
  back.setDefaults();
  settingsApplyJson(back, file.as<JsonObjectConst>());
  CHECK(back.clock.nightWarm, "survives the round trip");
  JsonDocument api;
  settingsToJson(s, api.to<JsonObject>(), false);
  CHECK(api["clock"]["nightWarm"].is<bool>() && api["clock"]["nightWarm"].as<bool>(), "present in the API output");

  // A config from before the setting.
  Settings old;
  old.setDefaults();
  apply(old, "{\"clock\":{\"tz\":\"Europe/Rome\",\"nightEnabled\":true,\"nightLevel\":10}}");
  CHECK(!old.clock.nightWarm, "an older config stays off");

  if (g_failed) { printf("%d of %d warm settings checks failed\n", g_failed, g_checks); return 1; }
  printf("warm settings tests passed (%d checks)\n", g_checks);
  return 0;
}
