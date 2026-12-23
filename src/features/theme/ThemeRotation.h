#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

// One compact list instead of a fixed array of 16 Strings. A comma cannot
// occur in a package ID. Only the settings editor writes this list to flash.
struct ThemeRotation {
  String ids;
  uint16_t seconds = 60;
  bool enabled = false;
  bool sync = false;

  static bool contains(const char* list, const char* id, size_t length) {
    while (*list) {
      size_t n = strcspn(list, ",");
      if (n == length && !memcmp(list, id, n)) return true;
      list += n;
      if (*list) ++list;
    }
    return false;
  }
  bool includes(const String& id) const {
    return enabled && contains(ids.c_str(), id.c_str(), id.length());
  }
  static int count(const char* list) {
    if (!*list) return 0;
    int total = 0;
    for (;;) {
      size_t n = strcspn(list, ",");
      if (!n || n > 48 || ++total > 16) return -1;
      for (size_t i = 0; i < n; ++i) {
        char c = list[i];
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
            !(c >= '0' && c <= '9') && c != '-' && c != '_') return -1;
      }
      if (!list[n]) return total;
      if (contains(list+n+1, list, n)) return -1;
      list += n+1;
    }
  }
  void read(JsonObjectConst o) {
    if (o.isNull()) return;
    const char* list = o["ids"] | ids.c_str();
    if (strlen(list) > 16*49-1) return;
    const int n = count(list);
    if (n < 0) return;
    if (list != ids.c_str()) {
      if (!ids.reserve(strlen(list))) return;
      ids = list;
    }
    seconds = constrain((o["seconds"] | int(seconds)), 10, 3600);
    sync = o["sync"] | sync;
    enabled = n >= 2 && (o["enabled"] | enabled);
  }
  void write(JsonObject o) const {
    o["ids"] = ids;
    o["seconds"] = seconds;
    o["enabled"] = enabled;
    o["sync"] = sync;
  }
};
