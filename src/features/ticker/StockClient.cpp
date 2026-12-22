#include "StockClient.h"
#include "Platform.h"
#include "WaitingStream.h"
#include "TlsGate.h"
#include <ArduinoJson.h>
#include <algorithm>
#include <math.h>
#include <new>

// main.cpp: true when a mode with this MODE_* constant is compiled in.
extern bool appModeCompiled(uint8_t mode);
// main.cpp: true when at least one mode that is compiled in is ticked in the carousel.
extern bool appCarouselHasPage(const Settings& s);

// The price array (MAX_SYMBOLS x StockData, 2,752 B on the ESP8266) is on the
// heap only while the ticker is in use, as the radar's buffers are (#141, #204):
// an image with the ticker compiled in but switched off does not pay for it.
// It is taken by stocksInit() (boot and every settings save), given back there
// when the ticker is switched off, and taken again by the retry in
// TickerMode::service() when there was no room. Never on the fetch path: a fetch
// needs the heap for its TLS handshake. g_count is 0 whenever there is no block,
// and every reader is bounded by it.
static StockData* g_stocks = nullptr;
static uint8_t    g_count = 0;
static bool       g_noMemory = false;   // in use, but the block could not be taken

static bool     g_refreshing = false;
static uint8_t  g_fetchIdx = 0;

// The ticker is in use when it is the mode, or ticked in the carousel. A saved
// mode that is not compiled in counts too: main.cpp's activeMode() runs the
// first compiled mode, the ticker, for it. So does a carousel with no page
// ticked: carouselNext() then stays on the first page, the ticker, and
// activeMode() returns it.
static bool stocksWanted(const Settings& s) {
  if (s.mode == MODE_STOCKS) return true;
  if (s.mode == MODE_CAROUSEL) return s.carouselTicker || !appCarouselHasPage(s);
  return !appModeCompiled(s.mode);
}

// Takes the block when there is none. False when it does not fit.
static bool stocksTake() {
  if (!g_stocks) g_stocks = new (std::nothrow) StockData[MAX_SYMBOLS];
  return g_stocks != nullptr;
}

const char* stocksProblem() { return g_noMemory ? "ticker: no memory" : nullptr; }

// ---------------------------------------------------------------------------
void stocksInit(const Settings& s) {
  g_refreshing = false;
  g_noMemory = false;
  g_count = 0;
  if (!stocksWanted(s)) {
    delete[] g_stocks;
    g_stocks = nullptr;
    return;
  }
  if (!stocksTake()) { g_noMemory = true; return; }   // no room: the next service tick tries again
  g_count = s.ticker.symbolCount;
  for (uint8_t i = 0; i < g_count; i++) {
    g_stocks[i].clear();
    strlcpy(g_stocks[i].symbol, s.ticker.symbols[i].symbol, MAX_SYMBOL_LEN);
    g_stocks[i].source = s.ticker.symbols[i].source;
    g_stocks[i].qty  = s.ticker.symbols[i].qty;
    g_stocks[i].cost = s.ticker.symbols[i].cost;
    g_stocks[i].userNamed = (s.ticker.symbols[i].name[0] != 0);
    strlcpy(g_stocks[i].name,
            g_stocks[i].userNamed ? s.ticker.symbols[i].name : s.ticker.symbols[i].symbol,
            MAX_NAME_LEN);
    g_stocks[i].nextTryMs = millis();     // every symbol is due right away
  }
}

void stocksForceRefresh() {
  uint32_t now = millis();
  for (uint8_t i = 0; i < g_count; i++) {
    g_stocks[i].nextTryMs = now;
    g_stocks[i].fails = 0;                // a manual refresh starts the backoff over
  }
  g_refreshing = false;
}

uint8_t          stocksCount()        { return g_count; }
const StockData& stockAt(uint8_t i)   { return g_stocks[i]; }

uint32_t stockRetryInSec(uint8_t i) {
  if (i >= g_count) return 0;
  int32_t left = (int32_t)(g_stocks[i].nextTryMs - millis());
  return left > 0 ? (uint32_t)left / 1000UL : 0;
}

bool stocksAnyValid() {
  for (uint8_t i = 0; i < g_count; i++)
    if (g_stocks[i].valid) return true;
  return false;
}

bool stockDisplayChange(const StockData& d, const TickerSettings& t,
                        float& chg, float& pct, bool* onRange) {
  if (t.changeOnRange && d.sparkCount >= 1 && d.spark[0] > 0 && d.price > 0) {
    chg = d.price - d.spark[0];
    pct = chg / d.spark[0] * 100.0f;
    if (onRange) *onRange = true;
    return true;
  }
  if (onRange) *onRange = false;
  chg = d.change;
  pct = d.changePct;
  return d.hasChange;
}

// ---- URL helpers ----------------------------------------------------------
static String urlEncode(const char* src) {
  static const char* hex = "0123456789ABCDEF";
  String out;
  for (const char* p = src; *p; p++) {
    char c = *p;
    if (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += c;
    } else {
      out += '%';
      out += hex[(c >> 4) & 0xF];
      out += hex[c & 0xF];
    }
  }
  return out;
}

static String buildWebhookUrl(const Settings& s, const char* symbol) {
  String url = s.ticker.webhookUrl;
  char sep = (url.indexOf('?') >= 0) ? '&' : '?';
  url += sep;
  url += "symbol=" + urlEncode(symbol);
  url += "&range=" + urlEncode(s.ticker.range.c_str());
  url += "&points=" + String(s.ticker.points);
  return url;
}

// Map the chart timeframe to a sensible Yahoo candle interval (mirrors the
// reference n8n workflow so the sparkline has a useful number of points).
static const char* yahooInterval(const String& r) {
  // 15m, not 5m: a 24 h crypto day at 5m is 288 closes held in the JSON
  // document while the TLS client is still open; 96 is plenty for the
  // default 48-point sparkline. Stocks get 26 instead of 78 points.
  if (r == "1d")  return "15m";
  if (r == "5d")  return "30m";
  if (r == "1mo" || r == "3mo" || r == "6mo" || r == "ytd") return "1d";
  if (r == "1y"  || r == "2y")  return "1wk";
  if (r == "5y"  || r == "10y" || r == "max") return "1mo";
  return "1d";
}

static String buildYahooUrl(const Settings& s, const char* host, const char* symbol) {
  String range = s.ticker.range;
  range.toLowerCase();
  if (range.length() == 0) range = "1d";
  String url = F("https://");
  url += host;
  url += F(YAHOO_CHART_PATH);
  url += urlEncode(symbol);          // e.g. AAPL, NESN.SW, BTC-USD, EURUSD=X
  url += F("?range=");
  url += range;
  url += F("&interval=");
  url += yahooInterval(range);
  return url;
}

// Short, display-safe currency prefix. The built-in bitmap font has no glyphs
// for symbols like €, so non-USD currencies are shown as their ISO code.
static void yahooCurrency(const char* code, char* out, size_t n) {
  if (!code || !code[0]) { out[0] = 0; return; }
  if (!strcmp(code, "USD")) { strlcpy(out, "$", n); return; }
  snprintf(out, n, "%s ", code);     // "CHF 79.73", "EUR 1.08", ...
}

// ---- URL builders: cash.ch --------------------------------------------------
// cash.ch answers hand-written GraphQL sent as a plain GET ?query=... — no
// auth, no cookies, no required headers (see config.h). The symbol is the
// cash.ch listing key (valor-marketId-currencyId).

// Daily closes to request per chart timeframe. The server trims to the newest
// N (max=N) inside a fixed catch-all from/to window, so the device needs no
// clock; asking for more than cash.ch stores (~6 months) just returns it all.
static uint16_t cashRangeDays(const String& r) {
  if (r == "1d")  return 2;          // >=2 points so a line can be drawn
  if (r == "5d")  return 5;
  if (r == "1mo") return 22;
  if (r == "3mo") return 65;
  if (r == "6mo" || r == "ytd") return 130;
  if (r == "1y")  return 260;
  return 400;                        // 2y/5y/max: everything available
}

static String buildCashUrl(const String& query) {
  String url = F("https://" CASH_GQL_HOST CASH_GQL_PATH "?query=");
  url += urlEncode(query.c_str());
  return url;
}

static String buildCashQuoteUrl(const char* symbol) {
  String q = F("query{quoteList(listingKeys:\"");
  q += symbol;
  q += F("\"){quoteList{edges{node{...on Instrument{"
         "lval iNetVperprV perfPercentage mCur mShortName}}}}}}");
  return buildCashUrl(q);
}

static String buildCashChartUrl(const Settings& s, const char* symbol) {
  String q = F("query{integration{solid{chart(listingKey:\"");
  q += symbol;
  q += F("\" frequency:\"1d\" from:\"2020-01-01\" to:\"2100-01-01\" max:\"");
  q += String(cashRangeDays(s.ticker.range));
  q += F("\"){timeserie{prices{close}}}}}}");
  return buildCashUrl(q);
}

// ---- URL builder: GitHub static quotes ------------------------------------
// The per-symbol file published by the quotes workflow. Same JSON as a webhook.
static String buildGithubUrl(const char* symbol) {
  String url = F(GH_QUOTES_BASE);
  url += urlEncode(symbol);
  url += F(".json");
  return url;
}

// ---- parse: custom webhook contract ---------------------------------------
// Split out of parseWebhook (#144): built and done before the parse starts, so
// its frame is not on the loop stack under the TLS read.
__attribute__((noinline)) static void webhookFilter(JsonDocument& filter) {
  filter["symbol"] = true;
  filter["name"] = true;
  filter["price"] = true;
  filter["currency"] = true;
  filter["change"] = true;
  filter["changePct"] = true;
  filter["range"] = true;
  filter["ok"] = true;
  filter["spark"] = true;
}

// Runs after the parse has returned (#144).
__attribute__((noinline)) static bool webhookApply(const Settings& s, StockData& d,
                                                   const JsonDocument& doc) {
  if (doc["ok"].is<bool>() && doc["ok"].as<bool>() == false) return false;
  if (!doc["price"].is<float>() && !doc["price"].is<int>()) return false;

  float price = doc["price"].as<float>();
  if (isnan(price)) return false;
  d.price = price;

  if (!d.userNamed && doc["name"].is<const char*>())
    strlcpy(d.name, doc["name"].as<const char*>(), MAX_NAME_LEN);
  strlcpy(d.currency, doc["currency"] | "", sizeof(d.currency));

  const char* rng = doc["range"] | s.ticker.range.c_str();
  strlcpy(d.rangeLabel, rng, sizeof(d.rangeLabel));

  bool hasChg = doc["change"].is<float>() || doc["change"].is<int>();
  bool hasPct = doc["changePct"].is<float>() || doc["changePct"].is<int>();
  d.hasChange = hasChg || hasPct;
  if (hasChg) d.change = doc["change"].as<float>();
  if (hasPct) d.changePct = doc["changePct"].as<float>();
  if (d.hasChange) {
    if (!hasPct && hasChg) {               // derive % from absolute change
      float prev = price - d.change;
      d.changePct = (prev != 0) ? (d.change / prev * 100.0f) : 0;
    } else if (hasPct && !hasChg) {        // derive absolute change from %
      d.change = price * d.changePct / (100.0f + d.changePct);
    }
  }

  d.sparkCount = 0;
  if (doc["spark"].is<JsonArrayConst>()) {
    for (JsonVariantConst v : doc["spark"].as<JsonArrayConst>()) {
      if (!v.is<float>() && !v.is<int>()) continue;   // skip nulls, like the other parsers
      if (d.sparkCount >= MAX_SPARK_POINTS) break;
      d.spark[d.sparkCount++] = v.as<float>();
    }
  }

  d.valid = true;
  d.error = false;
  d.lastOkMs = millis();
  return true;
}

__attribute__((noinline)) static bool parseWebhook(const Settings& s, StockData& d, Stream& stream) {
  // Filter so unexpected/large fields don't blow up the heap.
  JsonDocument filter;
  webhookFilter(filter);
  JsonDocument doc;
  DeserializationError err = deserializeJson(
      doc, stream, DeserializationOption::Filter(filter));
  if (err) return false;
  return webhookApply(s, d, doc);
}

// ---- parse: Yahoo Finance chart payload -----------------------------------
// Split out of parseYahoo (#144): built and done before the parse starts, so
// its frame is not on the loop stack under the TLS read.
__attribute__((noinline)) static void yahooFilter(JsonDocument& filter) {
  JsonObject fmeta = filter["chart"]["result"][0]["meta"].to<JsonObject>();
  fmeta["regularMarketPrice"] = true;
  fmeta["chartPreviousClose"] = true;
  fmeta["previousClose"]      = true;
  fmeta["currency"]           = true;
  fmeta["shortName"]          = true;
  fmeta["longName"]           = true;
  filter["chart"]["result"][0]["indicators"]["quote"][0]["close"] = true;
}

// Runs after the parse has returned (#144).
__attribute__((noinline)) static bool yahooApply(const Settings& s, StockData& d,
                                                 const JsonDocument& doc) {
  JsonObjectConst res  = doc["chart"]["result"][0];
  JsonObjectConst meta = res["meta"];
  if (meta.isNull()) return false;                 // bad symbol => result null
  if (!meta["regularMarketPrice"].is<float>() &&
      !meta["regularMarketPrice"].is<int>()) return false;

  float price = meta["regularMarketPrice"].as<float>();
  if (isnan(price)) return false;
  d.price = price;

  yahooCurrency(meta["currency"] | "", d.currency, sizeof(d.currency));

  if (!d.userNamed) {
    const char* nm = meta["shortName"] | (meta["longName"] | (const char*)d.symbol);
    if (nm && nm[0]) strlcpy(d.name, nm, MAX_NAME_LEN);
  }

  // Change vs the previous close.
  float prev = NAN;
  if (meta["chartPreviousClose"].is<float>() || meta["chartPreviousClose"].is<int>())
    prev = meta["chartPreviousClose"].as<float>();
  else if (meta["previousClose"].is<float>() || meta["previousClose"].is<int>())
    prev = meta["previousClose"].as<float>();

  if (!isnan(prev) && prev != 0) {
    d.change = price - prev;
    d.changePct = d.change / prev * 100.0f;
    d.hasChange = true;
  } else {
    d.hasChange = false;
  }

  String rl = s.ticker.range;
  rl.toUpperCase();
  strlcpy(d.rangeLabel, rl.c_str(), sizeof(d.rangeLabel));

  // Sparkline from indicators.quote[0].close (oldest -> newest; may hold nulls).
  // Downsample on the fly to at most `points` evenly-spaced samples.
  d.sparkCount = 0;
  JsonArrayConst closes = res["indicators"]["quote"][0]["close"];
  uint16_t want = s.ticker.points;
  if (want > MAX_SPARK_POINTS) want = MAX_SPARK_POINTS;
  if (!closes.isNull() && want >= 2) {
    uint16_t valid = 0;
    for (JsonVariantConst v : closes) if (!v.isNull()) valid++;
    if (valid >= 2) {
      if (valid <= want) {
        for (JsonVariantConst v : closes) {
          if (v.isNull()) continue;
          if (d.sparkCount >= MAX_SPARK_POINTS) break;
          d.spark[d.sparkCount++] = v.as<float>();
        }
      } else {
        uint16_t i = 0, k = 0;
        float last = 0;
        for (JsonVariantConst v : closes) {
          if (v.isNull()) continue;
          last = v.as<float>();
          // k-th output maps to valid-index round(k*(valid-1)/(want-1)).
          uint16_t target =
              (uint16_t)(((uint32_t)k * (valid - 1) + (want - 1) / 2) / (want - 1));
          if (i == target && k < want) { d.spark[d.sparkCount++] = last; k++; }
          i++;
        }
        if (d.sparkCount > 0) d.spark[d.sparkCount - 1] = last;  // pin newest
      }
    }
  }

  d.valid = true;
  d.error = false;
  d.lastOkMs = millis();
  return true;
}

__attribute__((noinline)) static bool parseYahoo(const Settings& s, StockData& d, Stream& stream) {
  // Keep only the handful of fields we need; the full payload is large and the
  // `meta` object alone has many nested members we don't care about.
  JsonDocument filter;
  yahooFilter(filter);
  JsonDocument doc;
  DeserializationError err = deserializeJson(
      doc, stream, DeserializationOption::Filter(filter));
  if (err) return false;
  return yahooApply(s, d, doc);
}

// ---- parse: cash.ch quote ---------------------------------------------------
// {"data":{"quoteList":{"quoteList":{"edges":[{"node":{"lval":"1086.51",
//  "iNetVperprV":"7.36","perfPercentage":"0.68","mCur":"USD",...}}]}}}}
// Numeric fields arrive as JSON *strings*, so read them as text and atof().
// Split out of parseCashQuote (#144): built and done before the parse starts, so
// its frame is not on the loop stack under the TLS read.
__attribute__((noinline)) static void cashQuoteFilter(JsonDocument& filter) {
  JsonObject node =
      filter["data"]["quoteList"]["quoteList"]["edges"][0]["node"].to<JsonObject>();
  node["lval"]           = true;   // last value (price)
  node["iNetVperprV"]    = true;   // absolute day change
  node["perfPercentage"] = true;   // day change in %
  node["mCur"]           = true;
  node["mShortName"]     = true;
}

// Runs after the parse has returned (#144).
__attribute__((noinline)) static bool cashQuoteApply(const Settings& s, StockData& d,
                                                     const JsonDocument& doc) {
  JsonObjectConst n = doc["data"]["quoteList"]["quoteList"]["edges"][0]["node"];
  const char* lval = n["lval"] | "";       // empty => unknown key / no fix yet
  if (!lval[0]) return false;
  float price = atof(lval);
  if (isnan(price) || price <= 0) return false;
  d.price = price;

  yahooCurrency(n["mCur"] | "", d.currency, sizeof(d.currency));

  if (!d.userNamed) {
    const char* nm = n["mShortName"] | (const char*)d.symbol;
    if (nm && nm[0]) strlcpy(d.name, nm, MAX_NAME_LEN);
  }

  const char* chg = n["iNetVperprV"]    | "";
  const char* pct = n["perfPercentage"] | "";
  d.hasChange = chg[0] || pct[0];
  if (d.hasChange) {
    d.change    = atof(chg);
    d.changePct = pct[0] ? atof(pct) : 0;
    if (!pct[0]) {                          // derive % from the absolute change
      float prev = price - d.change;
      d.changePct = (prev != 0) ? (d.change / prev * 100.0f) : 0;
    }
  }

  String rl = s.ticker.range;
  rl.toUpperCase();
  strlcpy(d.rangeLabel, rl.c_str(), sizeof(d.rangeLabel));

  d.valid = true;
  d.error = false;
  d.lastOkMs = millis();
  return true;
}

__attribute__((noinline)) static bool parseCashQuote(const Settings& s, StockData& d, Stream& stream) {
  JsonDocument filter;
  cashQuoteFilter(filter);
  JsonDocument doc;
  DeserializationError err = deserializeJson(
      doc, stream, DeserializationOption::Filter(filter));
  if (err) return false;
  return cashQuoteApply(s, d, doc);
}

// ---- parse: cash.ch daily-close series --------------------------------------
// {"data":{"integration":{"solid":{"chart":{"timeserie":{"prices":
//  [{"close":998.45},...]}}}}}} — closes are real JSON numbers here (unlike
// the quote), oldest -> newest. Downsampling mirrors the Yahoo parser.
// Split out of parseCashChart (#144): built and done before the parse starts, so
// its frame is not on the loop stack under the TLS read.
__attribute__((noinline)) static void cashChartFilter(JsonDocument& filter) {
  filter["data"]["integration"]["solid"]["chart"]["timeserie"]["prices"][0]["close"] = true;
}

// Runs after the parse has returned (#144).
__attribute__((noinline)) static bool cashChartApply(const Settings& s, StockData& d,
                                                     const JsonDocument& doc) {
  JsonArrayConst prices =
      doc["data"]["integration"]["solid"]["chart"]["timeserie"]["prices"];
  if (prices.isNull()) return false;         // unknown key / empty series

  uint16_t want = s.ticker.points;
  if (want > MAX_SPARK_POINTS) want = MAX_SPARK_POINTS;
  if (want < 2) return true;                 // chart not wanted; keep quote data

  uint16_t valid = 0;
  for (JsonObjectConst p : prices)
    if (p["close"].is<float>() || p["close"].is<int>()) valid++;
  if (valid < 2) return false;               // keep the previous sparkline

  d.sparkCount = 0;
  if (valid <= want) {
    for (JsonObjectConst p : prices) {
      if (!p["close"].is<float>() && !p["close"].is<int>()) continue;
      if (d.sparkCount >= MAX_SPARK_POINTS) break;
      d.spark[d.sparkCount++] = p["close"].as<float>();
    }
  } else {
    uint16_t i = 0, k = 0;
    float last = 0;
    for (JsonObjectConst p : prices) {
      if (!p["close"].is<float>() && !p["close"].is<int>()) continue;
      last = p["close"].as<float>();
      // k-th output maps to valid-index round(k*(valid-1)/(want-1)).
      uint16_t target =
          (uint16_t)(((uint32_t)k * (valid - 1) + (want - 1) / 2) / (want - 1));
      if (i == target && k < want) { d.spark[d.sparkCount++] = last; k++; }
      i++;
    }
    if (d.sparkCount > 0) d.spark[d.sparkCount - 1] = last;  // pin newest
  }
  return true;
}

__attribute__((noinline)) static bool parseCashChart(const Settings& s, StockData& d, Stream& stream) {
  JsonDocument filter;
  cashChartFilter(filter);
  JsonDocument doc;
  DeserializationError err = deserializeJson(
      doc, stream, DeserializationOption::Filter(filter));
  if (err) return false;
  return cashChartApply(s, d, doc);
}

// ---- one HTTP(S) GET + parse ----------------------------------------------
enum ParseKind : uint8_t { PARSE_WEBHOOK, PARSE_YAHOO, PARSE_CASH_QUOTE, PARSE_CASH_CHART, PARSE_GITHUB };

// cash.ch and Yahoo negotiate ECDHE (Yahoo refuses every static-RSA suite
// since December 2026, #239), and only the first handshake pays for it: the
// session resumes the rest (cash.ch for ~23 h).
static TlsSession g_cashSession;
// An ECDHE handshake needs this much in one block, on top of the TLS gate
// (cash.ch's check from before the gate, kept).
static const uint32_t ECDHE_LARGEST_BLOCK = 16000;
// Yahoo keeps the session ID of the last handshake: later fetches resume
// instead of repeating the key exchange.
static TlsSession g_yahooSession;

// Yahoo's receive buffer. Yahoo honours TLS max_fragment_length with ECDHE,
// so 512 B is enough (1.5 KB less heap per handshake than
// 2048). Probed like OtaUpdate.cpp's probeMfln(): a host that does not accept
// 512 gets the old 2048. The ESP32 ignores the size.
//  - A no is asked again up to three times in a row, since a probe also fails
//    on a dropped connection; after that once an hour, so an outage does not
//    leave Yahoo at 2048 (1.5 KB more for the gate) for the rest of the boot.
//  - A yes holds until a fetch at 512 fails (yahooMflnFailed()): servers do
//    stop offering MFLN (#140), and the next fetch then probes again.
#if defined(SMALLTV_FAMILY_ESP8266)
static const uint32_t YAHOO_REPROBE_MS = 60UL * 60UL * 1000UL;
static bool     g_yahooMfln = false;
static uint8_t  g_yahooProbes = 0;     // failed probes in a row, up to 3
static uint32_t g_yahooProbeMs = 0;    // millis() of the last probe

static bool yahooMayProbe() {
  if (g_yahooMfln) return false;
  return g_yahooProbes < 3 || (uint32_t)(millis() - g_yahooProbeMs) >= YAHOO_REPROBE_MS;
}
#endif

// The buffer to check the heap for before the probe, without touching the
// network: 512 while a probe is due or MFLN is known. The probe only gives
// the same or 2048, which is checked again then.
static uint16_t yahooRxGuess() {
#if defined(SMALLTV_FAMILY_ESP8266)
  return (g_yahooMfln || yahooMayProbe()) ? 512 : 2048;
#else
  return 2048;
#endif
}

static uint8_t abortClosingTls();
#if defined(SMALLTV_FAMILY_ESP8266)
static uint8_t g_yprobeAborted = 0;   // #254 diag: pcbs a failed probe left
#endif
static uint16_t yahooRxBuf() {
#if defined(SMALLTV_FAMILY_ESP8266)
  if (yahooMayProbe()) {
    g_yahooProbeMs = millis();
    g_yahooMfln = BearSSL::WiFiClientSecure::probeMaxFragmentLength(YAHOO_CHART_HOST1, 443, 512);
    if (!g_yahooMfln) g_yprobeAborted = abortClosingTls();   // a probe to a dead path closes the same way
    if (g_yahooMfln)             g_yahooProbes = 0;
    else if (g_yahooProbes < 3)  g_yahooProbes++;
  }
  return g_yahooMfln ? 512 : 2048;
#else
  return 2048;
#endif
}

#if defined(SMALLTV_FAMILY_ESP8266)
// A fetch at 512 B failed. The session goes too: a resumed handshake fits in
// 512 B records even when the server no longer limits the reply's.
static void yahooMflnFailed() {
  g_yahooMfln = false;
  g_yahooProbes = 0;
  g_yahooSession = TlsSession();
}
// Failed connects in a row at 512 B (#254). A connect that times out (no
// answer to the TCP SYN, or to the ClientHello on a path that blocks TLS)
// says nothing about MFLN, but the core reports both with the code of any
// failed connect; reset on the first, the probe went to the same dead
// address and the next fetches asked the gate for 2,048 B. So only the third
// in a row counts as an MFLN failure.
static uint8_t g_yahooConnFails = 0;
#endif

// A TLS connect that times out after TCP connected (a path that drops the
// ClientHello) is closed by the core with tcp_close(): lwIP keeps the pcb,
// the unacked ClientHello and the FIN, about 1 KB, and retransmits them 12
// times with backoff, about 38 minutes (#254). Abort every closing pcb to
// port 443 instead: right after a failed fetch the only such pcbs are the
// ones it left. NONOS: lwIP runs in this context, so walking the list is safe.
#if defined(SMALLTV_FAMILY_ESP8266) && defined(__has_include)
#if __has_include(<lwip/priv/tcp_priv.h>)
#include <lwip/tcp.h>
#include <lwip/priv/tcp_priv.h>
#define HAVE_LWIP_PCBS 1
#endif
#endif
static uint8_t abortClosingTls() {
  uint8_t n = 0;
#if defined(HAVE_LWIP_PCBS)
  for (bool again = true; again && n < 16; ) {
    again = false;
    for (struct tcp_pcb* p = tcp_active_pcbs; p; p = p->next) {
      if (p->remote_port == 443 && TCP_STATE_IS_CLOSING(p->state)) {
        tcp_abort(p);          // unlinks p: start the walk again
        n++;
        again = true;
        break;
      }
    }
  }
#endif
  return n;
}

// ---- #254 diagnostics (diag build only) ------------------------------------
#if defined(SMALLTV_FAMILY_ESP8266)
static YahooDiag g_ydiag[YAHOO_DIAG_N];
static uint8_t   g_ydiagNext = 0;
static YahooDiag g_ycur;
static inline uint16_t heap16(uint32_t v) { return v > 0xFFFF ? 0xFFFF : (uint16_t)v; }
const YahooDiag* yahooDiagEntries(uint8_t& next) { next = g_ydiagNext; return g_ydiag; }
static HeapSample g_hdiag[HEAP_DIAG_N];
static uint8_t    g_hdiagNext = 0;
static uint32_t   g_hdiagMs = 0;
const HeapSample* heapDiagSamples(uint8_t& next) { next = g_hdiagNext; return g_hdiag; }
void heapDiagTick() {
  if (g_hdiagMs && (uint32_t)(millis() - g_hdiagMs) < 10000) return;
  g_hdiagMs = millis();
  g_hdiag[g_hdiagNext] = { millis() / 1000, heap16(ESP.getFreeHeap()), heap16(platformMaxFreeBlock()) };
  g_hdiagNext = (g_hdiagNext + 1) % HEAP_DIAG_N;
}
#else
void heapDiagTick() {}
#endif

static bool fetchUrlImpl(const Settings& s, const String& url, ParseKind kind, StockData& d) {
  bool https = url.startsWith("https://");
  bool cash = (kind == PARSE_CASH_QUOTE || kind == PARSE_CASH_CHART);
  d.lowHeap = false;

  std::unique_ptr<NetClient> client;
  uint16_t rx = 0;
  if (https) {
    // Per-source TLS shaping (ESP8266; the ESP32 ignores the hints):
    //  - cash.ch and Yahoo: must do ECDHE (#239 for Yahoo). Keep it cheap: 512 B
    //    buffers where the host honours MFLN, and session resumption. The full
    //    cipher list (default) is left on. cash.ch's fetch needs a 16 KB block.
    //  - GitHub / webhook: forced to the cheap static-RSA suites, so those
    //    handshakes stay as light as the old BASIC build.
    // Every source passes the TLS gate first: total heap and largest block,
    // with room left for the Wi-Fi SDK (TlsGate.h). Short: skipped like any
    // failed fetch, retried on the backoff, and shown as "not enough memory
    // for HTTPS" rather than a fetch error.
    if (cash) {
      // The ECDHE math also needs a large CONTIGUOUS block, so a fragmented
      // heap skips the fetch instead of crashing inside the handshake.
      rx = 512;
      if (!tlsHeapReady(rx, ECDHE_LARGEST_BLOCK)) { d.lowHeap = true; return false; }
      client.reset(platformMakeSecureClient(rx, &g_cashSession, 512, /*cheapCiphers=*/false));
    } else {
      // raw.githubusercontent.com sends a ~4 KB cert record and won't negotiate
      // MFLN, so it needs a bigger receive buffer than Yahoo's small records.
      rx = (kind == PARSE_GITHUB) ? GH_QUOTES_RXBUF
         : (kind == PARSE_YAHOO)  ? yahooRxGuess() : 2048;
      const bool yahoo = (kind == PARSE_YAHOO);
      // Yahoo's ECDHE handshake (an ECDSA certificate) is asked for the usual
      // TLS block, not cash.ch's 16 KB: the standard image with a theme keeps
      // about 13.8 KB at most, so 16 KB skipped every Yahoo fetch (#239).
      const uint32_t block = TLS_LARGEST_BLOCK;
      if (!tlsHeapReady(rx, block)) { d.lowHeap = true; return false; }
      if (yahoo) {
        // The MFLN probe opens a connection of its own, so it runs only once
        // the gate has passed; a no means 2048, checked again.
#if defined(SMALLTV_FAMILY_ESP8266)
        const bool willProbe = yahooMayProbe();
#endif
        const uint16_t probed = yahooRxBuf();
#if defined(SMALLTV_FAMILY_ESP8266)
        if (willProbe) g_ycur.flags |= 2;
        g_ycur.freeProbe = heap16(ESP.getFreeHeap());
#endif
        if (probed > rx && !tlsHeapReady(probed, block)) { d.lowHeap = true; return false; }
        rx = probed;
      }
      client.reset(platformMakeSecureClient(rx, yahoo ? &g_yahooSession : nullptr,
                                            512, /*cheapCiphers=*/!yahoo));
    }
  } else {
    client.reset(new WiFiClient());
  }

  HTTPClient http;
  http.setTimeout(s.httpTimeout);
  http.setReuse(false);
  // HTTP/1.0 so the server can't reply with chunked framing: the parsers read
  // the raw stream via getStream(), which neither core de-chunks. Yahoo chunks
  // its HTTP/1.1 responses, which broke Yahoo tickers on the ESP32 targets.
  http.useHTTP10(true);
  if (!http.begin(*client, url)) return false;
  http.addHeader("Accept", "application/json");
  if (kind == PARSE_YAHOO) {
    http.setUserAgent(F(YAHOO_USER_AGENT));   // empty UA => HTTP 429 from Yahoo
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  } else if (kind == PARSE_GITHUB) {
    http.setUserAgent(F(FW_NAME));            // GitHub rejects an empty UA
  } else if (kind != PARSE_WEBHOOK) {
    http.setUserAgent(F(CASH_USER_AGENT));    // cash.ch requires none; sent to be identifiable
  }

  const uint32_t getStart = millis();
  int code = http.GET();
#if defined(SMALLTV_FAMILY_ESP8266)
  if (kind == PARSE_YAHOO) {
    g_ycur.code = (int16_t)code;
    g_ycur.rx = rx;
    g_ycur.getMs = (uint16_t)std::min<uint32_t>(millis() - getStart, 0xFFFF);
    g_ycur.freeGet = heap16(ESP.getFreeHeap());
  }
#endif
  if (code != HTTP_CODE_OK) {
#if defined(SMALLTV_FAMILY_ESP8266)
    // A transport error at 512 B records (a read that hit a record too large
    // for the buffer: -4, -5, -11 as in #140): Yahoo may have stopped offering
    // MFLN. Costs at most one extra probe after a failure. A failed connect
    // (-1) counts only on the third in a row (#254).
    if (kind == PARSE_YAHOO && rx == 512 && code < 0 &&
        (code != HTTPC_ERROR_CONNECTION_FAILED || ++g_yahooConnFails >= 3)) {
      g_yahooConnFails = 0;
      g_ycur.flags |= 8;
      yahooMflnFailed();
    }
#endif
    http.end();
    return false;
  }

  // The parsers are noinline (#144): inlined, their JSON documents and filters
  // sat in this frame during the TLS connect above, the deepest path on the
  // loop stack. Called from here, they take that stack only after the
  // connect has returned.
#if defined(SMALLTV_FAMILY_ESP8266)
  if (kind == PARSE_YAHOO) g_yahooConnFails = 0;
#endif
  bool ok;
  WaitingStream body(http.getStream(), s.httpTimeout);   // see WaitingStream.h
  switch (kind) {
    case PARSE_YAHOO:      ok = parseYahoo(s, d, body);     break;
    case PARSE_CASH_QUOTE: ok = parseCashQuote(s, d, body); break;
    case PARSE_CASH_CHART: ok = parseCashChart(s, d, body); break;
    default:               ok = parseWebhook(s, d, body);   break;  // webhook + github: same JSON
  }
  http.end();
  return ok;
}

// Yahoo fetches are recorded for #254: heap before the gate, after the MFLN
// probe, after GET() and after the client is gone, the code, the address DNS
// gave and the time GET() took.
static bool fetchUrl(const Settings& s, const String& url, ParseKind kind, StockData& d) {
#if defined(SMALLTV_FAMILY_ESP8266)
  if (kind != PARSE_YAHOO) {
    // After fetchUrlImpl() returns its client is destroyed, so a failed TLS
    // connect has reached tcp_close() and its pcb is closing: abort it now.
    const bool ok = fetchUrlImpl(s, url, kind, d);
    if (!ok && !d.lowHeap) abortClosingTls();
    return ok;
  }
  g_ycur = YahooDiag();
  g_ycur.up = millis() / 1000;
  g_ycur.free0 = heap16(ESP.getFreeHeap());
  g_ycur.blk0 = heap16(platformMaxFreeBlock());
  if (url.indexOf(F(YAHOO_CHART_HOST2)) >= 0) g_ycur.flags |= 16;
  const uint32_t t0 = millis();
  const bool ok = fetchUrlImpl(s, url, kind, d);
  if (!ok && !d.lowHeap) g_ycur.aborted = abortClosingTls();
  g_ycur.aborted += g_yprobeAborted;
  g_yprobeAborted = 0;
  g_ycur.ms = (uint16_t)std::min<uint32_t>(millis() - t0, 0xFFFF);
  g_ycur.freeEnd = heap16(ESP.getFreeHeap());
  g_ycur.blkEnd = heap16(platformMaxFreeBlock());
  if (g_yahooMfln) g_ycur.flags |= 1;
  if (d.lowHeap) g_ycur.flags |= 4;
  if (ok) g_ycur.flags |= 32;
  g_ycur.connFails = g_yahooConnFails;
  // The address DNS gives now for the host just used (cached by lwIP).
  IPAddress ip;
  if ((g_ycur.code || (g_ycur.flags & 2)) &&
      WiFi.hostByName((g_ycur.flags & 16) ? YAHOO_CHART_HOST2 : YAHOO_CHART_HOST1, ip, 2000))
    g_ycur.ip = (uint32_t)ip;
  g_ydiag[g_ydiagNext] = g_ycur;
  g_ydiagNext = (g_ydiagNext + 1) % YAHOO_DIAG_N;
  return ok;
#else
  return fetchUrlImpl(s, url, kind, d);
#endif
}

// ---- fetch one symbol, one network request per call -----------------------
// A symbol may need several requests (Yahoo mirror retry; cash.ch quote, its
// retry, then the chart). Each is a separate step so only ONE TLS handshake
// runs per service() call: a full-BearSSL ECDHE handshake takes ~1 s on the
// ESP8266, and chaining two or three in one loop() iteration starved the web
// server and tripped the watchdog. g_fetchPhase tracks the step for g_fetchIdx.
static uint8_t g_fetchPhase = 0;

// Returns true when this symbol is finished (caller advances to the next).
static bool stepSymbol(const Settings& s, StockData& d) {
  if (d.source == SRC_YAHOO) {
    if (g_fetchPhase == 0) {
      if (fetchUrl(s, buildYahooUrl(s, YAHOO_CHART_HOST1, d.symbol), PARSE_YAHOO, d)) return true;
      // Skipped by the TLS gate: the mirror would only run the gate and the
      // theme release again a tick later. One check per cycle; the backoff
      // tries again.
      if (d.lowHeap) { d.error = true; return true; }
      g_fetchPhase = 1;                 // transient drop: retry the mirror next tick
      return false;
    }
    if (!fetchUrl(s, buildYahooUrl(s, YAHOO_CHART_HOST2, d.symbol), PARSE_YAHOO, d)) d.error = true;
    return true;
  }

  if (d.source == SRC_CASH) {
    if (g_fetchPhase == 0) {            // quote: price + day change (~200 B)
      if (fetchUrl(s, buildCashQuoteUrl(d.symbol), PARSE_CASH_QUOTE, d)) { g_fetchPhase = 2; return false; }
      if (d.lowHeap) { d.error = true; return true; }   // gate skip: as for Yahoo above
      g_fetchPhase = 1;                 // retry the quote next tick
      return false;
    }
    if (g_fetchPhase == 1) {
      if (!fetchUrl(s, buildCashQuoteUrl(d.symbol), PARSE_CASH_QUOTE, d)) { d.error = true; return true; }
      g_fetchPhase = 2;
      return false;
    }
    // phase 2: sparkline series; its failure is non-fatal (stale chart beats
    // none). Also fetched with the chart hidden when the range-based change
    // needs the series' first point — but not when nothing on the device
    // would show it (cash TLS requests are expensive on the ESP8266).
    if ((s.ticker.showChart || (s.ticker.changeOnRange && s.ticker.showChange)) &&
        s.ticker.points >= 2)
      fetchUrl(s, buildCashChartUrl(s, d.symbol), PARSE_CASH_CHART, d);
    return true;
  }

  if (d.source == SRC_GHUB) {           // static per-symbol JSON from the repo
    if (!fetchUrl(s, buildGithubUrl(d.symbol), PARSE_GITHUB, d)) d.error = true;
    return true;
  }

  if (s.ticker.webhookUrl.length() < 8) { d.error = true; return true; }
  if (!fetchUrl(s, buildWebhookUrl(s, d.symbol), PARSE_WEBHOOK, d)) d.error = true;
  return true;
}

// How long until this symbol is fetched again. A good fetch waits the poll
// interval; a failed one comes back on a short, doubling backoff (typically a
// cash fetch skipped because the heap was momentarily too fragmented for TLS,
// which recovers within seconds). The backoff is capped at the poll interval so
// a genuinely dead symbol settles into the normal cadence and keeps retrying
// there — it is never given up on.
static uint32_t symbolPeriodMs(const Settings& s, const StockData& d) {
  uint32_t poll = (uint32_t)s.ticker.pollSec * 1000UL;
  if (!d.error || d.fails > TICKER_RETRY_MAX) return poll;   // ladder spent -> normal cadence
  uint32_t back = (uint32_t)TICKER_RETRY_SEC * 1000UL;
  for (uint8_t i = 1; i < d.fails; i++) back <<= 1;          // 12 s, 24, 48, 96
  return back < poll ? back : poll;                          // never slower than a good fetch
}

// True once the symbol's own due time has passed (millis()-safe subtraction).
static bool symbolDue(const StockData& d) {
  return (int32_t)(millis() - d.nextTryMs) >= 0;
}

// ---------------------------------------------------------------------------
void stocksService(const Settings& s) {
  if (g_count == 0) return;

  // A pass starts as soon as ANY symbol is due, and visits only the symbols
  // that are due. A failing ticker on its 12 s backoff therefore no longer
  // drags the healthy ones through an extra TLS handshake each time round.
  if (!g_refreshing) {
    uint8_t first = g_count;
    for (uint8_t i = 0; i < g_count; i++)
      if (symbolDue(g_stocks[i])) { first = i; break; }
    if (first >= g_count) return;
    g_refreshing = true;
    g_fetchIdx = first;
    g_fetchPhase = 0;
  }

  while (g_fetchIdx < g_count && !symbolDue(g_stocks[g_fetchIdx])) g_fetchIdx++;

  // One network request per call so net/web/display keep getting serviced
  // between the (slow, on the ESP8266) TLS handshakes.
  if (g_fetchIdx < g_count) {
    StockData& d = g_stocks[g_fetchIdx];
    if (stepSymbol(s, d)) {          // symbol finished -> schedule it, move on
      if (d.error) { if (d.fails < 250) d.fails++; }
      else         { d.fails = 0; }
      d.nextTryMs = millis() + symbolPeriodMs(s, d);
      g_fetchIdx++;
      g_fetchPhase = 0;
    }
    return;
  }

  g_refreshing = false;
}
