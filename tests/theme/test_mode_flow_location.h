// ---- the device location in a data URL ----

// A spec 2 theme with one data source and one text layer that shows its value.
static std::string makeDataPackage(const std::string& id, const std::string& url, bool location) {
  std::string m = "{\"spec\":2,\"theme\":{\"id\":\"" + id + "\",\"name\":\"Test\",\"author\":\"test\",\"version\":\"1\"},"
                  "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},"
                  "\"data\":[{\"id\":\"w\",\"url\":\"" + url + "\",\"interval\":300," + (location ? "\"location\":true," : "") +
                  "\"fields\":[{\"id\":\"temp\",\"path\":\"t\"}]}],"
                  "\"layers\":[{\"id\":\"t00\",\"type\":\"text\",\"x\":8,\"y\":8,\"anchor\":\"top-left\",\"value\":\"{w.temp}\",\"size\":16,\"color\":\"#101010\"}]}";
  std::string out = "STH1";
  put16(out, 1);
  put16(out, 0);
  const std::string path = "theme.json";
  put16(out, unsigned(path.size()));
  put32(out, unsigned(m.size()));
  return out + path + m;
}
static const char* WeatherUrl = "http://a.test/f?latitude={lat}&longitude={lon}&timezone=auto";
// The device is online and the theme runs with the device at `lat`, `lon`. The user has switched the
// location on for the theme (the consent), unless `consent` is false.
static void startOnline(const char* id, float lat, float lon, bool consent = true) {
  reset(MODE_THEME, id);
  WiFi.up = true;
  clientRecords = true;
  fetchedUrls.clear();
  fetchedAt.clear();
  notedOutcomes.clear();
  clientNotes = false;
  clientTakesFetch = true;
  clientAnswer.clear();
  for (Reply& reply : replies) {   // a source with no answer set fails, as it does with no network
    reply.values.clear();
    reply.ok = false;
  }
  cfg.clock.lat = lat;
  cfg.clock.lon = lon;
  g_themeMode.locationConsent().set(id, consent);
}
// The value the theme holds for `key` ("" if none), and the number of values.
static std::string heldValue(const char* key) {
  for (const smalltv::ThemeValue& v : g_themeMode.engine_.values()) if (v.key == key) return v.value;
  return "";
}
// At least one outcome was noted since the start, and every one of them is `outcome`
// (a skipped source notes its outcome at each check; how often is not what these tests are about).
static bool allNotes(int outcome) {
  if (notedOutcomes.empty()) return false;
  for (int noted : notedOutcomes) if (noted != outcome) return false;
  return true;
}

static void testALocationSourceFetchesTheFilledUrl() {
  LittleFS.files["/themes/loc.stheme"] = makeDataPackage("loc", WeatherUrl, true);
  startOnline("loc", 51.5f, 10.25f);
  frames(500);
  CHECK(g_themeMode.error().length() == 0);
  CHECK(fetchedUrls.size() == 1);
  CHECK(!fetchedUrls.empty() && fetchedUrls[0] == "http://a.test/f?latitude=51.50&longitude=10.25&timezone=auto");
  CHECK(notedOutcomes.empty());
  WiFi.up = false;
}
// The template is kept, and the next fetch uses the location of that moment.
static void testAChangedLocationIsUsedByTheNextFetch() {
  LittleFS.files["/themes/loc.stheme"] = makeDataPackage("loc", WeatherUrl, true);
  startOnline("loc", 51.5f, 10.25f);
  frames(500);
  CHECK(fetchedUrls.size() == 1);
  cfg.clock.lat = -33.75f;
  cfg.clock.lon = -70.5f;
  frames(61000);   // the failed fetch is tried again after 60 s
  CHECK(fetchedUrls.size() == 2);
  CHECK(fetchedUrls.size() == 2 && fetchedUrls[1] == "http://a.test/f?latitude=-33.75&longitude=-70.50&timezone=auto");
  WiFi.up = false;
}
// No location: no request at all, and the status says why.
static void testNoLocationMakesNoRequest() {
  LittleFS.files["/themes/loc.stheme"] = makeDataPackage("loc", WeatherUrl, true);
  startOnline("loc", 0.0f, 0.0f);
  frames(500);
  CHECK(g_themeMode.error().length() == 0);
  CHECK(fetchedUrls.empty());
  CHECK(allNotes(3));   // "nolocation"
  // it is not a failed fetch: it is looked at again every few seconds, still no request
  frames(30000);
  CHECK(fetchedUrls.empty() && allNotes(3));
  // the user sets the location: the next look sends the request, with it
  cfg.clock.lat = 12.3456f;
  cfg.clock.lon = -45.6789f;
  frames(10000);
  CHECK(fetchedUrls.size() == 1);
  CHECK(fetchedUrls.size() == 1 && fetchedUrls[0] == "http://a.test/f?latitude=12.35&longitude=-45.68&timezone=auto");
  const size_t notes = notedOutcomes.size();
  frames(10000);
  CHECK(notedOutcomes.size() == notes);   // the source is not skipped any more
  WiFi.up = false;
}
// A source without "location": true is fetched as it is, with or without a location.
static void testAPlainSourceIsNeverFilled() {
  LittleFS.files["/themes/plain.stheme"] = makeDataPackage("plain", "http://a.test/f?x={y}", false);
  startOnline("plain", 0.0f, 0.0f, false);   // a theme with no "location" source needs no consent
  frames(500);
  CHECK(fetchedUrls.size() == 1);
  CHECK(fetchedUrls.size() == 1 && fetchedUrls[0] == "http://a.test/f?x={y}");   // no location needed, nothing filled
  CHECK(notedOutcomes.empty());
  WiFi.up = false;
}
// A client that refuses the fetch (short heap) is not a "no location".
static void testALocationFetchRefusedByTheClientIsNotNoted() {
  LittleFS.files["/themes/loc.stheme"] = makeDataPackage("loc", WeatherUrl, true);
  startOnline("loc", 51.5f, 10.25f);
  clientTakesFetch = false;
  frames(500);
  CHECK(fetchedUrls.size() == 1);
  CHECK(notedOutcomes.empty());
  WiFi.up = false;
}

// A source whose fetch the heap gate refuses (a theme that leaves less than the floor free, FetchFreeHeap) is a
// failed fetch for the schedule (ThemeMode: request->finish(false)): the old values stay, and the source is asked
// again after 1, 2 and 4 minutes, then every interval (300 s here), and never every few seconds. Not a change of
// the floor: it is what the refusal does, measured over one hour of a theme that never gets the heap.
static void testARefusedSourceIsAskedAgainOnTheBackoffNotInATightLoop() {
  LittleFS.files["/themes/ref.stheme"] = makeDataPackage("ref", "http://a.test/f?x=1", false);
  startOnline("ref", 0.0f, 0.0f, false);
  clientTakesFetch = false;
  frames(3600000);
  std::string gaps;
  uint32_t shortest = 0xffffffffu;
  for (size_t i = 1; i < fetchedAt.size(); ++i) {
    const uint32_t gap = fetchedAt[i] - fetchedAt[i - 1];
    if (gap < shortest) shortest = gap;
    gaps += std::to_string(gap / 1000) + " ";
  }
  std::printf("[refused source, one hour] %u requests, gaps in s: %s\n", unsigned(fetchedAt.size()), gaps.c_str());
  CHECK(fetchedAt.size() == 14);   // the count, measured over one hour: at 0, then after 60, 120, 240 s, then every 300 s
  CHECK(shortest >= 60000);        // never a gap under a minute
  for (size_t i = 1; i < 5 && i < fetchedAt.size(); ++i) {
    const uint32_t want = i == 1 ? 60000 : i == 2 ? 120000 : i == 3 ? 240000 : 300000;
    const uint32_t gap = fetchedAt[i] - fetchedAt[i - 1];
    if (!(gap >= want && gap <= want + 1000)) std::printf("gap %u is %u ms, expected %u ms\n", unsigned(i), unsigned(gap), unsigned(want));
    CHECK(gap >= want && gap <= want + 1000);
  }
  CHECK(heldValue("w.temp").empty());
  CHECK(g_themeMode.error().length() == 0);
  WiFi.up = false;
}

// ---- the consent ----
// The location goes into a URL only for a theme the user has switched it on for.
// FetchStats outcome 4 is "noconsent" (/api/status: "fetchLast":"noconsent").

// Not switched on: no request, the status says why, and nothing is read from the location.
static void testNoConsentMakesNoRequest() {
  LittleFS.files["/themes/loc.stheme"] = makeDataPackage("loc", WeatherUrl, true);
  startOnline("loc", 51.5f, 10.25f, false);
  frames(500);
  CHECK(g_themeMode.error().length() == 0);
  CHECK(fetchedUrls.empty());
  CHECK(allNotes(4));   // "noconsent"
  // not a failed fetch: looked at again every few seconds, and still no request
  frames(30000);
  CHECK(fetchedUrls.empty() && allNotes(4));
  frames(40000);
  CHECK(fetchedUrls.empty() && allNotes(4));
  // no URL with the location was ever built
  for (const std::string& url : fetchedUrls) CHECK(url.find("51.5") == std::string::npos);
  // the user switches it on: the next look sends the request, filled, within seconds
  g_themeMode.locationConsent().set("loc", true);
  frames(10000);
  CHECK(fetchedUrls.size() == 1);
  CHECK(fetchedUrls.size() == 1 && fetchedUrls[0] == "http://a.test/f?latitude=51.50&longitude=10.25&timezone=auto");
  WiFi.up = false;
}
// The user is told what the user can change: no consent is said before no location.
static void testNoConsentIsSaidBeforeNoLocation() {
  LittleFS.files["/themes/loc.stheme"] = makeDataPackage("loc", WeatherUrl, true);
  startOnline("loc", 0.0f, 0.0f, false);
  frames(500);
  CHECK(fetchedUrls.empty());
  CHECK(allNotes(4));
  // with the consent and still no location: "nolocation", as before, said at the next look
  g_themeMode.locationConsent().set("loc", true);
  frames(10000);
  CHECK(fetchedUrls.empty());
  CHECK(notedOutcomes.front() == 4 && notedOutcomes.back() == 3);
  WiFi.up = false;
}
// The switch of another theme is not this theme's.
static void testTheConsentOfAnotherThemeIsNotThisThemes() {
  LittleFS.files["/themes/loc.stheme"] = makeDataPackage("loc", WeatherUrl, true);
  startOnline("loc", 51.5f, 10.25f, false);
  g_themeMode.locationConsent().set("loc-2", true);
  g_themeMode.locationConsent().set("lo", true);
  g_themeMode.locationConsent().set("other", true);
  frames(500);
  CHECK(fetchedUrls.empty());
  CHECK(allNotes(4));
  WiFi.up = false;
}
// Revoked while the theme runs: the fetch after the revoke is skipped, nothing with the
// location is sent, and the values of the earlier fetch stay.
static void testRevokedWhileRunningSkipsTheNextFetch() {
  LittleFS.files["/themes/loc.stheme"] = makeDataPackage("loc", WeatherUrl, true);
  startOnline("loc", 51.5f, 10.25f);
  clientAnswer = "17";
  frames(500);
  CHECK(fetchedUrls.size() == 1 && notedOutcomes.empty());
  CHECK(heldValue("w.temp") == "17");
  // the user switches it off; the theme is not reloaded
  g_themeMode.locationConsent().set("loc", false);
  clientAnswer = "99";   // what a request would bring now
  frames(301000);        // the interval of the source is 300 s
  CHECK(fetchedUrls.size() == 1);                              // no second request
  CHECK(!notedOutcomes.empty() && notedOutcomes.back() == 4);   // and the status says why
  CHECK(heldValue("w.temp") == "17");                          // the old value stays
  CHECK(g_themeMode.error().length() == 0);
  // later tries too: still no request, still the old value
  frames(900000);
  CHECK(fetchedUrls.size() == 1);
  CHECK(heldValue("w.temp") == "17");
  // switched on again: the next look fetches, with the location of that moment, within seconds
  g_themeMode.locationConsent().set("loc", true);
  cfg.clock.lat = 12.3456f;
  cfg.clock.lon = -45.6789f;
  frames(10000);
  CHECK(fetchedUrls.size() == 2);
  CHECK(fetchedUrls.size() == 2 && fetchedUrls[1] == "http://a.test/f?latitude=12.35&longitude=-45.68&timezone=auto");
  CHECK(heldValue("w.temp") == "99");
  WiFi.up = false;
}
// The consent is that of the theme that is loaded: a pick of another theme uses that theme's switch.
static void testTheLoadedThemeDecides() {
  LittleFS.files["/themes/loc.stheme"] = makeDataPackage("loc", WeatherUrl, true);
  LittleFS.files["/themes/loc2.stheme"] = makeDataPackage("loc2", WeatherUrl, true);
  startOnline("loc", 51.5f, 10.25f, false);
  g_themeMode.locationConsent().set("loc2", true);
  frames(500);
  CHECK(fetchedUrls.empty() && allNotes(4));   // "loc" is on screen, "loc2" is on
  cfg.themeId = "loc2";
  appInvalidate();
  frames(500);
  CHECK(fetchedUrls.size() == 1);
  CHECK(fetchedUrls.size() == 1 && fetchedUrls[0] == "http://a.test/f?latitude=51.50&longitude=10.25&timezone=auto");
  WiFi.up = false;
}
// A reinstall of the same ID asks again: the install clears the switch (ThemeWeb.cpp calls forgetRefusal).
static void testAReinstallAsksAgain() {
  LittleFS.files["/themes/loc.stheme"] = makeDataPackage("loc", WeatherUrl, true);
  startOnline("loc", 51.5f, 10.25f);
  g_themeMode.locationConsent().set("other", true);
  frames(500);
  CHECK(fetchedUrls.size() == 1);
  installPackage("loc");   // the same ID again, after a delete
  CHECK(!g_themeMode.locationConsent().allowed("loc"));
  CHECK(g_themeMode.locationConsent().allowed("other"));   // another theme keeps its switch
  fetchedUrls.clear();
  frames(70000);
  CHECK(fetchedUrls.empty());
  CHECK(!notedOutcomes.empty() && notedOutcomes.back() == 4);
  WiFi.up = false;
}
// Installing another theme does not touch this theme's switch.
static void testAnotherInstallKeepsTheSwitch() {
  startOnline("loc", 51.5f, 10.25f);
  installPackage("another");
  deletePackage("yet-another");
  CHECK(g_themeMode.locationConsent().allowed("loc"));
  WiFi.up = false;
}
// A delete clears the switch of that ID, so a later install of the ID is a new one.
static void testADeleteClearsTheSwitch() {
  startOnline("loc", 51.5f, 10.25f);
  g_themeMode.locationConsent().set("other", true);
  deletePackage("loc");
  CHECK(!g_themeMode.locationConsent().allowed("loc"));
  CHECK(g_themeMode.locationConsent().allowed("other"));
  WiFi.up = false;
}
// A theme with no "location" source needs no consent, and one with consent for nothing changes nothing.
static void testAPlainThemeIsUnaffectedByTheConsent() {
  LittleFS.files["/themes/plain.stheme"] = makeDataPackage("plain", "http://a.test/f?x=1", false);
  startOnline("plain", 51.5f, 10.25f, false);
  frames(500);
  CHECK(fetchedUrls.size() == 1 && fetchedUrls[0] == "http://a.test/f?x=1");
  CHECK(notedOutcomes.empty());
  WiFi.up = false;
}

// ---- the fetch after the consent or the location comes (task loc-fetch) ----
// A source that is skipped (no consent, no location) made no request, so there is nothing to back
// off from: it is looked at again every few seconds, and the first request goes out within seconds
// of the user's tick or of the location. A real failure keeps its steps (1, 2, 4, 8 minutes).

struct SourceSpec {
  const char* id;
  const char* url;
  unsigned interval;   // seconds
  bool location;
};
// A spec 2 theme with the given data sources (each with one field `temp` at `t`) and one text layer.
static std::string makeSourcesPackage(const std::string& id, const std::vector<SourceSpec>& sources) {
  std::string data;
  for (const SourceSpec& s : sources) {
    if (!data.empty()) data += ",";
    data += std::string("{\"id\":\"") + s.id + "\",\"url\":\"" + s.url + "\",\"interval\":" + std::to_string(s.interval) + "," +
            (s.location ? "\"location\":true," : "") + "\"fields\":[{\"id\":\"temp\",\"path\":\"t\"}]}";
  }
  std::string m = "{\"spec\":2,\"theme\":{\"id\":\"" + id + "\",\"name\":\"Test\",\"author\":\"test\",\"version\":\"1\"},"
                  "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},"
                  "\"data\":[" + data + "],"
                  "\"layers\":[{\"id\":\"t00\",\"type\":\"text\",\"x\":8,\"y\":8,\"anchor\":\"top-left\",\"value\":\"{" +
                  sources[0].id + ".temp}\",\"size\":16,\"color\":\"#101010\"}]}";
  std::string out = "STH1";
  put16(out, 1);
  put16(out, 0);
  const std::string path = "theme.json";
  put16(out, unsigned(path.size()));
  put32(out, unsigned(m.size()));
  return out + path + m;
}
static const char* PlainUrl = "http://a.test/plain";
static const char* OtherUrl = "http://a.test/g?lat={lat}&lon={lon}";
static const char* FilledWeather = "http://a.test/f?latitude=51.50&longitude=10.25&timezone=auto";
// The same as frames() with a coarse step, for the long waits (hours).
static void framesStep(unsigned ms, unsigned step) {
  for (unsigned t = 0; t < ms; t += step) {
    g_millis += step;
    g_themeMode.applyRefusal(cfg);
    g_themeMode.applyAccepted(cfg);
    g_themeMode.service(cfg);
  }
}
static void tick(const char* id, bool on) { g_themeMode.locationConsent().set(id, on); }
// Time of request `n` after `from` (g_millis), or -1 if there is none.
static long afterMs(size_t n, uint32_t from) { return n < fetchedAt.size() ? long(uint32_t(fetchedAt[n] - from)) : -1; }
static const unsigned Within = 10000;   // ms: the first request after the tick or the location

// The user ticks the box after 1 minute, 20 minutes and 5 hours of "noconsent": the request goes
// out within 10 s, for a weather interval (15 minutes) and a daily one (1 hour).
static void testATickIsFetchedWithinSeconds() {
  const unsigned waits[] = {60000u, 1200000u, 18000000u};
  const unsigned intervals[] = {900u, 3600u};
  for (unsigned wait : waits) {
    for (unsigned interval : intervals) {
      const int before = failures;
      LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, interval, true}});
      startOnline("loc", 51.5f, 10.25f, false);
      frames(500);
      framesStep(wait, 1000);
      CHECK(fetchedUrls.empty());
      CHECK(allNotes(4));
      const uint32_t at = g_millis;
      tick("loc", true);
      frames(Within);
      CHECK(fetchedUrls.size() == 1);
      CHECK(fetchedUrls.size() == 1 && fetchedUrls[0] == FilledWeather);
      CHECK(afterMs(0, at) >= 0 && afterMs(0, at) <= long(Within));
      if (failures != before) std::printf("  (waited %u ms, interval %u s)\n", wait, interval);
      WiFi.up = false;
    }
  }
}
// Two location sources are due at the tick: both go out within 10 s, one after the other, each
// with its own filled URL and once.
static void testTwoLocationSourcesAreFetchedOneAfterTheOther() {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}, {"g", OtherUrl, 3600, true}});
  startOnline("loc", 51.5f, 10.25f, false);
  frames(500);
  framesStep(1200000, 1000);
  CHECK(fetchedUrls.empty());
  const uint32_t at = g_millis;
  tick("loc", true);
  frames(Within);
  CHECK(fetchedUrls.size() == 2);
  CHECK(fetchedUrls.size() == 2 && fetchedUrls[0] == FilledWeather);
  CHECK(fetchedUrls.size() == 2 && fetchedUrls[1] == "http://a.test/g?lat=51.50&lon=10.25");
  CHECK(afterMs(0, at) >= 0 && afterMs(1, at) <= long(Within) && afterMs(1, at) > afterMs(0, at));
  WiFi.up = false;
}
// The location goes from 0 / 0 to a value with the box ticked: the same.
static void testALocationIsFetchedWithinSeconds() {
  const unsigned waits[] = {60000u, 1200000u, 18000000u};
  for (unsigned wait : waits) {
    const int before = failures;
    LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}});
    startOnline("loc", 0.0f, 0.0f, true);
    frames(500);
    framesStep(wait, 1000);
    CHECK(fetchedUrls.empty());
    CHECK(allNotes(3));
    const uint32_t at = g_millis;
    cfg.clock.lat = 12.3456f;
    cfg.clock.lon = -45.6789f;
    frames(Within);
    CHECK(fetchedUrls.size() == 1);
    CHECK(fetchedUrls.size() == 1 && fetchedUrls[0] == "http://a.test/f?latitude=12.35&longitude=-45.68&timezone=auto");
    CHECK(afterMs(0, at) >= 0 && afterMs(0, at) <= long(Within));
    if (failures != before) std::printf("  (waited %u ms)\n", wait);
    WiFi.up = false;
  }
}
// The equator or the prime meridian is a location: only 0 / 0 is "not set".
static void testOneZeroCoordinateIsALocation() {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}});
  startOnline("loc", 0.0f, 30.5f, true);
  frames(500);
  CHECK(fetchedUrls.size() == 1);
  CHECK(fetchedUrls.size() == 1 && fetchedUrls[0] == "http://a.test/f?latitude=0.00&longitude=30.50&timezone=auto");
  CHECK(notedOutcomes.empty());
  startOnline("loc", 30.5f, 0.0f, true);
  frames(500);
  CHECK(fetchedUrls.size() == 1 && notedOutcomes.empty());
  WiFi.up = false;
}
// The text of the URL has 2 decimals, but the saved setting is not rounded: the sun dimming and the
// radars read it as it is. The value before and after the fetches (a made-up place in the sea).
static void testTheSavedLocationIsNotRounded() {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}});
  startOnline("loc", 12.3456f, -45.6789f, true);
  const float lat = cfg.clock.lat, lon = cfg.clock.lon;
  frames(500);
  CHECK(fetchedUrls.size() == 1 && fetchedUrls[0] == "http://a.test/f?latitude=12.35&longitude=-45.68&timezone=auto");
  CHECK(cfg.clock.lat == lat && cfg.clock.lon == lon);   // bit for bit the same
  CHECK(cfg.clock.lat == 12.3456f && cfg.clock.lon == -45.6789f);
  // a second fetch (the interval has passed) leaves it as it is too
  framesStep(1200000, 1000);
  CHECK(fetchedUrls.size() >= 2);
  CHECK(cfg.clock.lat == 12.3456f && cfg.clock.lon == -45.6789f);
  // and a small place that goes out as 0.00 / 0.00 keeps its own value
  startOnline("loc", 0.001f, -0.002f, true);
  frames(500);
  CHECK(fetchedUrls.size() == 1 && fetchedUrls[0] == "http://a.test/f?latitude=0.00&longitude=0.00&timezone=auto");
  CHECK(cfg.clock.lat == 0.001f && cfg.clock.lon == -0.002f);
  CHECK(notedOutcomes.empty());   // a set location, not "nolocation"
  WiFi.up = false;
}
// While a source is skipped: no request, the old values stay, the status says why, and the age
// of the source goes on (a failed or skipped fetch does not set it).
static void testASkippedSourceKeepsItsValuesAndItsAge() {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}});
  startOnline("loc", 51.5f, 10.25f, true);
  clientAnswer = "17";
  frames(500);
  CHECK(fetchedUrls.size() == 1);
  CHECK(heldValue("w.temp") == "17" && heldValue("w.age") == "0");
  tick("loc", false);
  clientAnswer = "99";
  framesStep(2400000, 1000);   // 40 minutes
  CHECK(fetchedUrls.size() == 1);
  CHECK(!notedOutcomes.empty() && notedOutcomes.back() == 4);
  CHECK(heldValue("w.temp") == "17");
  const int age = std::atoi(heldValue("w.age").c_str());
  CHECK(age == 39 || age == 40);   // the minutes since the success; nothing set it back to 0
  CHECK(g_themeMode.error().length() == 0);
  // the location goes while the box is ticked: the same, with the other word
  tick("loc", true);
  cfg.clock.lat = 0.0f;
  cfg.clock.lon = 0.0f;
  framesStep(1200000, 1000);   // 20 more minutes
  CHECK(fetchedUrls.size() == 1);
  CHECK(!notedOutcomes.empty() && notedOutcomes.back() == 3);
  CHECK(heldValue("w.temp") == "17");
  CHECK(std::atoi(heldValue("w.age").c_str()) >= 59);
  WiFi.up = false;
}
// A source without "location" in the same theme keeps its own schedule (here 60 s) and is not
// held up by the skipped one, whichever of the two comes first in the list.
static void plainSourceKeepsItsScheduleBesideASkippedOne(bool locationFirst) {
  const SourceSpec w = {"w", WeatherUrl, 900, true};
  const SourceSpec p = {"p", PlainUrl, 60, false};
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", locationFirst ? std::vector<SourceSpec>{w, p} : std::vector<SourceSpec>{p, w});
  startOnline("loc", 51.5f, 10.25f, false);
  clientAnswer = "5";
  frames(500);
  frames(600000);   // 10 minutes
  std::vector<uint32_t> plain;
  for (size_t i = 0; i < fetchedUrls.size(); ++i) {
    CHECK(fetchedUrls[i] == PlainUrl);   // the skipped source made no request
    if (fetchedUrls[i] == PlainUrl) plain.push_back(fetchedAt[i]);
  }
  CHECK(plain.size() >= 10 && plain.size() <= 11);
  for (size_t i = 1; i < plain.size(); ++i) CHECK(uint32_t(plain[i] - plain[i - 1]) >= 60000 && uint32_t(plain[i] - plain[i - 1]) <= 60300);
  CHECK(heldValue("p.temp") == "5" && heldValue("w.temp") == "");
  CHECK(!notedOutcomes.empty());
  WiFi.up = false;
}
static void testAPlainSourceIsNotHeldUpBySkippedOneFirst() { plainSourceKeepsItsScheduleBesideASkippedOne(true); }
static void testAPlainSourceIsNotHeldUpBySkippedOneSecond() { plainSourceKeepsItsScheduleBesideASkippedOne(false); }
// Once the box is ticked, the two sources go on side by side (the plain one at 60 s, the other at its 900 s).
static void testAPlainSourceKeepsItsScheduleAfterTheTick() {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}, {"p", PlainUrl, 60, false}});
  startOnline("loc", 51.5f, 10.25f, false);
  clientAnswer = "5";
  frames(500);
  framesStep(300000, 100);
  tick("loc", true);
  const uint32_t at = g_millis;
  frames(1800000);
  size_t plainCount = 0, weather = 0;
  for (size_t i = 0; i < fetchedUrls.size(); ++i) {
    if (fetchedUrls[i] == PlainUrl) ++plainCount;
    else {
      ++weather;
      CHECK(fetchedUrls[i] == FilledWeather);
      if (weather == 1) CHECK(afterMs(i, at) >= 0 && afterMs(i, at) <= long(Within));
      if (weather == 2) CHECK(afterMs(i, at) >= 900000 && afterMs(i, at) <= 900000 + 6000 + 300);   // its interval from the first one
    }
  }
  CHECK(weather == 2 || weather == 3);
  // the plain source goes on every 60 s beside it: about 6 requests in the first 5 minutes, about 30 in the half hour after
  CHECK(plainCount >= 34 && plainCount <= 38);
  WiFi.up = false;
}

// A real failure (the server is down) keeps its steps: 1, 2, 4 and 8 minutes, then the interval.
// After a tick it starts at the first step, as for any new failure.
static void testAFailureAfterATickKeepsItsSteps() {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}});
  startOnline("loc", 51.5f, 10.25f, false);   // clientAnswer is empty: every request fails
  frames(500);
  framesStep(1200000, 1000);
  tick("loc", true);
  frames(Within);
  CHECK(fetchedUrls.size() == 1);
  const uint32_t first = fetchedAt.empty() ? 0 : fetchedAt[0];
  frames(2760000);   // 46 minutes
  CHECK(fetchedUrls.size() == 7);   // the first, then after 1 min, 2, 4, 8, and 15 minutes twice
  const unsigned waits[] = {60000, 120000, 240000, 480000, 900000, 900000};
  for (size_t i = 0; i < 6 && i + 1 < fetchedAt.size(); ++i) {
    const long gap = long(uint32_t(fetchedAt[i + 1] - fetchedAt[i]));
    CHECK(gap >= long(waits[i]) && gap <= long(waits[i]) + 300);
    if (gap < long(waits[i]) || gap > long(waits[i]) + 300) std::printf("  (gap %zu is %ld ms, wanted %u)\n", i, gap, waits[i]);
  }
  (void)first;
  WiFi.up = false;
}
// A skip does not count as a failure and does not reset the count: two failures, then the box
// goes off for a long time (the source is due and skipped meanwhile), then on: the third failure
// is followed by the third step (4 minutes), not the first (a reset) and not a later one.
static void testASkipIsNoFailureAndKeepsTheCount() {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}});
  startOnline("loc", 51.5f, 10.25f, true);   // every request fails
  frames(500);
  CHECK(fetchedUrls.size() == 1);
  frames(70000);                              // the 1-minute step: the second request
  CHECK(fetchedUrls.size() == 2);
  tick("loc", false);                         // the next one (2 minutes) falls into the time the box is off
  framesStep(1800000, 1000);
  CHECK(fetchedUrls.size() == 2);
  const uint32_t at = g_millis;
  tick("loc", true);
  frames(Within);
  CHECK(fetchedUrls.size() == 3);
  CHECK(afterMs(2, at) >= 0 && afterMs(2, at) <= long(Within));
  frames(230000);                             // the third failure's wait is 4 minutes: not yet
  CHECK(fetchedUrls.size() == 3);
  frames(30000);
  CHECK(fetchedUrls.size() == 4);
  WiFi.up = false;
}
// A tick-untick-tick loop does not hammer a server that is down: the source is not due, so a
// change of the box makes no request, at any moment of the wait.
static void testATickLoopDoesNotHammerAServerThatIsDown() {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}});
  startOnline("loc", 51.5f, 10.25f, true);   // every request fails
  frames(500);
  CHECK(fetchedUrls.size() == 1);
  const uint32_t first = fetchedAt.empty() ? 0 : fetchedAt[0];
  for (int i = 0; i < 25; ++i) {              // 50 s of switching, one change in 2 s
    tick("loc", i % 2 == 1);
    frames(2000);
  }
  tick("loc", true);
  CHECK(fetchedUrls.size() == 1);             // no request before the first wait is over
  frames(20000);
  CHECK(fetchedUrls.size() == 2);
  CHECK(afterMs(1, first) >= 60000 && afterMs(1, first) <= 61000);
  WiFi.up = false;
}
// The same at the moment the retry is due: one request, then the next wait.
static void testATickLoopAtTheDueMomentMakesOneRequest() {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}});
  startOnline("loc", 51.5f, 10.25f, true);
  frames(500);
  CHECK(fetchedUrls.size() == 1);
  frames(55000);
  for (int i = 0; i < 60; ++i) {              // one change in a second, across the due moment
    tick("loc", i % 2 == 0);
    frames(1000);
  }
  tick("loc", true);
  frames(Within);
  CHECK(fetchedUrls.size() == 2);             // the one retry of the first minute (the box was on when it came due)
  frames(40000);                              // the second wait is 2 minutes: not yet
  CHECK(fetchedUrls.size() == 2);
  frames(30000);
  CHECK(fetchedUrls.size() == 3);             // and then it is the second step, the count was not touched by the switching
  WiFi.up = false;
}
// A fetch that worked keeps its interval after an untick and a tick before it is due.
static void testASuccessKeepsItsIntervalAfterUntickAndTick() {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}});
  startOnline("loc", 51.5f, 10.25f, true);
  clientAnswer = "17";
  frames(500);
  CHECK(fetchedUrls.size() == 1);
  const uint32_t first = fetchedAt.empty() ? 0 : fetchedAt[0];
  frames(10000);
  tick("loc", false);
  frames(10000);
  tick("loc", true);
  frames(800000);
  CHECK(fetchedUrls.size() == 1);             // not due yet: no request
  frames(100000);
  CHECK(fetchedUrls.size() == 2);
  CHECK(afterMs(1, first) >= 900000 && afterMs(1, first) <= 900400);
  WiFi.up = false;
}
// Off across the due moment and on much later: the request goes out within seconds of the tick, and the
// interval starts from it.
static void testASuccessOffAcrossItsDueMomentIsFetchedAtTheTick() {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}});
  startOnline("loc", 51.5f, 10.25f, true);
  clientAnswer = "17";
  frames(500);
  CHECK(fetchedUrls.size() == 1);
  tick("loc", false);
  framesStep(5400000, 1000);   // 90 minutes
  CHECK(fetchedUrls.size() == 1);
  const uint32_t at = g_millis;
  clientAnswer = "18";
  tick("loc", true);
  frames(Within);
  CHECK(fetchedUrls.size() == 2);
  CHECK(afterMs(1, at) >= 0 && afterMs(1, at) <= long(Within));
  frames(100);
  CHECK(heldValue("w.temp") == "18");
  const uint32_t second = fetchedAt.size() > 1 ? fetchedAt[1] : 0;
  frames(880000);
  CHECK(fetchedUrls.size() == 2);
  frames(30000);
  CHECK(fetchedUrls.size() == 3);
  CHECK(afterMs(2, second) >= 900000 && afterMs(2, second) <= 900400);
  WiFi.up = false;
}
// millis() wraps while the box is off, and while a source waits for its interval.
static void testTheWrapOfMillisKeepsTheseRules() {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}});
  startOnline("loc", 51.5f, 10.25f, false);
  g_millis = 0xFFFFFFFFu - 600000u;   // ten minutes before the wrap
  frames(500);
  framesStep(1200000, 1000);          // across the wrap
  CHECK(g_millis < 700000u);
  CHECK(fetchedUrls.empty());
  const uint32_t at = g_millis;
  tick("loc", true);
  frames(Within);
  CHECK(fetchedUrls.size() == 1);
  CHECK(afterMs(0, at) >= 0 && afterMs(0, at) <= long(Within));
  WiFi.up = false;
  // a fetch that worked just before the wrap, the next one an interval later
  startOnline("loc", 51.5f, 10.25f, true);
  clientAnswer = "17";
  g_millis = 0xFFFFFFFFu - 300000u;
  frames(500);
  CHECK(fetchedUrls.size() == 1);
  const uint32_t first = fetchedAt.empty() ? 0 : fetchedAt[0];
  tick("loc", false);
  frames(100000);
  tick("loc", true);
  frames(700000);
  CHECK(fetchedUrls.size() == 1);
  frames(110000);
  CHECK(fetchedUrls.size() == 2);
  CHECK(afterMs(1, first) >= 900000 && afterMs(1, first) <= 900400);
  WiFi.up = false;
  // the box off across the wrap and across the due moment of a fetch that worked: back on after it
  startOnline("loc", 51.5f, 10.25f, true);
  clientAnswer = "17";
  g_millis = 0xFFFFFFFFu - 300000u;
  frames(500);
  CHECK(fetchedUrls.size() == 1);
  tick("loc", false);
  framesStep(1500000, 1000);                  // the wrap, and the due moment (900 s) in it
  CHECK(g_millis < 1300000u && fetchedUrls.size() == 1);
  const uint32_t at2 = g_millis;
  tick("loc", true);
  frames(Within);
  CHECK(fetchedUrls.size() == 2);
  CHECK(afterMs(1, at2) >= 0 && afterMs(1, at2) <= long(Within));
  WiFi.up = false;
}
// An idle theme with a skipped source allocates no more than the same theme with nothing due:
// a look every 5 s must not take memory (the skipped source is not copied into a request).
static unsigned long allocationsOver(unsigned ms) {
  notedOutcomes.reserve(4096);
  fetchedUrls.reserve(64);
  fetchedAt.reserve(64);
  const unsigned long before = g_news;
  framesStep(ms, 100);
  return g_news - before;
}
static void testASkippedSourceAllocatesNothingPerLook() {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}});
  // the same frames with the net down: no source is looked at at all
  startOnline("loc", 51.5f, 10.25f, false);
  WiFi.up = false;
  frames(500);
  const unsigned long idle = allocationsOver(300000);
  // no consent
  startOnline("loc", 51.5f, 10.25f, false);
  frames(500);
  const unsigned long noConsent = allocationsOver(300000);
  CHECK(fetchedUrls.empty() && allNotes(4));
  const size_t looks = notedOutcomes.size();   // one note at each look: every 5 s, so about 60 in 300 s (not one per frame, not one per minute)
  std::printf("  looks at the skipped source in 300 s: %zu\n", looks);
  CHECK(looks >= 55 && looks <= 62);
  // no location
  startOnline("loc", 0.0f, 0.0f, true);
  frames(500);
  const unsigned long noLocation = allocationsOver(300000);
  CHECK(fetchedUrls.empty() && allNotes(3));
  std::printf("  allocations in 300 s: net down %lu, no consent %lu, no location %lu\n", idle, noConsent, noLocation);
  CHECK(noConsent == idle);
  CHECK(noLocation == idle);
  WiFi.up = false;
}
// What /api/status shows (FetchStats, ThemeData.h) with one location source skipped and one plain
// source that works every 60 s: the status word at each second of 30 minutes. Printed for the report.
static void testTheStatusWordWithASkippedAndAPlainSource() {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}, {"p", PlainUrl, 60, false}});
  startOnline("loc", 51.5f, 10.25f, false);
  clientAnswer = "5";
  clientNotes = true;
  smalltv::FetchStats stats;
  size_t seen = 0;
  unsigned ok = 0, noConsent = 0, other = 0, none = 0;
  for (unsigned s = 0; s < 1800; ++s) {
    frames(1000);
    for (; seen < notedOutcomes.size(); ++seen) stats.note(notedOutcomes[seen]);
    if (!stats.any()) ++none;
    else if (stats.last == 1) ++ok;
    else if (stats.last == 5) ++noConsent;
    else ++other;
  }
  std::printf("  status word over 30 minutes, one skipped and one plain source: ok %u s, noconsent %u s, other %u s, none %u s\n", ok, noConsent, other, none);
  CHECK(noConsent > 0);
  CHECK(other == 0);
  WiFi.up = false;
}
// A URL that cannot be filled is a failed fetch, not a skip (a skip has no failure to count). The parser
// refuses such a package, so the loaded theme is changed here. The client is not asked, the status says
// "failed" (2), and the 1, 2 minute steps apply.
static size_t countNotes(int outcome) {
  size_t n = 0;
  for (int noted : notedOutcomes) n += noted == outcome;
  return n;
}
static void anUrlThatCannotBeFilled(const std::string& url) {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", {{"w", WeatherUrl, 900, true}});
  startOnline("loc", 51.5f, 10.25f, true);
  frames(500);
  CHECK(fetchedUrls.size() == 1);   // the first request (it fails: no answer)
  const_cast<smalltv::Theme&>(g_themeMode.engine_.theme()).data[0].url = url;
  frames(65000);                    // the 1-minute step
  CHECK(fetchedUrls.size() == 1);   // the client was not asked
  CHECK(countNotes(2) == 1);
  frames(100000);                   // the next step is 2 minutes: not yet
  CHECK(fetchedUrls.size() == 1 && countNotes(2) == 1);
  frames(30000);
  CHECK(fetchedUrls.size() == 1 && countNotes(2) == 2);
  CHECK(countNotes(3) == 0 && countNotes(4) == 0);
  WiFi.up = false;
}
static void testAnUrlThatCannotBeFilledIsAFailedFetch() {
  anUrlThatCannotBeFilled("http://a.test/f?x={nope}");                                   // a placeholder that is not {lat} or {lon}
  anUrlThatCannotBeFilled("http://a.test/" + std::string(190, 'x') + "?{lat}&{lon}");    // over 200 bytes once it is filled
}

// ---- the meeting of the location sources with the values held once (#225) ----
// The values live in the engine's list (editValues, valuesEdited). A source that is skipped must
// not touch that list, the ages or the flag; the block of the list is exact, and it is given back.
// These tests use the real ThemeMode; the records of the client are off, so g_live is the lists'.

// The theme `id` runs with one or two location sources, the box ticked, and one value of each has arrived.
static void startWithValues(const char* id, const std::vector<SourceSpec>& sources, bool consent = true) {
  LittleFS.files[std::string("/themes/") + id + ".stheme"] = makeSourcesPackage(id, sources);
  startOnline(id, 51.5f, 10.25f, consent);
  clientRecords = false;   // the vectors of the records would be part of g_live
  clientAnswer = "17";
  frames(500);
}
// (a) The user unticks the box while values are shown: they stay on the screen and in the list, the
// age goes on, and the looks every 5 s allocate as little as a device with the net down.
static unsigned long skippedLooksAllocate(bool netDown) {
  startWithValues("loc", {{"w", WeatherUrl, 900, true}});
  CHECK(fetchesStarted == 1 && g_themeMode.engine_.values().size() == 2);
  const uint64_t shown = g_gfx.hash();
  tick("loc", false);
  clientAnswer = "99";
  if (netDown) WiFi.up = false;
  frames(2000);
  const unsigned long before = g_news;
  framesStep(300000, 100);
  const unsigned long used = g_news - before;
  CHECK(fetchesStarted == 1);   // no request after the untick
  CHECK(g_themeMode.engine_.values().size() == 2);
  CHECK(heldValue("w.temp") == "17");
  CHECK(std::atoi(heldValue("w.age").c_str()) >= 5);   // the age went on, 5 minutes and more
  CHECK(g_gfx.hash() == shown);                        // and the screen still shows the value
  WiFi.up = false;
  return used;
}
static void testASkippedSourceKeepsTheValuesOnTheScreenAndAllocatesNothing() {
  const unsigned long idle = skippedLooksAllocate(true);
  const unsigned long skipped = skippedLooksAllocate(false);
  std::printf("  allocations in 300 s with values held: net down %lu, skipped %lu\n", idle, skipped);
  CHECK(skipped == idle);
}
// (b) The box is ticked and the first values arrive: ONE block of exactly the slots of the theme (a
// field and an age for each source), also with two location sources, and the second one's values
// are merged into it. The block is the only growth of the bytes live (no push_back doubling).
static void firstValuesAfterTheTick(const std::vector<SourceSpec>& sources, size_t slots) {
  LittleFS.files["/themes/loc.stheme"] = makeSourcesPackage("loc", sources);
  startOnline("loc", 51.5f, 10.25f, false);
  clientRecords = false;
  clientAnswer = "17";
  frames(500);
  CHECK(fetchesStarted == 0 && g_themeMode.engine_.values().empty());
  CHECK(g_themeMode.engine_.values().capacity() == 0);
  const long before = g_live;
  tick("loc", true);
  frames(Within);
  CHECK(fetchesStarted == sources.size());
  CHECK(g_themeMode.engine_.values().size() == slots);
  CHECK(g_themeMode.engine_.values().capacity() == slots);   // not the next power of two
  CHECK(g_live - before == long(slots) * Slot);
  WiFi.up = false;
}
static void testTheFirstValuesAfterTheTickAreOneExactBlock() {
  firstValuesAfterTheTick({{"w", WeatherUrl, 900, true}}, 2);
  firstValuesAfterTheTick({{"w", WeatherUrl, 900, true}, {"g", OtherUrl, 3600, true}}, 4);
  firstValuesAfterTheTick({{"w", WeatherUrl, 900, true}, {"g", OtherUrl, 3600, true}, {"h", OtherUrl, 3600, true}}, 6);
}
// (c) The box is unticked while values are shown, the theme is released (the memory watch) and loaded
// again: the kept values are on the first frame, and no request is made for them.
static void testTheKeptValuesOfASkippedSourceAreOnTheFirstFrameOfAReload() {
  startWithValues("loc", {{"w", WeatherUrl, 900, true}});
  const uint64_t shown = g_gfx.hash();
  tick("loc", false);
  frames(60000);
  g_themeMode.release(UINT32_MAX);
  CHECK(!g_themeMode.runs("loc"));
  g_gfx.clearPicture();   // what is on the screen now is what the reload draws
  serviceOnly(100);
  CHECK(g_themeMode.runs("loc"));
  CHECK(g_gfx.hash() == shown);
  CHECK(heldValue("w.temp") == "17");
  frames(60000);
  CHECK(fetchesStarted == 1);   // still skipped: no request, the values stay
  CHECK(g_gfx.hash() == shown && heldValue("w.temp") == "17");
  WiFi.up = false;
}
// (d) The theme is switched for another while its source is skipped: the block of the values is given
// back, not only emptied (the bytes live are those of a run that never had values).
static void testTheBlockIsGivenBackWhenASkippedThemeIsSwitched() {
  LittleFS.files["/themes/alt.stheme"] = makeSourcesPackage("alt", {{"p", PlainUrl, 60, false}});
  startOnline("alt", 51.5f, 10.25f, true);
  clientRecords = false;
  frames(500);   // the plain source fails (no answer): no value, no block
  const long never = g_live;
  CHECK(g_themeMode.engine_.values().capacity() == 0);
  startWithValues("loc", {{"w", WeatherUrl, 900, true}});
  CHECK(g_themeMode.engine_.values().size() == 2);
  tick("loc", false);
  clientAnswer.clear();
  frames(60000);
  CHECK(g_themeMode.engine_.values().size() == 2);   // kept while skipped
  selectTheme("alt");
  frames(500);
  CHECK(g_themeMode.runs("alt"));
  CHECK(g_themeMode.engine_.values().capacity() == 0);
  CHECK_EQUAL(g_live, never);
  WiFi.up = false;
}

// ---- the heap gate and the fill of the URL (the review of #230, "small", item 3) ----
// fillLocationUrl() holds the template and the filled URL together for a moment. The fetch's heap gate
// (startThemeDataFetch) runs after the fill, so it would not see that. So a "location" source asks the gate
// first, with the room of the fill (UrlFillRoom): themeFetchRoom(extra) is true when the gate would still pass
// with that many bytes taken. A plain source fills nothing and asks nothing.

// The room is asked once, for the fill, before the URL is built; the fetch then goes as before.
static void testALocationSourceAsksTheGateForTheRoomOfTheFill() {
  LittleFS.files["/themes/loc.stheme"] = makeDataPackage("loc", WeatherUrl, true);
  startOnline("loc", 51.5f, 10.25f);
  roomAsked.clear();
  clientHasRoom = true;
  frames(500);
  CHECK(roomAsked.size() == 1);
  CHECK(!roomAsked.empty() && roomAsked[0] == smalltv::UrlFillRoom);
  CHECK(fetchedUrls.size() == 1 && fetchedUrls[0] == "http://a.test/f?latitude=51.50&longitude=10.25&timezone=auto");
  WiFi.up = false;
}
static void testAPlainSourceAsksNoRoom() {
  LittleFS.files["/themes/plain.stheme"] = makeDataPackage("plain", "http://a.test/f?x=1", false);
  startOnline("plain", 51.5f, 10.25f, false);
  roomAsked.clear();
  frames(500);
  CHECK(fetchedUrls.size() == 1);
  CHECK(roomAsked.empty());
  WiFi.up = false;
}
// A skipped source (no consent, no location) makes no request, so it asks no room either.
static void testASkippedSourceAsksNoRoom() {
  LittleFS.files["/themes/loc.stheme"] = makeDataPackage("loc", WeatherUrl, true);
  startOnline("loc", 51.5f, 10.25f, false);
  roomAsked.clear();
  frames(500);
  CHECK(fetchedUrls.empty() && allNotes(4));
  CHECK(roomAsked.empty());
  WiFi.up = false;
}
// No room: the fetch is refused like the gate refuses one (the status says "refused", the failure steps apply),
// and the filled URL is never built: not a byte more than the plain refusal holds (the same run, the room refused
// and then given).
// The bytes live at the most, above the start, while the first fetch of the theme is decided (the theme is loaded
// first, with the network down: its own peak is not part of it).
static long peakOfTheFirstFetch(bool room) {
  LittleFS.files["/themes/loc.stheme"] = makeDataPackage("loc", WeatherUrl, true);
  startOnline("loc", 51.5f, 10.25f);
  clientHasRoom = room;
  clientRecords = false;   // the vectors of the records would be part of the peak
  WiFi.up = false;
  frames(500);
  WiFi.up = true;
  g_peak = g_live;
  const long start = g_live;
  frames(100);
  const long peak = g_peak - start;
  WiFi.up = false;
  return peak;
}
static void testNoRoomForTheFillRefusesTheFetchAndBuildsNoUrl() {
  LittleFS.files["/themes/loc.stheme"] = makeDataPackage("loc", WeatherUrl, true);
  startOnline("loc", 51.5f, 10.25f);
  clientHasRoom = false;
  frames(500);
  CHECK(g_themeMode.error().length() == 0);
  CHECK(fetchedUrls.empty());   // no request reached the client
  CHECK(allNotes(1));           // "refused"
  CHECK(countNotes(1) == 1);
  // it is a failed fetch: tried again after 60 s, not within seconds
  frames(30000);
  CHECK(fetchedUrls.empty() && countNotes(1) == 1);
  clientHasRoom = true;
  frames(31000);
  CHECK(fetchedUrls.size() == 1 && fetchedUrls[0] == "http://a.test/f?latitude=51.50&longitude=10.25&timezone=auto");
  WiFi.up = false;
  // the filled URL (60 bytes) is not in the peak of a run that had no room
  const long withRoom = peakOfTheFirstFetch(true), without = peakOfTheFirstFetch(false);
  std::printf("peak of the first fetch: %ld B with room for the fill, %ld B without\n", withRoom, without);
  CHECK(withRoom - without >= long(std::string(WeatherUrl).size()));
  clientHasRoom = true;
}
// The room that is asked for covers what the fill holds above what the request holds: the longest URL (200 bytes),
// measured, plus what the allocator keeps for a block (16 bytes at most on the ESP8266).
static void testTheRoomCoversThePeakOfTheFill() {
  std::string url = "http://a.test/" + std::string(197 - 14 - 10, 'p') + "{lat}{lon}";   // 197 bytes: 200 once -90.00 and -180.00 are in
  CHECK(url.size() == 197);
  long worst = 0;
  for (float lat : {-89.995f, 0.005f, 51.5f}) {
    std::string work = url;
    g_peak = g_live;
    const long before = g_live;
    CHECK(smalltv::fillLocationUrl(work, lat, -179.995f) == smalltv::UrlFill::Ok);
    const long peak = g_peak - before;
    if (peak > worst) worst = peak;
    CHECK(work.size() <= smalltv::MaxDataUrl);
  }
  std::printf("the fill holds at most %ld B above the template; UrlFillRoom is %u B\n", worst, unsigned(smalltv::UrlFillRoom));
  CHECK(worst >= long(url.size()));                                // it did hold a second copy (the measure sees it)
  CHECK_AT_MOST(worst + 16, smalltv::UrlFillRoom);                 // and the room asked for covers it, with the allocator's share
}
