// The device location in a theme data URL (design: cloud-results/issue-location/design.md).
//
// A data source with "location": true may carry {lat} and {lon} in its URL; the
// firmware fills them in at each fetch (fillLocationUrl, ThemeData.h) with the
// device location, 2 decimals (about 1 km). This file tests:
//   - the pure filling function: text, sign, rounding, repeats, no location,
//     unknown placeholder, the 200-byte limit;
//   - the manifest rules (parseTheme): what is accepted, what is refused with
//     which message, the "spec": 2 gate, and the worst-case length at install;
//   - the status outcome for "no location" (FetchStats).
// The fetch path in ThemeMode (what URL a fake client sees, no request without
// a location) is in test_mode_flow.cpp; the skill's validator is in
// test_skill_parity.py.
#include "ThemeData.h"
#include <ArduinoJson.h>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
using namespace smalltv;

static const char* base = R"({"spec":2,"theme":{"id":"test","name":"Test","author":"Me","version":"1"},"display":{"width":240,"height":240,"background":"#000000"},"data":[{"id":"weather","url":"https://example.test/f?latitude={lat}&longitude={lon}","interval":60,"insecureTls":true,"location":true,"fields":[{"id":"temp","path":"main.temp"}]}],"layers":[{"id":"value","type":"text","x":0,"y":0,"value":"{weather.temp}","size":16,"color":"#ffffff"}]})";

// Parses the base manifest after `change` edited it; returns the verdict, the
// error text is left in `error` and the theme in `theme`.
template <class Change>
static bool parse(Change change, std::string& error, Theme& theme) {
  JsonDocument doc;
  deserializeJson(doc, base);
  change(doc);
  std::string json;
  serializeJson(doc, json);
  error.clear();
  return parseTheme(json, theme, error);
}
// The URL of source 0 set to `url`, everything else as in `base`.
static bool parseUrl(const std::string& url, std::string& error, Theme& theme) {
  return parse([&](JsonDocument& d) { d["data"][0]["url"] = url; }, error, theme);
}

static std::string filled(const std::string& url, float lat, float lon, UrlFill want = UrlFill::Ok) {
  std::string u = url;
  const UrlFill got = fillLocationUrl(u, lat, lon);
  assert(got == want);
  if (got != UrlFill::Ok) assert(u == url);   // a refusal leaves the template as it was
  return u;
}

static void testFill() {
  const std::string t = "http://a.test/f?latitude={lat}&longitude={lon}&timezone=auto";
  assert(filled(t, 51.5f, 10.25f) == "http://a.test/f?latitude=51.50&longitude=10.25&timezone=auto");
  // negative values keep their sign; the equator and the meridian are real places
  assert(filled(t, -33.75f, -70.5f) == "http://a.test/f?latitude=-33.75&longitude=-70.50&timezone=auto");
  assert(filled(t, 0.0f, 30.0f) == "http://a.test/f?latitude=0.00&longitude=30.00&timezone=auto");
  assert(filled(t, 45.0f, 0.0f) == "http://a.test/f?latitude=45.00&longitude=0.00&timezone=auto");
  // the largest values
  assert(filled(t, -90.0f, -180.0f) == "http://a.test/f?latitude=-90.00&longitude=-180.00&timezone=auto");
  assert(filled(t, 90.0f, 180.0f) == "http://a.test/f?latitude=90.00&longitude=180.00&timezone=auto");
  // each placeholder is replaced wherever it stands, as often as it stands
  assert(filled("http://a.test/{lat}/{lat}/{lon}", 1.5f, 2.5f) == "http://a.test/1.50/1.50/2.50");
  assert(filled("http://a.test/{lon}{lat}", 1.5f, 2.5f) == "http://a.test/2.501.50");
  // only lat or only lon
  assert(filled("http://a.test/?q={lat}", 1.5f, 2.5f) == "http://a.test/?q=1.50");
  assert(filled("http://a.test/?q={lon}", 1.5f, 2.5f) == "http://a.test/?q=2.50");
  // no placeholder: the URL is as it was
  assert(filled("http://a.test/f", 1.5f, 2.5f) == "http://a.test/f");
}

static void testRounding() {
  const std::string t = "http://a/{lat}";
  // 2 decimals, half away from zero (these values are exact in a float)
  assert(filled(t, 0.125f, 1.0f) == "http://a/0.13");         // 0.125 -> 12.5 -> 13
  assert(filled(t, -0.125f, 1.0f) == "http://a/-0.13");       // the sign does not change the rule
  assert(filled(t, 0.375f, 1.0f) == "http://a/0.38");
  assert(filled(t, 0.625f, 1.0f) == "http://a/0.63");
  assert(filled(t, 0.01f, 1.0f) == "http://a/0.01");
  assert(filled(t, 1.999f, 1.0f) == "http://a/2.00");         // carries into the units
  assert(filled(t, -1.999f, 1.0f) == "http://a/-2.00");
  assert(filled(t, 0.999f, 1.0f) == "http://a/1.00");
  assert(filled(t, 9.996f, 1.0f) == "http://a/10.00");        // and into the tens
  assert(filled(t, 99.996f, 1.0f) == "http://a/100.00");
  // a value that rounds to zero is "0.00", never "-0.00"
  assert(filled(t, 0.004f, 1.0f) == "http://a/0.00");
  assert(filled(t, -0.004f, 1.0f) == "http://a/0.00");
  assert(filled(t, -0.0001f, 1.0f) == "http://a/0.00");
  assert(filled("http://a/{lon}", 1.0f, -0.004f) == "http://a/0.00");
  // just over the half rounds away from zero
  assert(filled(t, 0.006f, 1.0f) == "http://a/0.01");
  assert(filled(t, -0.006f, 1.0f) == "http://a/-0.01");
  // small values keep their leading zeros
  assert(filled(t, 0.05f, 1.0f) == "http://a/0.05");
  assert(filled(t, -0.5f, 1.0f) == "http://a/-0.50");
  // the largest places stay within 90 and 180 (a place just short of them is not pushed over)
  assert(filled(t, 89.996f, 1.0f) == "http://a/90.00");
  assert(filled(t, -89.996f, 1.0f) == "http://a/-90.00");
  assert(filled("http://a/{lon}", 1.0f, 179.996f) == "http://a/180.00");
  assert(filled("http://a/{lon}", 1.0f, -179.996f) == "http://a/-180.00");
  assert(filled(t, 89.99f, 1.0f) == "http://a/89.99");
  assert(filled("http://a/{lon}", 1.0f, 179.99f) == "http://a/179.99");
  // a place as stored with four decimals goes out with two (a made-up place in the sea)
  assert(filled(t, 12.3456f, 1.0f) == "http://a/12.35");
  assert(filled("http://a/{lon}", 1.0f, -45.6789f) == "http://a/-45.68");
  assert(filled("http://a/{lon}", 1.0f, -122.4156f) == "http://a/-122.42");   // three digits before the point
}
// The widths of the length rule and the room of the text. A latitude is at most "-90.00" (6 bytes), a longitude
// "-180.00" (7). locationText never writes more than LocationTextBytes, also for a value that is out of range
// (the clamp is at +-999) or not a number, and the byte after the text is not touched.
static void testWidthsAndRoom() {
  assert(LocationLatBytes == 6 && LocationLonBytes == 7);
  assert(LocationTextBytes >= LocationLatBytes && LocationTextBytes >= LocationLonBytes);
  const float values[] = {-90.0f, 90.0f, -180.0f, 180.0f, -89.996f, -179.996f, 0.0f, -999.0f, 999.0f, -1.0e30f, 1.0e30f, std::nanf("")};
  // the text of each (-999.00 for NaN too: the clamp must give a real text, not only a text of the right length)
  const char* const text[] = {"-90.00", "90.00", "-180.00", "180.00", "-90.00", "-180.00", "0.00", "-999.00", "999.00", "-999.00", "999.00", "-999.00"};
  for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
    char buf[16];
    for (char& c : buf) c = '#';
    const size_t n = locationText(values[i], buf);
    assert(std::string(buf, n) == text[i]);
    assert(n <= LocationTextBytes);
    assert(buf[n] == '#');   // no NUL, nothing written after the text
  }
}
// The most that rounding can move a place is half of 0.01 degrees: about 0.56 km north-south
// (one degree is 111.2 km), the same or less east-west. Checked on a grid, not assumed.
static void testRoundingMovesAtMostHalfAHundredth() {
  for (int i = -9000; i <= 9000; i += 7) {
    const float v = float(i) / 100.0f + 0.0043f;   // a place with a 0.0043 degree part past the hundredths
    std::string u = "{lat}";
    assert(fillLocationUrl(u, v, 1.0f) == UrlFill::Ok);
    const double back = std::atof(u.c_str());
    assert(std::fabs(back - double(v)) <= 0.005 + 1e-4);
  }
}

static void testNoLocation() {
  const std::string t = "http://a.test/f?latitude={lat}&longitude={lon}";
  // 0,0 is "not set" (Settings.h): no request is made with it
  filled(t, 0.0f, 0.0f, UrlFill::NoLocation);
  filled(t, -0.0f, 0.0f, UrlFill::NoLocation);
  // one of the two being 0 is a place
  assert(filled(t, 0.0f, 0.5f) == "http://a.test/f?latitude=0.00&longitude=0.50");
  assert(filled(t, 0.5f, 0.0f) == "http://a.test/f?latitude=0.50&longitude=0.00");
  // a small place that rounds to 0.00 and 0.00 is still a set location: it is asked about the raw
  // values, not the rounded text, so the request goes out (a place in the sea near 0, 0)
  assert(hasLocation(0.001f, 0.002f) && hasLocation(0.001f, 0.0f) && hasLocation(0.0f, -0.002f));
  assert(filled(t, 0.001f, 0.002f) == "http://a.test/f?latitude=0.00&longitude=0.00");
  assert(filled(t, -0.001f, -0.002f) == "http://a.test/f?latitude=0.00&longitude=0.00");   // never -0.00
  assert(filled(t, 0.0f, 0.004f) == "http://a.test/f?latitude=0.00&longitude=0.00");
  // the fill is only called for a "location" source, which has a placeholder (the validator sees to that):
  // no location is no request, whatever the text holds
  assert(filled("http://a.test/f", 0.0f, 0.0f, UrlFill::NoLocation) == "http://a.test/f");
}

static void testUnknownPlaceholder() {
  filled("http://a/{tz}", 1.0f, 2.0f, UrlFill::BadPlaceholder);
  filled("http://a/{lat}/{tz}", 1.0f, 2.0f, UrlFill::BadPlaceholder);   // nothing is half filled
  filled("http://a/{LAT}", 1.0f, 2.0f, UrlFill::BadPlaceholder);        // names are lower case
  filled("http://a/{lat }", 1.0f, 2.0f, UrlFill::BadPlaceholder);
  filled("http://a/{}", 1.0f, 2.0f, UrlFill::BadPlaceholder);
  filled("http://a/{lat", 1.0f, 2.0f, UrlFill::BadPlaceholder);         // not closed
  filled("http://a/lat}", 1.0f, 2.0f, UrlFill::BadPlaceholder);         // a lone }
  filled("http://a/{{lat}}", 1.0f, 2.0f, UrlFill::BadPlaceholder);
  // the unknown name is reported before the missing location
  filled("http://a/{tz}", 0.0f, 0.0f, UrlFill::BadPlaceholder);
}

static void testLength() {
  // MaxDataUrl is the limit for the template and for the filled text
  assert(MaxDataUrl == 200);
  const std::string head = "http://a.test/";
  // {lat} is at most 6 bytes (-90.00), so a template with one {lat} may be 199 bytes: 199 - 5 + 6 = 200
  std::string t199 = head + std::string(size_t(MaxDataUrl - head.size() - 5 - 1), 'p') + "{lat}";
  assert(t199.size() == 199);
  assert(filled(t199, -90.0f, 1.0f).size() == 200);                     // the worst case, exactly 200: allowed
  assert(filled(t199, 90.0f, 1.0f).size() == 199);                      // "90.00" is 5
  assert(filled(t199, -89.996f, 1.0f).size() == 200);                   // rounds to -90.00
  assert(filled(t199, 5.5f, 1.0f).size() == 198);                       // "5.50" is 4
  // one byte more in the template: the worst case is 201
  std::string t200 = head + std::string(size_t(MaxDataUrl - head.size() - 5), 'p') + "{lat}";
  assert(t200.size() == 200);
  filled(t200, -90.0f, 1.0f, UrlFill::TooLong);                         // 200 - 5 + 6 = 201
  assert(filled(t200, 90.0f, 1.0f).size() == 200);                      // a shorter value still fits: the fill is by length
  assert(filled(t200, 12.5f, 1.0f).size() == 200);                      // "12.50" is 5
  assert(filled(t200, 2.5f, 1.0f).size() == 199);                       // "2.50" is 4
  // a template that is already 200 bytes and has no placeholder
  std::string full = head + std::string(size_t(MaxDataUrl - head.size()), 'p');
  assert(full.size() == 200);
  assert(filled(full, 1.5f, 1.0f) == full);                             // no placeholder: nothing grows
  // {lon} is at most 7 bytes (-180.00): a template with one {lon} may be 198 bytes
  std::string tl = head + std::string(size_t(MaxDataUrl - head.size() - 5 - 2), 'p') + "{lon}";
  assert(tl.size() == 198);
  assert(filled(tl, 1.0f, -180.0f).size() == 200);                      // the worst case, exactly 200: allowed
  assert(filled(tl, 1.0f, -179.996f).size() == 200);                    // rounds to -180.00
  assert(filled(tl, 1.0f, -9.5f).size() == 198 - 5 + 5);                // "-9.50" is 5
  assert(filled(tl, 1.0f, 7.5f).size() == 198 - 5 + 4);                 // "7.50" is 4
  std::string tl199 = head + std::string(size_t(MaxDataUrl - head.size() - 5 - 1), 'p') + "{lon}";
  assert(tl199.size() == 199);
  filled(tl199, 1.0f, -180.0f, UrlFill::TooLong);                       // 199 - 5 + 7 = 201
  // both: {lat}{lon} may be 10 + 1 + 2 = 13 over: a template of 197 bytes is 200 at worst
  std::string both = head + std::string(size_t(MaxDataUrl - head.size() - 10 - 3), 'p') + "{lat}{lon}";
  assert(both.size() == 197);
  assert(filled(both, -90.0f, -180.0f).size() == 200);
  std::string both198 = head + std::string(size_t(MaxDataUrl - head.size() - 10 - 2), 'p') + "{lat}{lon}";
  assert(both198.size() == 198);
  filled(both198, -90.0f, -180.0f, UrlFill::TooLong);                   // 198 - 10 + 13 = 201
}

static void testManifest() {
  std::string error;
  Theme theme;
  // the base manifest (spec 2, location, both placeholders) is accepted and keeps the template
  assert(parse([](JsonDocument&) {}, error, theme));
  assert(theme.data.size() == 1 && theme.data[0].location);
  assert(theme.data[0].url == "https://example.test/f?latitude={lat}&longitude={lon}");
  // only one of the two is enough
  assert(parseUrl("https://example.test/f?latitude={lat}", error, theme) && theme.data[0].location);
  assert(parseUrl("https://example.test/f?longitude={lon}", error, theme));
  // "location" is false when it is not written
  assert(parse([](JsonDocument& d) { d["data"][0].remove("location"); d["data"][0]["url"] = "https://example.test/f"; }, error, theme));
  assert(!theme.data[0].location);
  assert(parse([](JsonDocument& d) { d["data"][0]["location"] = false; d["data"][0]["url"] = "https://example.test/f"; }, error, theme));
  assert(!theme.data[0].location);

  // the gate: spec 1 may not use it, with the text of the other spec 2 rules
  // (the check of the key comes before the check of the URL)
  assert(!parse([](JsonDocument& d) { d["spec"] = 1; }, error, theme));
  assert(error == "data[0].location: needs \"spec\": 2");
  // and "location": false at spec 1 is just a key that says nothing
  assert(parse([](JsonDocument& d) { d["spec"] = 1; d["data"][0]["location"] = false; d["data"][0]["url"] = "https://example.test/f"; }, error, theme));

  // the value must be a boolean
  assert(!parse([](JsonDocument& d) { d["data"][0]["location"] = "yes"; }, error, theme));
  assert(error.find("data[0].location") == 0);
  assert(!parse([](JsonDocument& d) { d["data"][0]["location"] = 1; }, error, theme));
  assert(error.find("data[0].location") == 0);

  // unknown placeholders and stray braces are refused, whatever is around them
  const char* only = "data[0].url: only {lat} and {lon} may be used in the URL";
  for (const char* bad : {"https://example.test/f?tz={tz}&q={lat}", "https://example.test/f?q={lat}{x}", "https://example.test/f?q={lat",
                          "https://example.test/f?q=lat}&p={lat}", "https://example.test/{LAT}", "https://example.test/{}&p={lon}",
                          "https://example.test/{{lat}}", "https://example.test/{ lat}"}) {
    assert(!parseUrl(bad, error, theme));
    assert(error == only);
  }
  // a location source with no placeholder is refused (a typo guard)
  assert(!parseUrl("https://example.test/f?q=1", error, theme));
  assert(error == "data[0].url: \"location\" needs {lat} or {lon} in the URL");

  // without "location": true the URL is read as before, braces and all ...
  assert(parse([](JsonDocument& d) { d["data"][0].remove("location"); d["data"][0]["url"] = "https://example.test/f?x={y}"; }, error, theme));
  assert(!theme.data[0].location && theme.data[0].url == "https://example.test/f?x={y}");
  // ... except the two names that only a "location" source may use
  for (const char* bad : {"https://example.test/f?q={lat}", "https://example.test/f?q={lon}", "https://example.test/f?q={x}{lat}"}) {
    assert(!parse([&](JsonDocument& d) { d["data"][0].remove("location"); d["data"][0]["url"] = bad; }, error, theme));
    assert(error == "data[0].url: add \"location\": true to use {lat} or {lon}");
  }
  assert(!parse([&](JsonDocument& d) { d["data"][0]["location"] = false; }, error, theme));
  assert(error == "data[0].url: add \"location\": true to use {lat} or {lon}");

  // the other rules of a URL still hold with the key
  assert(!parseUrl("ftp://example.test/{lat}", error, theme));
  assert(!parse([](JsonDocument& d) { d["data"][0]["insecureTls"] = false; }, error, theme));
  assert(error.find("data[0].insecureTls") == 0);
}

static void testManifestLength() {
  std::string error;
  Theme theme;
  const std::string head = "https://example.test/";   // 21 bytes
  // The template, with each {lat} counted as 6 bytes (-90.00) and each {lon} as 7 (-180.00), is at most 200.
  // one {lat}: 5 -> 6, so the template may be 199 bytes
  std::string a = head + std::string(199 - head.size() - 5, 'p') + "{lat}";
  assert(a.size() == 199);
  assert(parseUrl(a, error, theme));
  std::string b = head + std::string(200 - head.size() - 5, 'p') + "{lat}";
  assert(b.size() == 200);
  assert(!parseUrl(b, error, theme));
  assert(error == "data[0].url: too long once {lat} and {lon} are filled in (at most 200 bytes)");
  // one {lon}: 5 -> 7, so 198
  std::string c = head + std::string(198 - head.size() - 5, 'p') + "{lon}";
  assert(c.size() == 198);
  assert(parseUrl(c, error, theme));
  std::string d = head + std::string(199 - head.size() - 5, 'p') + "{lon}";
  assert(!parseUrl(d, error, theme));
  assert(error == "data[0].url: too long once {lat} and {lon} are filled in (at most 200 bytes)");
  // both: 197 bytes at most (10 -> 13)
  std::string e = head + std::string(197 - head.size() - 10, 'p') + "{lat}{lon}";
  assert(e.size() == 197);
  assert(parseUrl(e, error, theme));
  std::string f = head + std::string(198 - head.size() - 10, 'p') + "{lat}{lon}";
  assert(!parseUrl(f, error, theme));
  // two of each: 20 -> 26, so 194 is the most; the count is by span, not by name
  std::string g2 = head + std::string(194 - head.size() - 20, 'p') + "{lat}{lon}{lat}{lon}";
  assert(g2.size() == 194);
  assert(parseUrl(g2, error, theme));
  std::string h2 = head + std::string(195 - head.size() - 20, 'p') + "{lat}{lon}{lat}{lon}";
  assert(!parseUrl(h2, error, theme));
  // a template that passes is filled for every location within 200 bytes, and the worst
  // place of each is exactly 200 bytes (so the rule is not looser than it needs to be)
  for (const std::string* ok : {&a, &c, &e, &g2}) {
    size_t most = 0;
    for (float lat : {-90.0f, 90.0f, 0.5f, -0.5f, -89.996f, 0.001f}) for (float lon : {-180.0f, 180.0f, 0.5f, -0.5f, -179.996f, 0.002f}) {
      std::string u = *ok;
      assert(fillLocationUrl(u, lat, lon) == UrlFill::Ok && u.size() <= 200);
      if (u.size() > most) most = u.size();
    }
    assert(most == 200);
  }
  // one byte more is refused at install and, when it is filled anyway, at the fill
  for (const std::string* over : {&b, &d, &f, &h2}) {
    std::string u = *over;
    assert(fillLocationUrl(u, -90.0f, -180.0f) == UrlFill::TooLong && u == *over);
  }
  // the existing limit of the template itself is still there, with and without the key
  std::string g = head + std::string(201 - head.size(), 'p');
  assert(!parse([&](JsonDocument& doc) { doc["data"][0]["location"] = false; doc["data"][0]["url"] = g; }, error, theme));
  assert(!parseUrl(g + "{lat}", error, theme));
}

static void testStatusOutcome() {
  FetchStats stats;
  stats.note(3);                                  // no location: a fourth way a fetch ends
  assert(stats.any() && stats.last == 4 && stats.refused == 0);
  stats.note(1);
  assert(stats.last == 2 && stats.refused == 1);
  stats.note(5);
  stats.note(-1);
  assert(stats.last == 2 && stats.refused == 1);   // anything else is still ignored (4 is "no consent", test_data.cpp)
  assert(sizeof(FetchStats) == 4);
}

int main() {
  testFill();
  testRounding();
  testWidthsAndRoom();
  testRoundingMovesAtMostHalfAHundredth();
  testNoLocation();
  testUnknownPlaceholder();
  testLength();
  testManifest();
  testManifestLength();
  testStatusOutcome();
  std::cout << "theme location tests passed\n";
  return 0;
}
