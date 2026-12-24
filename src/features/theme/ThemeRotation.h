#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

// One compact list instead of a fixed array of 16 Strings. A comma cannot
// occur in a package ID. Only the settings editor writes this list to flash.
struct ThemeRotation {
  static constexpr unsigned MaxFaces = 16;
  static constexpr unsigned MaxList = MaxFaces * 49 - 1;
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
      if (!n || n > 48 || ++total > int(MaxFaces)) return -1;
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
  enum class Error { None, Object, Ids, Flags, Seconds, TooFew };

  // Validate a partial update against the saved fields before applying any
  // part of the settings transaction. An explicit JSON null is not omission.
  Error validate(JsonObjectConst o) const {
    if (o.isNull()) return Error::Object;
    if ((!o["enabled"].isUnbound() && !o["enabled"].is<bool>()) ||
        (!o["sync"].isUnbound() && !o["sync"].is<bool>())) return Error::Flags;
    if (!o["seconds"].isUnbound() && (!o["seconds"].is<int>() ||
        o["seconds"].as<int>() < 10 || o["seconds"].as<int>() > 3600)) return Error::Seconds;
    const char* list = ids.c_str();
    if (!o["ids"].isUnbound()) {
      JsonString value = o["ids"].as<JsonString>();
      if (!value || value.size() > MaxList || strlen(value.c_str()) != value.size()) return Error::Ids;
      list = value.c_str();
    }
    const int n = count(list);
    if (n < 0) return Error::Ids;
    if (n < 2 && (o["enabled"] | enabled)) return Error::TooFew;
    return Error::None;
  }

  void read(JsonObjectConst o) {
    if (validate(o) != Error::None) return;
    if (!o["ids"].isUnbound()) {
      const char* list = o["ids"].as<const char*>();
      if (!ids.reserve(strlen(list))) return;
      ids = list;
    }
    seconds = o["seconds"] | seconds;
    sync = o["sync"] | sync;
    enabled = o["enabled"] | enabled;
  }

  // At boot a persistent allocation among the JSON blocks can split the
  // free heap. Re-home the list once the document is gone. Keep the original
  // if there is no room for a second copy.
  void relocateIds() {
    if (!ids.length()) return;
    String fresh;
    if (fresh.reserve(ids.length()) && fresh.concat(ids.c_str(), ids.length()))
      ids = std::move(fresh);
  }

  void write(JsonObject o) const {
    o["ids"] = ids;
    o["seconds"] = seconds;
    o["enabled"] = enabled;
    o["sync"] = sync;
  }
};
