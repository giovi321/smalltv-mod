// The consent for the device location, per theme.
//
// A theme whose data sources use "location": true sends the device location to the hosts of
// their URLs. The location is filled in only after the user has switched that on for the theme
// ID. The pure parts are tested here:
//   - LocationConsent (ThemeConsent.h): the set of IDs that are switched on, in RAM;
//   - urlHost() and locationHosts() (ThemeEngine.h): the host a source sends the location to;
//   - the host rule of the validator;
//   - the theme index line (ThemeCatalog.h): hosts and switch in it, read back, copied with a
//     changed line, a reinstall and a delete, the set rebuilt from it at boot;
//   - the listing fields of GET /api/themes.
// The fetch path in ThemeMode (no consent = no request) is in test_mode_flow_location.h; the
// routes in ThemeWeb.cpp are checked by check_consent_wiring.py and by a device run.
#include "ThemeCatalog.h"
#include "ThemeConsent.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
using namespace smalltv;

struct Memory : Source {
  std::string data;
  void pause() override {}
  uint32_t size() const override { return data.size(); }
  bool read(uint32_t offset, void* out, size_t n) override {
    if (offset > data.size() || n > data.size() - offset) return false;
    memcpy(out, data.data() + offset, n);
    return true;
  }
};
struct Text : Sink {
  std::string data;
  bool write(const char* p, size_t n) override {
    data.append(p, n);
    return true;
  }
};

static void put16(std::string& s, unsigned v) { s += char(v & 255); s += char(v >> 8 & 255); }
static void put32(std::string& s, unsigned v) { put16(s, v & 0xffff); put16(s, v >> 16); }
struct Src {
  std::string id, url;
  bool location;
};
// The manifest of a spec 2 theme with the given data sources; its one layer shows the first source.
static std::string manifest(const std::string& id, const std::vector<Src>& sources) {
  std::string m = "{\"spec\":2,\"theme\":{\"id\":\"" + id + "\",\"name\":\"Test\",\"author\":\"test\",\"version\":\"1\"},"
                  "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"data\":[";
  for (size_t i = 0; i < sources.size(); ++i) {
    const Src& s = sources[i];
    m += std::string(i ? "," : "") + "{\"id\":\"" + s.id + "\",\"url\":\"" + s.url + "\",\"interval\":300," +
         (s.location ? "\"location\":true," : "") + "\"fields\":[{\"id\":\"temp\",\"path\":\"t\"}]}";
  }
  m += "],\"layers\":[{\"id\":\"t00\",\"type\":\"text\",\"x\":8,\"y\":8,\"anchor\":\"top-left\",\"value\":\"{" + sources[0].id +
       ".temp}\",\"size\":16,\"color\":\"#101010\"}]}";
  return m;
}
static std::string package(const std::string& id, const std::vector<Src>& sources) {
  const std::string m = manifest(id, sources);
  std::string out = "STH1";
  put16(out, 1);
  put16(out, 0);
  const std::string path = "theme.json";
  put16(out, unsigned(path.size()));
  put32(out, unsigned(m.size()));
  return out + path + m;
}
static bool parse(std::vector<Src> sources, Theme& theme, std::string& error) {
  error.clear();
  const std::string json = manifest("test", sources);
  return parseTheme(json, theme, error);
}

// ---- the set of IDs that are switched on ------------------------------------------------------
static void testConsentSet() {
  LocationConsent c;
  assert(!c.allowed("a") && !c.allowed("") && c.ids().empty());   // nothing is allowed by default
  c.set("a", true);
  assert(c.allowed("a") && !c.allowed("b"));
  // an ID is matched whole: a prefix, a suffix or a longer ID is another theme
  c.set("a-b", true);
  assert(c.allowed("a") && c.allowed("a-b") && !c.allowed("a-") && !c.allowed("b") && !c.allowed("a-b-c") && !c.allowed("-b"));
  c.set("a", true);   // twice is once
  assert(c.ids() == "a-b a" || c.ids() == "a a-b");
  c.set("a", false);
  assert(!c.allowed("a") && c.allowed("a-b") && c.ids() == "a-b");
  c.set("a", false);   // off for an ID that is off: nothing changes
  assert(c.ids() == "a-b");
  c.set("a-b", false);
  assert(c.ids().empty() && !c.allowed("a-b"));
  // an empty ID, or one with a space (it can be neither an installed ID nor kept apart), is never stored
  c.set("", true);
  c.set("x y", true);
  assert(c.ids().empty() && !c.allowed("") && !c.allowed("x") && !c.allowed("y") && !c.allowed("x y"));
  // an empty ID next to others adds nothing, not even a separator
  c.set("kept", true);
  c.set("", true);
  assert(c.ids() == "kept" && c.allowed("kept"));
  c.reset();
  // reset drops all
  c.set("one", true);
  c.set("two", true);
  c.reset();
  assert(!c.allowed("one") && !c.allowed("two") && c.ids().empty());
  // 16 themes (the most the device keeps) can all be on
  for (int i = 0; i < 16; ++i) c.set(("theme-" + std::to_string(i)).c_str(), true);
  for (int i = 0; i < 16; ++i) assert(c.allowed(("theme-" + std::to_string(i)).c_str()));
  assert(!c.allowed("theme-16") && !c.allowed("theme-1x"));
  c.set("theme-3", false);
  assert(!c.allowed("theme-3") && c.allowed("theme-2") && c.allowed("theme-4") && c.allowed("theme-15"));
  // A switch-off takes out exactly its own ID and one space: the first, a middle, the last and the only
  // ID, and an ID that is the beginning or the end of another one.
  c.reset();
  c.set("aa", true);
  c.set("a", true);
  c.set("b", true);
  c.set("ba", true);
  assert(c.ids() == "aa a b ba");
  c.set("a", false);   // a middle ID; "aa" and "ba" stay
  assert(c.ids() == "aa b ba");
  c.set("aa", false);   // the first ID
  assert(c.ids() == "b ba");
  c.set("ba", false);   // the last ID
  assert(c.ids() == "b");
  c.set("b", false);   // the only ID
  assert(c.ids().empty());
  c.set("x", true);
  c.set("y", true);
  c.set("x", false);   // the first of two
  assert(c.ids() == "y" && c.allowed("y") && !c.allowed("x"));
  c.set("x", true);
  c.set("x", false);   // the last of two
  assert(c.ids() == "y");
}

// ---- the host of a URL --------------------------------------------------------------------------
static void testUrlHost() {
  assert(urlHost("https://api.open-meteo.com/v1/forecast?latitude={lat}") == "api.open-meteo.com");
  assert(urlHost("http://wx.example/f") == "wx.example");
  assert(urlHost("http://wx.example") == "wx.example");              // no path
  // the authority ends at the first / only, as in HTTPClient::begin() of both cores: a ? or a # does not end it
  assert(urlHost("http://wx.example?q=1") == "wx.example?q=1");
  assert(urlHost("http://wx.example#top") == "wx.example#top");
  assert(urlHost("http://wx.example:8080/f") == "wx.example");       // the port is not part of the host
  assert(urlHost("http://WX.Example.COM/f") == "wx.example.com");    // lower case
  // user info is not the host: the text before the FIRST @ of the authority is thrown away
  assert(urlHost("https://api.good.example@evil.example/f") == "evil.example");
  assert(urlHost("https://api.good.example:pw@evil.example:81/f") == "evil.example");
  assert(urlHost("https://a@b@evil.example/f") == "b@evil.example");
  // an @ after the authority is not user info
  assert(urlHost("http://wx.example/f?x=a@b.example") == "wx.example");
  assert(urlHost("http://wx.example/f#a@b.example") == "wx.example");
  // the host ends at the first : (the ESP8266 core does not read brackets; a location source has none, see
  // test_location_host.cpp)
  assert(urlHost("http://[2001:db8::1]/f") == "[2001");
  // an IPv4 literal
  assert(urlHost("http://198.51.100.7:80/f") == "198.51.100.7");
  // not a URL of the two schemes: no host
  assert(urlHost("ftp://wx.example/f").empty());
  assert(urlHost("wx.example/f").empty());
  assert(urlHost("").empty());
  assert(urlHost("http://").empty());
  assert(urlHost("http:///f").empty());
}

// ---- the hosts of a theme -------------------------------------------------------------------
static void testLocationHosts() {
  Theme t;
  std::string error;
  // no location source: no hosts, whatever the sources are
  assert(parse({{"w", "http://plain.example/f", false}}, t, error));
  assert(locationHosts(t).empty());
  // one
  assert(parse({{"w", "http://wx.example/f?lat={lat}&lon={lon}", true}}, t, error));
  assert(locationHosts(t) == "wx.example");
  // only the location sources count, in the order of the sources; each host once
  assert(parse({{"a", "http://plain.example/f", false},
                {"b", "http://one.example:81/f?x={lat}", true},
                {"c", "http://two.example/f?x={lon}", true},
                {"d", "http://ONE.example/g?x={lat}", true}},
               t, error));
  assert(locationHosts(t) == "one.example,two.example");
  // a source that has user info is refused (the list would show a host that the URL hides in; see test_location_host.cpp)
  assert(!parse({{"w", "http://api.good.example@evil.example/f?x={lat}", true}}, t, error));
  // 4 sources, 4 hosts
  assert(parse({{"a", "http://h1.example/?x={lat}", true},
                {"b", "http://h2.example/?x={lat}", true},
                {"c", "http://h3.example/?x={lat}", true},
                {"d", "http://h4.example/?x={lat}", true}},
               t, error));
  assert(locationHosts(t) == "h1.example,h2.example,h3.example,h4.example");
  // a host that is not first and not last, a repeat of the last, and of the first
  assert(parse({{"a", "http://h1.example/?x={lat}", true},
                {"b", "http://h2.example/?x={lat}", true},
                {"c", "http://h3.example/?x={lat}", true},
                {"d", "http://h2.example/?x={lon}", true}},
               t, error));
  assert(locationHosts(t) == "h1.example,h2.example,h3.example");
  assert(parse({{"a", "http://h1.example/?x={lat}", true},
                {"b", "http://h2.example/?x={lat}", true},
                {"c", "http://h3.example/?x={lat}", true},
                {"d", "http://h3.example/?x={lon}", true}},
               t, error));
  assert(locationHosts(t) == "h1.example,h2.example,h3.example");
  assert(parse({{"a", "http://h1.example/?x={lat}", true}, {"b", "http://h1.example/?x={lon}", true}}, t, error));
  assert(locationHosts(t) == "h1.example");
  // a host that is a part of another one is a host of its own
  assert(parse({{"a", "http://a.example.org/?x={lat}", true}, {"b", "http://a.example/?x={lat}", true}, {"c", "http://example.org/?x={lat}", true}}, t, error));
  assert(locationHosts(t) == "a.example.org,a.example,example.org");
  assert(parse({{"a", "http://a.example/?x={lat}", true}, {"b", "http://a.example.org/?x={lat}", true}, {"c", "http://a.exam/?x={lat}", true}}, t, error));
  assert(locationHosts(t) == "a.example,a.example.org,a.exam");
  // a URL with a port and no name has no host: the validator refuses it for a "location" source (one with nothing to
  // show and nothing to agree to), with a text of its own
  assert(!parse({{"a", "http://:80/?x={lat}", true}}, t, error));
  assert(error == "data[0].url: the host of a \"location\" source is empty");
  assert(!parse({{"a", "http://h1.example/?x={lat}", true}, {"b", "http://:80/?x={lat}", true}}, t, error));
  assert(error == "data[1].url: the host of a \"location\" source is empty");
  // locationHosts() itself still counts an empty host as one host, once, in a theme that was not built by the parser:
  // what it does not depend on is the validator's rule
  Theme built;
  for (const char* url : {"http://:80/?x={lat}", "http://h1.example/?x={lat}", "http://:81/?x={lon}"}) {
    ThemeDataSource source;
    source.id = "s";
    source.url = url;
    source.location = true;
    built.data.push_back(source);
  }
  assert(locationHosts(built) == "h1.example,");   // an empty host that comes first is the empty list, one that comes after a name is added
  built.data.erase(built.data.begin() + 1);
  assert(locationHosts(built).empty());
}

// ---- the host rule of the validator ------------------------------------------------------------
static void testHostLength() {
  Theme t;
  std::string error;
  assert(MaxLocationHost == 96);
  const std::string h96 = std::string(86, 'a') + ".example";   // 86 + 8 = 94
  const std::string host96 = h96 + "xx";                         // 96
  const std::string host97 = host96 + "x";
  assert(host96.size() == 96 && host97.size() == 97);
  assert(parse({{"w", "http://" + host96 + "/f?x={lat}", true}}, t, error));
  assert(locationHosts(t) == host96);
  assert(!parse({{"w", "http://" + host97 + "/f?x={lat}", true}}, t, error));
  assert(error == "data[0].url: the host of a \"location\" source is at most 96 bytes");
  // a port is not part of the host
  assert(parse({{"w", "http://" + host96 + ":8080/f?x={lat}", true}}, t, error));
  assert(locationHosts(t) == host96);
  assert(!parse({{"w", "http://" + host97 + ":8080/f?x={lat}", true}}, t, error));
  assert(error == "data[0].url: the host of a \"location\" source is at most 96 bytes");
  // the second source is checked with its own number
  assert(!parse({{"a", "http://ok.example/?x={lat}", true}, {"b", "http://" + host97 + "/f?x={lat}", true}}, t, error));
  assert(error == "data[1].url: the host of a \"location\" source is at most 96 bytes");
  // a source that does not send the location may have any host the URL length allows
  assert(parse({{"w", "http://" + host97 + "/f", false}}, t, error));
  assert(locationHosts(t).empty());
}

// The characters of a host: the list shows it as text and the index keeps it in a comma list, so a host that
// is not a plain name is refused for a source that sends the location.
static void testHostCharacters() {
  Theme t;
  std::string error;
  const char* const ok[] = {"http://a_b-c.example/f?x={lat}", "http://A.Example.COM:8080/f?x={lat}",
                            "http://198.51.100.7/f?x={lat}", "http://wx.example/a,b?x={lat}"};
  for (const char* url : ok) {
    assert(parse({{"w", url, true}}, t, error));
  }
  // (a @ ? # \ { } [ ] before the first / is refused with a message of its own: test_location_host.cpp)
  const char* const bad[] = {"http://a,b.example/f?x={lat}", "http://a%2Eb.example/f?x={lat}", "http://a*.example/f?x={lat}",
                             "http://a;b.example/f?x={lat}", "http://caf\xc3\xa9.example/f?x={lat}", "http://a'b.example/f?x={lat}",
                             "http://a<b.example/f?x={lat}"};
  for (const char* url : bad) {
    assert(!parse({{"w", url, true}}, t, error));
    assert(error == "data[0].url: the host of a \"location\" source has a character that is not allowed in a host name");
  }
  // the same URLs are fine for a source that does not send the location (they were before)
  for (const char* url : bad) {
    std::string plain = url;
    plain = plain.substr(0, plain.find("?x="));
    assert(parse({{"w", plain, false}}, t, error));
  }
  // the check on a host as urlHost() gives it: letters, digits, - . _ only (a colon ends a host, and braces and
  // brackets are refused before it is looked at)
  assert(locationHostChars("wx.example") && locationHostChars("a_b-c.example") && locationHostChars(""));
  assert(!locationHostChars("[2001:db8::1]") && !locationHostChars("{lat}.example") && !locationHostChars("a:b") && !locationHostChars("[ab") &&
         !locationHostChars("ab]") && !locationHostChars("a[b]") && !locationHostChars("A.example") && !locationHostChars("a b"));
}

// ---- the index line --------------------------------------------------------------------------
static InstalledTheme entry(const char* id, const char* hosts, bool consent) {
  InstalledTheme e;
  e.id = id;
  e.name = std::string("Name of ") + id;
  e.author = "Me";
  e.version = "1";
  e.bytes = 1234;
  e.valid = true;
  e.hosts = hosts;
  e.consent = consent;
  return e;
}
static std::string line(const InstalledTheme& e) { return themeIndexLine(e); }
static InstalledTheme readOne(const std::string& text, IndexEntry want = IndexEntry::Usable) {
  Memory index;
  index.data = text;
  ThemeIndexReader reader(index);
  InstalledTheme e;
  assert(reader.next(e) == want);
  return e;
}

static void testIndexLine() {
  // a theme without a location source: the line has an empty list of hosts and no switch. The list is on every line:
  // it is what tells a line of this firmware from one whose hosts are not known (3.18.0 and older write the same
  // revision and no list on any line, 3.19.0 writes no list for a theme without hosts)
  const std::string plain = line(entry("plain", "", false));
  assert(plain.find("\"loc\":[]") != std::string::npos && plain.find("\"ok\"") == std::string::npos);
  assert(plain == "{\"revision\":1,\"id\":\"plain\",\"bytes\":1234,\"name\":\"Name of plain\",\"author\":\"Me\",\"version\":\"1\",\"loc\":[]}\n");
  // hosts, switch off: "loc" only
  const std::string off = line(entry("loc", "a.example,b.example", false));
  assert(off.find("\"loc\":[\"a.example\",\"b.example\"]") != std::string::npos && off.find("\"ok\"") == std::string::npos);
  // hosts, switch on
  const std::string on = line(entry("loc", "a.example,b.example", true));
  assert(on.find("\"loc\":[\"a.example\",\"b.example\"]") != std::string::npos && on.find("\"ok\":true") != std::string::npos);
  assert(std::count(on.begin(), on.end(), '\n') == 1 && on.back() == '\n');
  // a switch with no hosts is nothing to switch on: it is not written
  assert(line(entry("plain", "", true)) == plain);
  // read back
  InstalledTheme e = readOne(on);
  assert(e.id == "loc" && e.hosts == "a.example,b.example" && e.consent && e.valid && e.bytes == 1234);
  e = readOne(off);
  assert(e.hosts == "a.example,b.example" && !e.consent);
  e = readOne(plain);
  assert(e.hosts.empty() && !e.consent && e.valid);
  // a line with the old keys only (as 3.18.0 and older write it, and 3.19.0 for a theme without hosts) is unusable: it does
  // not say the theme has no hosts, so the package is read again (and the line is written with its hosts). The second line, with "ok" and no list, no firmware
  // writes; it is here to show that a switch without a list is not read either.
  readOne("{\"revision\":1,\"id\":\"old\",\"bytes\":10,\"name\":\"N\",\"author\":\"A\",\"version\":\"1\"}\n", IndexEntry::Unusable);
  readOne("{\"revision\":1,\"id\":\"old\",\"bytes\":10,\"name\":\"N\",\"author\":\"A\",\"version\":\"1\",\"ok\":true}\n", IndexEntry::Unusable);
  // an empty list is a theme with no hosts, and "ok" with no hosts is not a consent
  e = readOne("{\"revision\":1,\"id\":\"old\",\"bytes\":10,\"name\":\"N\",\"author\":\"A\",\"version\":\"1\",\"loc\":[]}\n");
  assert(e.id == "old" && e.hosts.empty() && !e.consent && e.valid);
  e = readOne("{\"revision\":1,\"id\":\"old\",\"bytes\":10,\"name\":\"N\",\"author\":\"A\",\"version\":\"1\",\"loc\":[],\"ok\":true}\n");
  assert(e.hosts.empty() && !e.consent);
  // "ok" that is not the boolean true is off
  e = readOne("{\"revision\":1,\"id\":\"o\",\"bytes\":10,\"name\":\"N\",\"author\":\"A\",\"version\":\"1\",\"loc\":[\"h.example\"],\"ok\":1}\n");
  assert(e.hosts == "h.example" && !e.consent);
  e = readOne("{\"revision\":1,\"id\":\"o\",\"bytes\":10,\"name\":\"N\",\"author\":\"A\",\"version\":\"1\",\"loc\":[\"h.example\"],\"ok\":\"true\"}\n");
  assert(e.hosts == "h.example" && !e.consent);
  e = readOne("{\"revision\":1,\"id\":\"o\",\"bytes\":10,\"name\":\"N\",\"author\":\"A\",\"version\":\"1\",\"loc\":[\"h.example\"],\"ok\":false}\n");
  assert(e.hosts == "h.example" && !e.consent);
  // "loc" that is not a list of at most 4 strings of at most 96 bytes each: the line is unusable (the package is inspected)
  const std::string head = "{\"revision\":1,\"id\":\"o\",\"bytes\":10,\"name\":\"N\",\"author\":\"A\",\"version\":\"1\",";
  readOne(head + "\"loc\":\"h.example\"}\n", IndexEntry::Unusable);
  readOne(head + "\"loc\":[1]}\n", IndexEntry::Unusable);
  readOne(head + "\"loc\":[\"\"]}\n", IndexEntry::Unusable);
  readOne(head + "\"loc\":[\"a\",\"b\",\"c\",\"d\",\"e\"]}\n", IndexEntry::Unusable);
  readOne(head + "\"loc\":[\"" + std::string(97, 'a') + "\"]}\n", IndexEntry::Unusable);
  readOne(head + "\"loc\":[\"a\",\"b\",\"c\",\"d\"]}\n", IndexEntry::Usable);
  readOne(head + "\"loc\":[\"" + std::string(96, 'a') + "\"]}\n", IndexEntry::Usable);
  // a host with a comma cannot be told apart in the joined text: unusable
  readOne(head + "\"loc\":[\"a,b\"]}\n", IndexEntry::Unusable);
  // the longest line still fits MaxIndexLine: 4 hosts of 96 bytes, switch on
  InstalledTheme big = entry("big", "", true);
  big.name = std::string(96, 'n');
  big.author = std::string(96, 'a');
  for (int i = 0; i < 4; ++i) big.hosts += (i ? "," : "") + std::string(96, char('a' + i));
  assert(line(big).size() < MaxIndexLine);
  e = readOne(line(big));
  assert(e.hosts == big.hosts && e.consent);
}

// ---- the index copied with a changed line, a reinstall, a delete, and the set at boot ------
static std::string copy(const std::string& from, const std::string& id, const InstalledTheme* added, const char* consentId = nullptr, bool consent = false) {
  Memory index;
  index.data = from;
  Text to;
  assert(copyThemeIndex(index, to, id, added, consentId, consent));
  return to.data;
}
static void testIndexCopy() {
  const std::string a = line(entry("a", "a.example", false)), b = line(entry("b", "b.example", false)), c = line(entry("c", "", false));
  const std::string all = a + b + c;
  // no change at all: byte for byte the same
  assert(copy(all, "none", nullptr) == all);
  // the switch of b goes on: only b's line changes, the others are the same bytes, the order is kept
  const std::string bOn = line(entry("b", "b.example", true));
  assert(copy(all, "none", nullptr, "b", true) == a + bOn + c);
  // and off again
  assert(copy(a + bOn + c, "none", nullptr, "b", false) == all);
  // off for a line that is off, on for an ID that has no line: nothing changes
  assert(copy(all, "none", nullptr, "b", false) == all);
  assert(copy(all, "none", nullptr, "zzz", true) == all);
  // a line with no hosts is never switched on
  assert(copy(all, "none", nullptr, "c", true) == all);
  // a reinstall: the old line goes, the new one has no switch, so a new install asks again
  const std::string withOn = a + bOn + c;
  InstalledTheme fresh = entry("b", "b.example", false);
  assert(copy(withOn, "b", &fresh) == a + c + b);   // the install appends the new line (as it always did)
  assert(copy(withOn, "b", &fresh).find("\"ok\"") == std::string::npos);
  // a delete: the line goes with its switch, the other lines are the same bytes
  assert(copy(withOn, "b", nullptr) == a + c);
  // another ID's reinstall or delete leaves b's switch
  assert(copy(withOn, "a", nullptr) == bOn + c);
  InstalledTheme freshA = entry("a", "a.example", false);
  assert(copy(withOn, "a", &freshA) == bOn + c + a);
  // a factory reset (allOff): every line is written with the switch off, the lines and their order stay, and the
  // set that boot reads from it is empty
  {
    const std::string aOn = line(entry("a", "a.example", true));
    Memory index;
    index.data = aOn + bOn + c + line(entry("d", "d.example", true));
    Text to;
    assert(copyThemeIndex(index, to, "none", nullptr, nullptr, false, true));
    assert(to.data == a + b + c + line(entry("d", "d.example", false)));
    assert(to.data.find("\"ok\"") == std::string::npos);
    Memory off;
    off.data = to.data;
    LocationConsent none;
    none.set("a", true);
    loadConsent(off, none);
    assert(none.ids().empty());
    // no index: an empty copy, and the same call is fine
    Memory nothing;
    Text empty;
    assert(copyThemeIndex(nothing, empty, "none", nullptr, nullptr, false, true) && empty.data.empty());
  }
  // a line with the old keys only (3.19.0 and older, see testIndexLine()) is not copied: its package is read when the list is next
  // read, and the line is written then, with its hosts. The lines of this firmware around it are the same bytes.
  {
    const std::string old = "{\"revision\":1,\"id\":\"old\",\"bytes\":10,\"name\":\"N\",\"author\":\"A\",\"version\":\"1\"}\n";
    assert(copy(a + old + c, "none", nullptr) == a + c);
    InstalledTheme fresh2 = entry("e", "e.example", false);
    assert(copy(a + old + c, "none", &fresh2) == a + c + line(fresh2));
    // it cannot hold a switch: "ok" with no list is not read
    Memory withOk;
    withOk.data = "{\"revision\":1,\"id\":\"old\",\"bytes\":10,\"name\":\"N\",\"author\":\"A\",\"version\":\"1\",\"ok\":true}\n";
    LocationConsent none;
    none.set("old", true);
    loadConsent(withOk, none);
    assert(none.ids().empty());
  }
  // the set at boot: only lines with hosts and the switch
  LocationConsent set;
  Memory index;
  index.data = line(entry("a", "a.example", true)) + bOn + c + line(entry("d", "d.example", false));
  loadConsent(index, set);
  assert(set.allowed("a") && set.allowed("b") && !set.allowed("c") && !set.allowed("d"));
  // loading adds to nothing that was there before: it starts from an empty set
  set.set("stale", true);
  loadConsent(index, set);
  assert(!set.allowed("stale") && set.allowed("a") && set.allowed("b"));
  // no index (an empty source): nothing is on
  Memory none;
  loadConsent(none, set);
  assert(set.ids().empty());
  // an unusable line (an over-long host list) is skipped and the lines after it still count
  Memory mixed;
  mixed.data = "{\"revision\":1,\"id\":\"bad\",\"bytes\":1,\"name\":\"N\",\"author\":\"A\",\"version\":\"1\",\"loc\":[\"x\"],\"ok\":true,\"junk\":[1,2,3]}\nnot json at all\n" + bOn;
  loadConsent(mixed, set);
  assert(set.allowed("b") && !set.allowed("not"));
}

// ---- the package inspection --------------------------------------------------------------------
static void testInspect() {
  Memory p;
  p.data = package("loc", {{"a", "http://api.example/f?x={lat}", true}, {"b", "http://plain.example/f", false}});
  InstalledTheme e = inspectInstalledTheme(p, "loc");
  assert(e.valid && e.hosts == "api.example" && !e.consent);
  p.data = package("plain", {{"a", "http://plain.example/f", false}});
  e = inspectInstalledTheme(p, "plain");
  assert(e.valid && e.hosts.empty() && !e.consent);
  p.data = "broken package";
  e = inspectInstalledTheme(p, "broken");
  assert(!e.valid && e.hosts.empty());
  // a package under another ID is not valid and shows no hosts
  p.data = package("loc", {{"a", "http://api.example/f?x={lat}", true}});
  e = inspectInstalledTheme(p, "other");
  assert(!e.valid && e.hosts.empty());
}

// ---- the check of a grant ------------------------------------------------------------------------
// grantVerdict() reads a package the way inspectInstalledTheme() does (the same Package::validate()), keeps no copy of the
// theme beyond what the index line needs, and says what POST /api/themes/location answers. For every package here, and
// for the hosts the page may have shown, its answer follows from what inspectInstalledTheme() finds, and `found` holds
// the fields that inspectInstalledTheme() gives.
static const char* verdictName(GrantVerdict v) {
  switch (v) {
    case GrantVerdict::Ok: return "Ok";
    case GrantVerdict::MemoryError: return "MemoryError";
    case GrantVerdict::Invalid: return "Invalid";
    case GrantVerdict::NoLocation: return "NoLocation";
    case GrantVerdict::HostsChanged: return "HostsChanged";
  }
  return "?";
}
static void testGrantVerdict() {
  const std::string two = package("loc", {{"a", "http://a.example/f?x={lat}", true}, {"b", "http://b.example/f?y={lon}", true}, {"c", "http://a.example/g?z={lat}", true}});
  struct Case { const char* what; std::string data, id; };
  const std::vector<Case> cases = {
      {"one host", package("loc", {{"a", "http://api.example/f?x={lat}", true}, {"b", "http://plain.example/f", false}}), "loc"},
      {"two hosts, one twice", two, "loc"},
      {"no location source", package("plain", {{"a", "http://plain.example/f", false}}), "plain"},
      {"not a package", "broken package", "broken"},
      {"an empty file", "", "loc"},
      {"a truncated package", two.substr(0, two.size() - 30), "loc"},
      {"another ID inside", package("loc", {{"a", "http://api.example/f?x={lat}", true}}), "other"},
      {"an ID that is not an ID", package("loc", {{"a", "http://api.example/f?x={lat}", true}}), "Not An ID"},
  };
  int ok = 0, noLocation = 0, hostsChanged = 0, invalid = 0;
  for (const Case& c : cases) {
    Memory p;
    p.data = c.data;
    const InstalledTheme e = inspectInstalledTheme(p, c.id);
    for (const std::string& shown : {e.hosts, std::string("other.example"), std::string(), e.hosts + ",", std::string("a.example,b.example")}) {
      ListedTheme found;
      const GrantVerdict v = grantVerdict(p, c.id.c_str(), shown.c_str(), found);
      GrantVerdict want = GrantVerdict::Ok;
      if (e.unchecked) want = GrantVerdict::MemoryError;
      else if (!e.valid) want = GrantVerdict::Invalid;
      else if (e.hosts.empty()) want = GrantVerdict::NoLocation;
      else if (shown != e.hosts) want = GrantVerdict::HostsChanged;
      if (v != want) {
        std::cout << "FAIL " << c.what << " shown [" << shown << "]: " << verdictName(v) << ", not " << verdictName(want) << std::endl;
        assert(false);
      }
      ok += v == GrantVerdict::Ok;
      noLocation += v == GrantVerdict::NoLocation;
      hostsChanged += v == GrantVerdict::HostsChanged;
      invalid += v == GrantVerdict::Invalid;
      if (v == GrantVerdict::Ok) {
        assert(found.valid && found.bytes == e.bytes);
        assert(std::string(found.id()) == e.id && std::string(found.name()) == e.name && std::string(found.author()) == e.author);
        assert(std::string(found.version()) == e.version && std::string(found.hosts()) == e.hosts && std::string(found.error()).empty());
      } else {
        assert(!found.valid && std::string(found.id()).empty() && std::string(found.hosts()).empty());   // nothing was kept of a refused check
      }
    }
  }
  if (!(ok == 3 && noLocation == 5 && invalid == 25 && hostsChanged == 7)) {   // 8 packages, 5 lists of hosts each
    std::cout << "FAIL the verdicts: Ok " << ok << " (3), NoLocation " << noLocation << " (5), Invalid " << invalid << " (25), HostsChanged " << hostsChanged << " (7)" << std::endl;
    assert(false);
  }
  // a grant takes the hosts of the package it reads, joined as the list joins them
  Memory p;
  p.data = two;
  ListedTheme found;
  assert(grantVerdict(p, "loc", "a.example,b.example", found) == GrantVerdict::Ok && std::string(found.hosts()) == "a.example,b.example");
}

// ---- the check of the list ---------------------------------------------------------------------------
// The list checks a package it has no index line for with inspectListed(): the verdict and the texts of
// inspectInstalledTheme(), filled into the listed row (what the list had made of the directory: the ID in every
// field, the size), and the summary of the package on the heap, not in the 4 KB loop stack's frame
// (tests/theme/check_grant_stack.sh). For every package here the row holds what inspectInstalledTheme() gives, field by field.
static void testListedCheck() {
  const std::string two = package("loc", {{"a", "http://a.example/f?x={lat}", true}, {"b", "http://b.example/f?y={lon}", true}, {"c", "http://a.example/g?z={lat}", true}});
  struct Case { const char* what; std::string data, id; bool valid; };
  const std::vector<Case> cases = {
      {"one host", package("loc", {{"a", "http://api.example/f?x={lat}", true}, {"b", "http://plain.example/f", false}}), "loc", true},
      {"two hosts, one twice", two, "loc", true},
      {"no location source", package("plain", {{"a", "http://plain.example/f", false}}), "plain", true},
      {"not a package", "broken package", "broken", false},
      {"an empty file", "", "loc", false},
      {"a truncated package", two.substr(0, two.size() - 30), "loc", false},
      {"another ID inside", package("loc", {{"a", "http://api.example/f?x={lat}", true}}), "other", false},
      {"an ID that is not an ID", package("loc", {{"a", "http://api.example/f?x={lat}", true}}), "Not An ID", false},
  };
  size_t valid = 0, invalid = 0;
  for (const Case& c : cases) {
    Memory p;
    p.data = c.data;
    const InstalledTheme e = inspectInstalledTheme(p, c.id);
    ListedTheme row;
    row.set(c.id.c_str(), c.id.c_str(), "", "", "");   // as the list makes the row from the directory
    row.bytes = 4242;
    const bool answer = inspectListed(p, row);
    if (answer != e.valid || row.valid != e.valid) {
      std::cout << "FAIL " << c.what << ": the list's check says " << answer << "/" << row.valid << ", inspectInstalledTheme() says " << e.valid << std::endl;
      assert(false);
    }
    if (c.valid != e.valid) {
      std::cout << "FAIL " << c.what << ": the case expects valid=" << c.valid << std::endl;
      assert(false);
    }
    const bool same = std::string(row.id()) == e.id && std::string(row.name()) == e.name && std::string(row.author()) == e.author &&
                      std::string(row.version()) == e.version && std::string(row.error()) == e.error && std::string(row.hosts()) == e.hosts;
    if (!same || row.bytes != 4242 || row.consent) {
      std::cout << "FAIL " << c.what << ": the row is [" << row.id() << "|" << row.name() << "|" << row.author() << "|" << row.version() << "|" << row.error() << "|" << row.hosts()
                << "], inspectInstalledTheme() gives [" << e.id << "|" << e.name << "|" << e.author << "|" << e.version << "|" << e.error << "|" << e.hosts << "]" << std::endl;
      assert(false);
    }
    // a package that is refused is never taken for one that could not be checked, and a valid one has no error
    assert(isMemoryError(row.error()) == e.unchecked && (!e.valid || *row.error() == 0));
    (answer ? valid : invalid)++;
  }
  assert(valid == 3 && invalid == 5);   // 8 packages
  // the hosts of a package that sends the location, and nothing else of the index line, are in the row
  Memory p;
  p.data = two;
  ListedTheme row;
  row.set("loc", "loc", "", "", "");
  assert(inspectListed(p, row) && std::string(row.hosts()) == "a.example,b.example" && !row.consent);
}

// ---- GET /api/themes -----------------------------------------------------------------------------
static std::string replyOf(const BlockList<ListedTheme>& themes) {
  Text out;
  assert(writeThemeList<16>("sel", "", 1000, themes, out));
  return out.data;
}
static void testListing() {
  BlockList<ListedTheme> themes;
  themes.reserve(4);
  ListedTheme& plain = themes.emplace_back();
  plain.set("plain", "Plain", "Me", "1", "");
  plain.bytes = 100;
  plain.valid = true;
  // a theme with no hosts: the same bytes as before the feature, even with the flag set (it has nothing to switch)
  const std::string before = replyOf(themes);
  assert(before == "{\"selected\":\"sel\",\"error\":\"\",\"freeBytes\":1000,\"themes\":[{\"id\":\"plain\",\"name\":\"Plain\",\"author\":\"Me\","
                   "\"version\":\"1\",\"bytes\":100,\"valid\":true,\"error\":\"\"}]}");
  plain.consent = true;
  assert(replyOf(themes) == before);
  plain.consent = false;
  // a theme with hosts: two more keys at the end of its object
  ListedTheme& loc = themes.emplace_back();
  loc.set("loc", "Loc", "Me", "2", "");
  loc.bytes = 200;
  loc.valid = true;
  loc.setHosts("a.example,b.example");
  assert(std::string(loc.hosts()) == "a.example,b.example");
  assert(replyOf(themes) == before.substr(0, before.size() - 2) +
                                ",{\"id\":\"loc\",\"name\":\"Loc\",\"author\":\"Me\",\"version\":\"2\",\"bytes\":200,\"valid\":true,\"error\":\"\","
                                "\"locationHosts\":\"a.example,b.example\",\"locationConsent\":false}]}");
  loc.consent = true;
  assert(replyOf(themes).find("\"locationHosts\":\"a.example,b.example\",\"locationConsent\":true}") != std::string::npos);
  // the other fields do not take the hosts with them, and the hosts survive a new set() of the other fields
  loc.set("loc", "Loc 2", "Me", "3", "an error");
  assert(std::string(loc.id()) == "loc" && std::string(loc.name()) == "Loc 2" && std::string(loc.version()) == "3" &&
         std::string(loc.error()) == "an error" && std::string(loc.hosts()) == "a.example,b.example");
  loc.setHosts("c.example");
  assert(std::string(loc.hosts()) == "c.example" && std::string(loc.error()) == "an error" && std::string(loc.id()) == "loc");
  loc.setHosts("");
  assert(std::string(loc.hosts()).empty() && std::string(loc.name()) == "Loc 2");
  // a text field with a quote is escaped, hosts included
  loc.setHosts("a\"b");
  assert(replyOf(themes).find("\"locationHosts\":\"a\\\"b\"") != std::string::npos);
  // the piece size does not change the bytes
  Text small;
  assert(writeThemeList<5>("sel", "", 1000, themes, small));
  assert(small.data == replyOf(themes));
}

int main() {
  testConsentSet();
  testUrlHost();
  testLocationHosts();
  testHostLength();
  testHostCharacters();
  testIndexLine();
  testIndexCopy();
  testInspect();
  testGrantVerdict();
  testListedCheck();
  testListing();
  std::cout << "location consent tests passed\n";
  return 0;
}
