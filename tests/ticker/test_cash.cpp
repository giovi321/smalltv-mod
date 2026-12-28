// The cash.ch fetch: the quote and the daily closes come in one GraphQL GET.
// StockClient.cpp is the firmware's own code; the network is a body and a
// status code the test sets, and the shim records each request's URL.
//
// Build: see run.sh.
#include "features/ticker/StockClient.cpp"
#include <LittleFS.h>
#include <cstdio>
#include <cstdlib>
#include <string>

static int failures = 0, checks = 0;
#define CHECK(cond) do { ++checks; if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

uint32_t g_millis = 1000;
WiFiClass WiFi;
MDNSClass MDNS;
UpdateClass Update;
EspClass ESP;
FSClass LittleFS;

static bool tlsReady = true;
bool tlsHeapReady(uint32_t, uint32_t) { return tlsReady; }
bool appModeCompiled(uint8_t) { return true; }
bool appCarouselHasPage(const Settings&) { return true; }

struct Body : Stream {
  std::string bytes; size_t pos = 0;
  int read() override { return pos < bytes.size() ? (unsigned char)bytes[pos++] : -1; }
  int peek() override { return pos < bytes.size() ? (unsigned char)bytes[pos] : -1; }
  int available() override { return int(bytes.size() - pos); }
};
static Body body;

static const char* KEY = "123456789-246-333";   // made-up listing key

static Settings device() {
  Settings s;
  s.setDefaults();
  s.mode = MODE_STOCKS;
  s.ticker.range = "5d";
  s.ticker.points = 48;
  s.ticker.showChart = true;
  s.ticker.symbolCount = 1;
  std::snprintf(s.ticker.symbols[0].symbol, MAX_SYMBOL_LEN, "%s", KEY);
  s.ticker.symbols[0].name[0] = 0;
  s.ticker.symbols[0].source = SRC_CASH;
  s.ticker.symbols[0].qty = s.ticker.symbols[0].cost = 0;
  return s;
}

static std::string quote(const char* lval) {
  return std::string("\"quoteList\":{\"quoteList\":{\"edges\":[{\"node\":{\"lval\":") + lval +
         ",\"iNetVperprV\":\"4.45\",\"perfPercentage\":\"0.46\",\"mCur\":\"USD\",\"mShortName\":\"Example AMC\"}}]}}";
}
static std::string chart(const char* prices) {
  return std::string("\"integration\":{\"solid\":{\"chart\":{\"timeserie\":{\"prices\":") + prices + "}}}}";
}
static std::string reply(const std::string& a, const std::string& b) { return "{\"data\":{" + a + "," + b + "}}"; }
static const char* FIVE =
    "[{\"close\":921.69},{\"close\":930.5},{\"close\":null},{\"close\":967.5},{\"close\":971.95}]";

// One service() call with the symbol due, answered by `json`.
static void serve(const Settings& s, const std::string& json, int status = 200) {
  body.bytes = json; body.pos = 0;
  httpStatus() = status;
  g_millis += 1000000;
  stocksService(s);
}
static const StockData& d() { return stockAt(0); }
// Parsed floats may differ from the literal in the last bit.
static bool near(float a, float b) { return fabsf(a - b) < 0.001f; }
// The sparkline of FIVE (its null is skipped).
static bool fiveKept() {
  return d().sparkCount == 4 && near(d().spark[0], 921.69f) && near(d().spark[3], 971.95f);
}

static std::string decoded(const std::string& url) {
  std::string out;
  for (size_t i = 0; i < url.size(); i++) {
    if (url[i] == '%' && i + 2 < url.size()) {
      out += char(std::strtol(url.substr(i + 1, 2).c_str(), nullptr, 16));
      i += 2;
    } else out += url[i];
  }
  return out;
}

int main() {
  networkBody() = &body;
  const std::string BASE = "https://www.cash.ch/_/api/graphql/prod?query=";
  const std::string QUOTE = "quoteList(listingKeys:\"123456789-246-333\"){quoteList{edges{node{...on Instrument{"
                            "lval iNetVperprV perfPercentage mCur mShortName}}}}}";
  const std::string CHART = "integration{solid{chart(listingKey:\"123456789-246-333\" frequency:\"1d\" "
                            "from:\"2020-01-01\" to:\"2100-01-01\" max:\"5\"){timeserie{prices{close}}}}}";

  // ---- the query --------------------------------------------------------
  Settings s = device();
  CHECK(decoded(buildCashUrl(s, KEY).c_str()) == BASE + "query{" + QUOTE + CHART + "}");
  Settings quoteOnly = s;
  quoteOnly.ticker.showChart = false;
  quoteOnly.ticker.changeOnRange = false;
  CHECK(decoded(buildCashUrl(quoteOnly, KEY).c_str()) == BASE + "query{" + QUOTE + "}");
  quoteOnly.ticker.changeOnRange = true;          // the range change needs the series
  quoteOnly.ticker.showChange = true;
  CHECK(decoded(buildCashUrl(quoteOnly, KEY).c_str()) == BASE + "query{" + QUOTE + CHART + "}");
  quoteOnly.ticker.points = 1;
  CHECK(decoded(buildCashUrl(quoteOnly, KEY).c_str()) == BASE + "query{" + QUOTE + "}");

  // ---- one request: price, change, currency, name, sparkline --------------
  stocksInit(s);
  unsigned reqs = httpRequests();
  serve(s, reply(quote("\"971.95\""), chart(FIVE)));
  CHECK(httpRequests() == reqs + 1);
  CHECK(d().valid && !d().error && near(d().price, 971.95f));
  CHECK(d().hasChange && near(d().change, 4.45f) && near(d().changePct, 0.46f));
  CHECK(!std::strcmp(d().currency, "$") && !std::strcmp(d().name, "Example AMC"));
  CHECK(!std::strcmp(d().rangeLabel, "5D"));
  CHECK(fiveKept());
  stocksService(s);                               // the pass is over: no second request
  CHECK(httpRequests() == reqs + 1);

  // ---- a missing chart is not fatal: the previous sparkline stays ---------
  const char* lost[] = {
    "\"integration\":null",
    "\"integration\":{\"solid\":null}",
    "\"integration\":{\"solid\":{\"chart\":{\"timeserie\":{\"prices\":[]}}}}",
    "\"integration\":{\"solid\":{\"chart\":{\"timeserie\":{\"prices\":[{\"close\":1.5}]}}}}",
  };
  for (const char* part : lost) {
    serve(s, reply(quote("\"980.10\""), part));
    CHECK(d().valid && !d().error && near(d().price, 980.10f));
    CHECK(fiveKept());
  }

  // The chart resolver failing turns the reply into HTTP 400, quote included.
  reqs = httpRequests();
  serve(s, "{\"errors\":[{\"message\":\"API responded with 400 code.\",\"path\":[\"integration\",\"solid\",\"chart\"]}],"
           "\"data\":{" + quote("\"981.00\"") + ",\"integration\":{\"solid\":null}}}", 400);
  CHECK(httpRequests() == reqs + 1 && !d().error && d().price == 981.0f && d().sparkCount == 4);

  // ---- an empty quote fails the fetch: one retry, then the error ----------
  for (const char* lval : {"\"\"", "null"}) {
    stocksInit(s);
    serve(s, reply(quote("\"971.95\""), chart(FIVE)));
    stocksService(s);                             // close the pass
    reqs = httpRequests();
    const std::string bad = reply(quote(lval), chart("[{\"close\":1},{\"close\":2}]"));
    serve(s, bad);
    CHECK(httpRequests() == reqs + 1 && !d().error);          // retry comes next
    body.pos = 0;
    stocksService(s);
    CHECK(httpRequests() == reqs + 2 && d().error);
    CHECK(near(d().price, 971.95f) && fiveKept());   // nothing applied
    stocksService(s);
    CHECK(httpRequests() == reqs + 2);
  }

  // A transient failure: the retry succeeds, chart included.
  stocksInit(s);
  reqs = httpRequests();
  serve(s, "", -1);
  CHECK(!d().valid && !d().error);
  httpStatus() = 200;
  body.bytes = reply(quote("\"971.95\""), chart(FIVE)); body.pos = 0;
  stocksService(s);
  CHECK(httpRequests() == reqs + 2 && d().valid && !d().error && d().sparkCount == 4);

  // An error status with no quote in the body still fails.
  stocksInit(s);
  serve(s, "<html>Forbidden</html>", 403);
  body.pos = 0;
  stocksService(s);
  CHECK(!d().valid && d().error);

  // ---- the TLS gate skips: no request, no retry ----------------------------
  stocksInit(s);
  tlsReady = false;
  reqs = httpRequests();
  serve(s, "");
  CHECK(httpRequests() == reqs && d().error && d().lowHeap);
  tlsReady = true;

  std::printf("%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
