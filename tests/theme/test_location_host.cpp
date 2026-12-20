// The host the user approves is the host the device connects to (review of #230, blocking items 1 and 2).
//
// The theme list shows the host of each "location" source, and the user switches the location on for
// that host. HTTPClient::begin() of both Arduino cores reads a URL in its own way:
//   - the authority is the text after "://" up to the FIRST `/` (or the end of the URL): a `?` or a
//     `#` does not end it;
//   - user info is the text up to the FIRST `@` of the authority;
//   - the host is what is left, up to the first `:` (the ESP8266 core), and the rest is the port.
// So urlHost() must read a URL in that way, and a "location" URL must not have a character in its
// authority with which a reader of the URL and the client could disagree: @ ? # \ { } [ ]
// ({lat} and {lon} in a host would also change the host with the location, and send it to the resolver).
//
// Each case is checked on its own and printed when it fails (this is not an assert that stops at the
// first one), so a run that fails lists every URL that is read wrong.
#include "ThemeEngine.h"
#include <cstdio>
#include <string>
#include <vector>
using namespace smalltv;

static int failures = 0;
#define CHECKF(cond, ...) do { if (!(cond)) { std::printf("FAIL %s:%d  %s: ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); failures++; } } while (0)

// A spec 2 theme with one data source.
static bool parseUrl(const std::string& url, bool location, Theme& theme, std::string& error) {
  error.clear();
  std::string text;   // the URL as JSON text: a backslash is written twice
  for (char c : url) text += c == '\\' ? std::string("\\\\") : std::string(1, c);
  const std::string json = "{\"spec\":2,\"theme\":{\"id\":\"test\",\"name\":\"Test\",\"author\":\"test\",\"version\":\"1\"},"
                           "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},"
                           "\"data\":[{\"id\":\"w\",\"url\":\"" + text + "\",\"interval\":300,\"insecureTls\":true," +
                           (location ? "\"location\":true," : "") + "\"fields\":[{\"id\":\"temp\",\"path\":\"t\"}]}],"
                           "\"layers\":[{\"id\":\"t00\",\"type\":\"text\",\"x\":8,\"y\":8,\"anchor\":\"top-left\",\"value\":\"{w.temp}\",\"size\":16,\"color\":\"#101010\"}]}";
  return parseTheme(json, theme, error);
}

// The text the validator gives for a URL whose authority has a character that is not allowed.
static const char* const Authority = "data[0].url: the host of a \"location\" source is the text before the first /, and it has none of @ ? # \\ { } [ ]";
static const char* const HostChars = "data[0].url: the host of a \"location\" source has a character that is not allowed in a host name";
static const char* const EmptyHost = "data[0].url: the host of a \"location\" source is empty";

struct Case {
  const char* label;
  const char* url;
  const char* clientHost;   // the host as HTTPClient::begin() of the ESP8266 core reads it (urlHost)
  bool accepted;            // as a "location" source
};

static const Case cases[] = {
  // --- the two URLs of the review: the list used to show good.example, the client connects to evil.example
  {"review 1: ? then @", "http://good.example?@evil.example/w?lat={lat}&lon={lon}", "evil.example", false},
  {"review 1: # then @", "http://good.example#@evil.example/w?lat={lat}&lon={lon}", "evil.example", false},
  {"review 2: two @ and a port", "http://a@evil.example:80@good.example/?q={lat}", "evil.example", false},
  // --- {lat} and {lon} in the host (review, blocking item 2)
  {"lat and lon in the host", "https://x.{lat}.{lon}.com/", "x.{lat}.{lon}.com", false},
  {"lon in the host", "http://wx.{lon}.example/f?q={lat}", "wx.{lon}.example", false},
  {"lat is the whole host", "http://{lat}/f?q={lon}", "{lat}", false},
  {"lat in the port", "http://wx.example:{lat}/f", "wx.example", false},
  {"another span in the host", "http://wx.{x}.example/f?q={lat}", "wx.{x}.example", false},
  {"a lone } in the host", "http://wx}.example/f?q={lat}", "wx}.example", false},
  // --- a backslash
  {"backslash", "http://wx.example\\evil.example/f?q={lat}", "wx.example\\evil.example", false},
  {"backslash after a /", "http://wx.example/f\\g?q={lat}", "wx.example", true},
  // --- user info: any @ in the authority is refused (the list shows one host; no user info to hide in)
  {"user info with a password", "http://u:p@wx.example/f?q={lat}", "wx.example", false},
  {"user info", "http://u@wx.example/f?q={lat}", "wx.example", false},
  {"user info, host looks like the user", "https://api.good.example@evil.example/f?q={lat}", "evil.example", false},
  {"two @", "http://a@b@wx.example/f?q={lat}", "b@wx.example", false},
  {"@ only", "http://@wx.example/f?q={lat}", "wx.example", false},
  // --- ? and # end nothing: with no / the whole rest is the authority
  {"? and no path", "http://wx.example?q={lat}", "wx.example?q={lat}", false},
  {"# and no path", "http://wx.example#{lat}", "wx.example#{lat}", false},
  {"? before the path", "http://wx.example?x=1/f?q={lat}", "wx.example?x=1", false},
  // --- IPv6 in brackets: the ESP8266 core ends the host at the first ':' (host "[2001"), the ESP32 core reads the
  // brackets; the two do not agree, so a location source has none
  {"IPv6", "http://[2001:db8::1]/f?q={lat}", "[2001", false},
  {"IPv6 with a port", "http://[2001:db8::1]:8080/f?q={lat}", "[2001", false},
  {"[ alone", "http://a[b.example/f?q={lat}", "a[b.example", false},
  {"] alone", "http://a]b.example/f?q={lat}", "a]b.example", false},
  // --- what stays valid
  {"plain", "http://wx.example/f?q={lat}", "wx.example", true},
  {"no query", "http://wx.example/{lat}/{lon}", "wx.example", true},
  {"https", "https://api.open-meteo.com/v1/forecast?latitude={lat}&longitude={lon}", "api.open-meteo.com", true},
  {"upper case host", "http://WX.Example.COM/f?q={lat}", "wx.example.com", true},
  {"a port", "http://wx.example:8080/f?q={lat}", "wx.example", true},
  {"an IPv4 address and a port", "http://198.51.100.7:81/f?q={lon}", "198.51.100.7", true},
  {"name characters", "http://a_b-c.example/f?q={lat}", "a_b-c.example", true},
  {"a name of one character", "http://a/f?q={lat}", "a", true},
  {"@ after the path", "http://wx.example/f?x=a@b.example&q={lat}", "wx.example", true},
  {"# after the path", "http://wx.example/f?q={lat}#a@b", "wx.example", true},
  {"? after the path", "http://wx.example/f?q={lat}?x=1", "wx.example", true},
  {": after the path", "http://wx.example/f?t=12:30&q={lat}", "wx.example", true},
  {"[ ] after the path", "http://wx.example/f?q={lat}&x[0]=1", "wx.example", true},
  // --- no host at all: nothing for the list to show and nothing for the user to agree to (the client fails to connect
  // on its own, but the rule says it: review of #230, optional item 1)
  {"a port and no name", "http://:80/f?q={lat}", "", false},
  {"a port and no name, a path of coordinates", "http://:80/{lat}/{lon}", "", false},
  {"a colon and no name", "http://:/f?q={lat}", "", false},
  {"https, a port and no name", "https://:443/f?q={lat}", "", false},
};

static void testCases() {
  for (const Case& c : cases) {
    CHECKF(urlHost(c.url) == c.clientHost, "%s: %s: the host is \"%s\", the client reads \"%s\"", c.label, c.url, urlHost(c.url).c_str(), c.clientHost);
    Theme theme;
    std::string error;
    const bool ok = parseUrl(c.url, true, theme, error);
    CHECKF(ok == c.accepted, "%s: %s: as a \"location\" source it is %s (%s)", c.label, c.url, ok ? "accepted" : "refused", error.c_str());
    // what the user is shown is what the client connects to
    if (ok) CHECKF(locationHosts(theme) == c.clientHost, "%s: %s: the list shows \"%s\"", c.label, c.url, locationHosts(theme).c_str());
    // the same URL is no business of the rule for a source that sends nothing: it has no placeholder and was valid before
    std::string plain = c.url;
    for (const char* span : {"{lat}", "{lon}"})
      for (size_t at = 0; (at = plain.find(span)) != std::string::npos;) plain.replace(at, 5, "0");
    CHECKF(parseUrl(plain, false, theme, error), "%s: %s: without \"location\" it is refused: %s", c.label, plain.c_str(), error.c_str());
  }
}

// The message names the rule, and the host rule that came before it is still there for what it is for.
static void testMessages() {
  Theme theme;
  std::string error;
  for (const char* url : {"http://good.example?@evil.example/w?lat={lat}&lon={lon}", "http://good.example#@evil.example/w?lat={lat}&lon={lon}",
                          "http://a@evil.example:80@good.example/?q={lat}", "https://x.{lat}.{lon}.com/", "http://wx.example\\evil.example/f?q={lat}",
                          "http://u:p@wx.example/f?q={lat}", "http://wx.example?q={lat}", "http://wx.example#{lat}", "http://[2001:db8::1]:8080/f?q={lat}",
                          // a ? or a # alone before the first / (nothing else is in the way: the placeholder is after the /)
                          "http://wx.example?x=1/f?q={lat}", "http://wx.example#x=1/f?q={lat}",
                          "http://a[b.example/f?q={lat}", "http://a]b.example/f?q={lat}"}) {
    CHECKF(!parseUrl(url, true, theme, error), "%s is accepted", url);
    CHECKF(error == Authority, "%s: the message is \"%s\"", url, error.c_str());
  }
  // a host that is plain but has a character of its own that is not a host name
  for (const char* url : {"http://a,b.example/f?q={lat}", "http://a%2Eb.example/f?q={lat}", "http://a*.example/f?q={lat}", "http://a;b.example/f?q={lat}",
                          "http://caf\xc3\xa9.example/f?q={lat}", "http://a'b.example/f?q={lat}", "http://a<b.example/f?q={lat}"}) {
    CHECKF(!parseUrl(url, true, theme, error), "%s is accepted", url);
    CHECKF(error == HostChars, "%s: the message is \"%s\"", url, error.c_str());
  }
  // a URL that has a port and no name: the host is empty, and the message says that, not that a character is wrong
  for (const char* url : {"http://:80/x?lat={lat}", "http://:80/f?q={lat}", "http://:/f?q={lat}", "https://:443/f?q={lat}", "http://:8080/{lat}/{lon}"}) {
    CHECKF(!parseUrl(url, true, theme, error), "%s is accepted", url);
    CHECKF(error == EmptyHost, "%s: the message is \"%s\"", url, error.c_str());
  }
  // the second source is told with its own number
  {
    const std::string json = std::string("{\"spec\":2,\"theme\":{\"id\":\"test\",\"name\":\"Test\",\"author\":\"test\",\"version\":\"1\"},"
                                         "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"data\":["
                                         "{\"id\":\"w\",\"url\":\"http://wx.example/f?q={lat}\",\"interval\":300,\"location\":true,\"fields\":[{\"id\":\"temp\",\"path\":\"t\"}]},"
                                         "{\"id\":\"v\",\"url\":\"http://:80/f?q={lat}\",\"interval\":300,\"location\":true,\"fields\":[{\"id\":\"temp\",\"path\":\"t\"}]}],"
                                         "\"layers\":[{\"id\":\"t00\",\"type\":\"text\",\"x\":8,\"y\":8,\"anchor\":\"top-left\",\"value\":\"{w.temp}\",\"size\":16,\"color\":\"#101010\"}]}");
    CHECKF(!parseTheme(json, theme, error) && error == "data[1].url: the host of a \"location\" source is empty", "the second source: \"%s\"", error.c_str());
  }
  // a name is letters, digits, - . _ and nothing else (no braces, no brackets: those never come here); that no name at all is refused
  // is a rule apart (above), so the character test still says yes to ""
  CHECKF(locationHostChars("wx.example") && locationHostChars("a_b-c.example") && locationHostChars("198.51.100.7") && locationHostChars(""), "a plain name");
  CHECKF(locationHostChars("abcdefghijklmnopqrstuvwxyz0123456789-._"), "every character of a name");   // a, z, 0, 9 and the three signs are the ends of the ranges
  CHECKF(!locationHostChars("`") && !locationHostChars("{") && !locationHostChars("/") && !locationHostChars(":") && !locationHostChars("@") &&
         !locationHostChars("A") && !locationHostChars("Z"),
         "the characters next to the ranges are not names");   // ` { / : @ are next to a, z, 0 and 9; A and Z are upper case
  CHECKF(!locationHostChars("{lat}.example") && !locationHostChars("[2001:db8::1]") && !locationHostChars("a:b") && !locationHostChars("A.example") &&
         !locationHostChars("a b") && !locationHostChars("a@b") && !locationHostChars("a?b") && !locationHostChars("a#b") && !locationHostChars("a\\b"),
         "a name with a character that is not one");
}

// The host as the client reads it, without the checks of a location source.
static void testClientHost() {
  CHECKF(urlHost("http://wx.example?q=1") == "wx.example?q=1", "the query is part of the host, as the client reads it");
  CHECKF(urlHost("http://wx.example#top") == "wx.example#top", "the fragment is part of the host");
  CHECKF(urlHost("http://wx.example/f?x=a@b.example") == "wx.example", "an @ after the / is not user info");
  CHECKF(urlHost("http://wx.example?x=a@b.example") == "b.example", "with no /, an @ is user info");
  CHECKF(urlHost("http://a:p@w:81/f") == "w", "user info up to the first @, then the host up to the first :");
  CHECKF(urlHost("http://a@b:80@c/f") == "b", "the host is read after the first @, the port after the first :");
  CHECKF(urlHost("http://a@@c/f") == "@c", "the host is what follows the first @");
  CHECKF(urlHost("http://wx.example:/f") == "wx.example", "an empty port");
  CHECKF(urlHost("https://WX.example/f") == "wx.example", "lower case");
  CHECKF(urlHost("http://AZ.Za/f") == "az.za", "lower case, A and Z");
  CHECKF(urlHost("http://@A.example/f") == "a.example" && urlHost("http://a@b.example/f?x=@c") == "b.example", "user info ends at the first @, the text after the / is not read");
  CHECKF(!locationAuthorityChars("ftp://wx.example/f?q={lat}") && !locationAuthorityChars("wx.example/f") && !locationAuthorityChars(""),
         "a URL that is not http:// or https:// has no authority that can be accepted");
  CHECKF(locationAuthorityChars("http://wx.example/") && locationAuthorityChars("https://wx.example:81/f@?#\\{}[]") && locationAuthorityChars("http://wx.example"),
         "what follows the first / is not looked at");
  CHECKF(urlHost("ftp://wx.example/f").empty() && urlHost("wx.example/f").empty() && urlHost("").empty() && urlHost("http://").empty() && urlHost("http:///f").empty(),
         "not a URL of the two schemes, or no host");
}

int main() {
  testCases();
  testMessages();
  testClientHost();
  if (failures) {
    std::printf("%d checks failed\n", failures);
    return 1;
  }
  std::printf("location host tests passed (%u URLs)\n", unsigned(sizeof cases / sizeof cases[0]));
  return 0;
}
