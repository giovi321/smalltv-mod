// The ticker's price block (g_stocks, 8 x StockData = 2,752 B on the ESP8266) is
// taken from the heap only while the ticker is in use (issue #204, after #141
// did the same for the radar, MQTT and usage buffers).
//
// StockClient.cpp and TickerMode.cpp are the firmware's own code, compiled
// here. What is made up is what they stand on: the clock (g_millis), the heap
// (operator new[] counts the one block of 2,752 B and can refuse it), the
// network (a body the test sets), the TLS gate (tlsReady), the screen (a list of
// the messages and texts drawn) and the app's hook that says which modes are
// compiled in (main.cpp: appModeCompiled). The test is 32-bit so sizeof(StockData)
// is the device's.
//
// What it checks, one block per rule of the issue:
//   A  taken in stocksInit() when the ticker is in use (mode, or ticked in the
//      carousel), not otherwise; the static symbol is one pointer
//   B  a save that switches the ticker off gives it back, on again takes it
//      again, a save that keeps it on keeps the same block
//   C  no room: the status says "ticker: no memory" (screen and /api/status),
//      nothing reads a null block, the next service tick tries again
//   D  the fetch path never takes it
//   E  a saved mode that is not compiled in falls back to the ticker
//      (main.cpp: activeMode) and then counts as the ticker in use
//
// Build: see run.sh.
#include "features/ticker/StockClient.cpp"
#include "features/ticker/TickerMode.cpp"
#include "StatusJson.h"
#include <LittleFS.h>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include <vector>

static_assert(sizeof(void*) == 4, "the test is 32-bit: sizeof(StockData) is the device's");

static int failures = 0, checks = 0;
#define CHECK(cond) do { ++checks; if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

// ---- what the firmware code stands on --------------------------------------

uint32_t g_millis = 1000;
WiFiClass WiFi;
MDNSClass MDNS;
UpdateClass Update;
EspClass ESP;
FSClass LittleFS;

// The heap: the block of the price array is the one allocation of kBlock bytes.
static const size_t kBlock = sizeof(StockData) * MAX_SYMBOLS;
static bool     failBlock = false;     // the heap has no room for the block
static unsigned blockTries = 0;        // allocation attempts of kBlock bytes
static unsigned blockAllocs = 0;       // ... that were given
static unsigned blockFrees = 0;        // blocks given back
static void*    liveBlock = nullptr;   // the block held now
static void* takeBlock(size_t n, bool nothrow) {
  if (n == kBlock) {
    ++blockTries;
    if (failBlock) {
      if (nothrow) return nullptr;
      std::abort();   // a throwing new[] on a full heap resets the device
    }
  }
  void* p = std::malloc(n ? n : 1);
  if (p && n == kBlock) { ++blockAllocs; liveBlock = p; }
  return p;
}
static void giveBlock(void* p) {
  if (p && p == liveBlock) { ++blockFrees; liveBlock = nullptr; }
  std::free(p);
}
void* operator new[](size_t n) { void* p = takeBlock(n, false); if (!p) throw std::bad_alloc(); return p; }
void* operator new[](size_t n, const std::nothrow_t&) noexcept { return takeBlock(n, true); }
void  operator delete[](void* p) noexcept { giveBlock(p); }
void  operator delete[](void* p, size_t) noexcept { giveBlock(p); }

// The TLS gate: ready unless the test says the heap is short.
static bool tlsReady = true;
bool tlsHeapReady(uint32_t, uint32_t) { return tlsReady; }
static TlsGateStats gateStats;
const TlsGateStats& tlsGateStats() { return gateStats; }

// The screen.
static Arduino_GFX g_gfx;
uint16_t gfxTint(uint16_t rgb565) { return rgb565; }
Arduino_GFX* gfxDev() { return &g_gfx; }
struct Message { std::string title, text; };
static std::vector<Message> messages;       // every gfxMessage(), oldest first
static std::vector<std::string> drawn;      // every gfxDrawCentered() text
void gfxMessage(const char* title, const char* msg, uint16_t) { messages.push_back({title, msg}); }
void gfxDrawCentered(const char* s, int, uint8_t, uint16_t) { drawn.push_back(s); }
int gfxTextW(const char* s, uint8_t size) { return int(std::strlen(s)) * 6 * size; }
uint8_t gfxFitSize(const char*, int, uint8_t maxSize) { return maxSize; }
String netIP() { return String("198.51.100.7"); }
static void clearScreen() { messages.clear(); drawn.clear(); g_gfx = Arduino_GFX{}; }
static bool drew(const char* text) {
  for (const std::string& s : drawn) if (s == text) return true;
  return false;
}
static bool saidNoMemory() {
  for (const Message& m : messages)
    if (m.text.find("ticker: no memory") != std::string::npos) return true;
  return false;
}
static bool saidNoTickers() {
  for (const Message& m : messages) if (m.title == "No tickers") return true;
  return false;
}

// The app's hook (main.cpp): which mode constants have a mode compiled in.
// Like the real one, the carousel is not one of them (it is no entry of kModes).
static unsigned compiledModes = 0;
static void compiled(std::initializer_list<unsigned> modes) { compiledModes = 0; for (unsigned m : modes) compiledModes |= 1u << m; }
bool appModeCompiled(uint8_t mode) { return (compiledModes >> mode) & 1u; }

// The app's second hook (main.cpp: appCarouselHasPage): true when at least one
// compiled-in mode is ticked in the carousel. Like Carousel.h's carouselHas(), it
// reads the settings flag of each mode that is in the list.
bool appCarouselHasPage(const Settings& s) {
  struct Page { uint8_t mode; bool ticked; };
  const Page pages[] = {
    {MODE_STOCKS, s.carouselTicker}, {MODE_USAGE, s.carouselUsage}, {MODE_RADAR, s.carouselRadar},
    {MODE_RAIN, s.carouselRain},     {MODE_HA, s.carouselHa},       {MODE_THEME, s.carouselTheme},
  };
  for (const Page& p : pages)
    if (appModeCompiled(p.mode) && p.ticked) return true;
  return false;
}

// The network: the body of the one reply.
struct Body : Stream {
  std::string bytes; size_t pos = 0;
  int read() override { return pos < bytes.size() ? (unsigned char)bytes[pos++] : -1; }
  int peek() override { return pos < bytes.size() ? (unsigned char)bytes[pos] : -1; }
  int available() override { return int(bytes.size() - pos); }
};

// ---- settings --------------------------------------------------------------

// A device with `n` webhook tickers (made-up names; the URL is a documentation host).
static Settings device(uint8_t mode, bool carouselTicker = true, uint8_t n = 3) {
  Settings s;
  s.setDefaults();
  s.mode = mode;
  s.carouselTicker = carouselTicker;
  s.ticker.webhookUrl = "https://quotes.example.com/q";
  s.ticker.symbolCount = n;
  for (uint8_t i = 0; i < n; i++) {
    std::snprintf(s.ticker.symbols[i].symbol, MAX_SYMBOL_LEN, "SYM-%u", i);
    s.ticker.symbols[i].name[0] = 0;
    s.ticker.symbols[i].source = SRC_WEBHOOK;
    s.ticker.symbols[i].qty = s.ticker.symbols[i].cost = 0;
  }
  return s;
}

// The price block, as the one pointer the client holds.
static const void* blockPtr() { return g_stocks; }

static void fresh() {
  failBlock = false; tlsReady = true;
  compiled({MODE_STOCKS, MODE_USAGE, MODE_RADAR, MODE_RAIN, MODE_HA, MODE_THEME});
  stocksInit(device(MODE_THEME));              // the ticker not in use: the last test's block goes back
  blockTries = blockAllocs = blockFrees = 0;
  compiled({MODE_STOCKS, MODE_USAGE, MODE_RADAR, MODE_RAIN, MODE_HA, MODE_THEME});
  clearScreen();
}

// What GET /api/status says about the ticker (WebPortal.cpp sets tickerError
// from stocksProblem(); the wiring test checks that line).
static std::string statusText() {
  struct Out : smalltv::Sink {
    std::string text;
    bool write(const char* data, size_t n) override { text.append(data, n); return true; }
  } sink;
  smalltv::PieceWriter<128> out(sink);
  smalltv::StatusData d;
  const char* problem = stocksProblem();
  d.tickerError = problem ? problem : "";
  smalltv::writeStatusHead(out, d);
  out.flush();
  return sink.text;
}

// Counts for the report: the checks of each block.
static int blockStart = 0;
static void block(const char* name) {
  if (blockStart) std::printf("  %d checks\n", checks - blockStart);
  blockStart = checks;
  std::printf("%s\n", name);
}

int main() {
  static Body body;
  networkBody() = &body;

  block("Dashboard: opt-in, settings round trip and six-row pages");
  {
    fresh();
    Settings s = device(MODE_STOCKS, true, 8);
    CHECK(!s.ticker.dashboard);
    JsonDocument doc;
    s.ticker.dashboard = true;
    s.ticker.toJson(doc.to<JsonObject>());
    TickerSettings restored;
    restored.setDefaults();
    restored.fromJson(doc.as<JsonObjectConst>());
    CHECK(restored.dashboard);
    CHECK(dashboardPages(0) == 0 && dashboardPages(1) == 1);
    CHECK(dashboardPages(6) == 1 && dashboardPages(7) == 2 && dashboardPages(8) == 2);
    CHECK(dashboardEnd(0, 3) == 3 && dashboardEnd(0, 8) == 6 && dashboardEnd(6, 8) == 8);
    stocksInit(s);
    drawDashboard(s, 0, 2);
    CHECK(drew("MARKETS"));
    clearScreen();
    drawDashboard(s, 1, 2);
    CHECK(drew("MARKETS"));
    CHECK(blockAllocs == 1);
    char price[28] = "CAD 1234567808.00";
    smalltv::fitMarketPrice(price, sizeof(price), "CAD ", 1234567808.0f, 90);
    CHECK(smalltv::marketTextWidth(price) <= 90 && std::strncmp(price, "CAD ", 4) == 0);
    std::strcpy(price, "CAD 999999.99");
    smalltv::fitMarketPrice(price, sizeof(price), "CAD ", 999999.99f, 62);
    CHECK(!std::strcmp(price, "CAD 1M"));
    std::strcpy(price, "CAD 999999.94");
    smalltv::fitMarketPrice(price, sizeof(price), "CAD ", 999999.94f, 82);
    CHECK(!std::strcmp(price, "CAD 1M"));
    std::strcpy(price, "CAD 0.000001");
    smalltv::fitMarketPrice(price, sizeof(price), "CAD ", 0.000001f, 90);
    CHECK(!std::strcmp(price, "CAD <0.01"));
    fresh();
  }

  block("Dashboard: live rows, stale quotes, partial refresh and portfolio rotation");
  {
    Settings s = device(MODE_STOCKS, true, 8);
    s.ticker.dashboard = s.ticker.showPortfolio = s.ticker.showPageDots = true;
    s.ticker.showChange = s.ticker.showPrice = true;
    s.ticker.rotateSec = 10;
    s.ticker.symbols[0].qty = 1;
    s.ticker.symbols[0].cost = 10;
    TickerMode mode;
    mode.begin(s);
    for (int i = 0; i < 8; ++i) g_stocks[i].nextTryMs = millis() + 60000;
    StockData& d = g_stocks[0];
    d.valid = d.hasChange = d.error = true;
    d.price = 12.5f;
    d.change = 1;
    d.changePct = 2.5f;
    std::strcpy(d.currency, "$");
    g_stocks[1].error = g_stocks[1].lowHeap = true;
    g_stocks[2].valid = g_stocks[2].hasChange = true;
    g_stocks[2].price = 1234567808.0f;
    g_stocks[2].changePct = -12.34f;
    std::strcpy(g_stocks[2].currency, "CAD ");
    mode.service(s);
    CHECK(drew("MARKETS") && g_gfx.dots == 3 && g_gfx.clears == 1);
    CHECK(g_gfx.printed.find("+2.50%") != std::string::npos);
    CHECK(g_gfx.glyphs.find("$12.50") != std::string::npos && g_gfx.stale == 1);
    CHECK(g_gfx.printed.find("mem") != std::string::npos);
    CHECK(g_gfx.glyphs.find("-12.34%CAD") != std::string::npos);
    CHECK(g_gfx.glyphs.find('B') != std::string::npos);

    clearScreen();
    body.bytes = "{\"price\":14.5}"; body.pos = 0;
    g_stocks[1].nextTryMs = millis();
    mode.service(s);
    CHECK(stockAt(1).valid && g_gfx.bands == 1 && g_gfx.lastY == 69);
    CHECK(!g_gfx.clears && !g_gfx.dots && !drew("MARKETS"));
    clearScreen();
    mode.service(s);
    CHECK(!g_gfx.bands && !g_gfx.clears);

    // An off-page refresh must not touch the visible rows.
    body.bytes = "{\"price\":20.5}"; body.pos = 0;
    g_stocks[7].nextTryMs = millis();
    mode.service(s);
    CHECK(stockAt(7).valid && !g_gfx.bands && !g_gfx.clears);

    g_millis += 10000;
    mode.service(s);
    CHECK(drew("MARKETS") && g_gfx.dots == 3);
    CHECK(g_gfx.printed.find("SYM-6") != std::string::npos);
    clearScreen();
    g_millis += 10000;
    mode.service(s);
    CHECK(drew("Portfolio") && g_gfx.dots == 3);

    clearScreen();
    s.ticker.showPageDots = false;
    mode.invalidate(s);
    mode.service(s);
    CHECK(drew("Portfolio") && !g_gfx.dots);
    clearScreen();
    g_millis += 10000;
    mode.service(s);
    CHECK(drew("MARKETS") && !g_gfx.dots && g_gfx.printed.find('/') == std::string::npos);
    fresh();
  }

  block("Dashboard: six symbols and portfolio share the same two dots");
  {
    Settings s = device(MODE_STOCKS, true, 6);
    s.ticker.dashboard = s.ticker.showPortfolio = s.ticker.showPageDots = true;
    s.ticker.symbols[0].qty = 1;
    TickerMode mode;
    mode.begin(s);
    mode.service(s);
    CHECK(drew("MARKETS") && g_gfx.dots == 2);
    clearScreen();
    g_millis += s.ticker.rotateSec * 1000UL;
    mode.service(s);
    CHECK(drew("Portfolio") && g_gfx.dots == 2);
    fresh();
  }

  block("Single ticker: a settings save keeps the current symbol");
  {
    Settings s = device(MODE_STOCKS);
    TickerMode mode;
    mode.begin(s);
    g_millis += s.ticker.rotateSec * 1000UL;
    mode.service(s);
    CHECK(drew("SYM-1"));
    clearScreen();
    mode.invalidate(s);
    mode.service(s);
    CHECK(drew("SYM-1"));
    fresh();
  }

  // ---- A: taken in stocksInit() when in use, not otherwise -----------------
  block("A: taken when the ticker is in use");
  {
    fresh();
    CHECK(kBlock == 2752);                  // 8 x 344 B, the figure of the issue
    CHECK(sizeof(g_stocks) == sizeof(void*));   // one pointer in static RAM, not the array
    stocksInit(device(MODE_CAROUSEL, false));   // nothing in use yet: all given back
    CHECK(!liveBlock && !blockPtr() && stocksCount() == 0);

    // The mode is the ticker.
    blockTries = blockAllocs = blockFrees = 0;
    stocksInit(device(MODE_STOCKS));
    CHECK(blockTries == 1 && blockAllocs == 1 && liveBlock && blockPtr() == liveBlock);
    CHECK(stocksCount() == 3 && !std::strcmp(stockAt(2).symbol, "SYM-2") && !stocksProblem());

    // The carousel, with the ticker ticked.
    stocksInit(device(MODE_CAROUSEL, false));
    CHECK(!liveBlock && blockFrees == 1);
    blockAllocs = 0;
    stocksInit(device(MODE_CAROUSEL, true));
    CHECK(blockAllocs == 1 && liveBlock && stocksCount() == 3);

    // Other modes that are compiled in: no block, nothing read from it.
    for (uint8_t mode : {MODE_USAGE, MODE_RADAR, MODE_RAIN, MODE_HA, MODE_THEME}) {
      stocksInit(device(MODE_STOCKS));            // start from a held block
      stocksInit(device(mode));
      CHECK(!liveBlock && !blockPtr() && stocksCount() == 0 && !stocksProblem());
    }
  }

  // ---- A2: with no block every reader is safe ------------------------------
  block("A2: no block: every reader is safe");
  {
    fresh();
    Settings off = device(MODE_THEME);
    stocksInit(off);
    CHECK(!blockPtr());
    stocksService(off);
    stocksForceRefresh();
    CHECK(stocksCount() == 0 && stockRetryInSec(0) == 0 && !stocksAnyValid());
    CHECK(blockTries == 0);                     // reading and servicing took nothing
    g_tickerMode.begin(off);
    g_tickerMode.service(off);
    CHECK(saidNoTickers() && !saidNoMemory());  // the ticker is simply not in use
  }

  // ---- B: a save frees it, a save takes it, a save keeps it ----------------
  block("B: a settings save frees, takes and keeps the block");
  {
    fresh();
    Settings on = device(MODE_STOCKS), carousel = device(MODE_CAROUSEL, true);
    g_tickerMode.begin(on);                     // boot
    CHECK(blockAllocs == 1 && liveBlock);
    void* first = liveBlock;
    const_cast<StockData&>(stockAt(0)).valid = true;      // a price came in
    const_cast<StockData&>(stockAt(0)).price = 12.5f;

    // A save that keeps the ticker in use (a symbol removed): the same block,
    // the prices of the old list gone.
    Settings two = device(MODE_STOCKS, true, 2);
    g_tickerMode.invalidate(two);
    CHECK(blockAllocs == 1 && blockFrees == 0 && liveBlock == first);
    CHECK(stocksCount() == 2 && !stocksAnyValid());

    // Mode -> carousel with the ticker ticked: still in use.
    g_tickerMode.invalidate(carousel);
    CHECK(blockAllocs == 1 && blockFrees == 0 && liveBlock == first && stocksCount() == 3);

    // Ticker unticked: given back at the save.
    carousel.carouselTicker = false;
    g_tickerMode.invalidate(carousel);
    CHECK(blockFrees == 1 && !liveBlock && !blockPtr() && stocksCount() == 0);

    // And a save that is still off does not touch the heap.
    unsigned tries = blockTries;
    g_tickerMode.invalidate(carousel);
    CHECK(blockTries == tries && blockFrees == 1);

    // On again: taken again, the list read from the settings.
    g_tickerMode.invalidate(on);
    CHECK(blockAllocs == 2 && liveBlock && stocksCount() == 3);

    // Off by the mode.
    g_tickerMode.invalidate(device(MODE_THEME));
    CHECK(blockFrees == 2 && !liveBlock && blockAllocs == 2);
    g_tickerMode.invalidate(on);
    CHECK(blockAllocs == 3 && liveBlock);
    CHECK(blockAllocs - blockFrees == 1);       // never more than one block held
  }

  // ---- C: no room ----------------------------------------------------------
  block("C: a failed allocation says so and the next service tick tries again");
  {
    fresh();
    Settings on = device(MODE_STOCKS);
    failBlock = true;
    g_tickerMode.begin(on);                     // boot, no room
    CHECK(blockTries == 1 && !liveBlock && !blockPtr() && stocksCount() == 0);
    CHECK(stocksProblem() && !std::strcmp(stocksProblem(), "ticker: no memory"));
    CHECK(statusText().find("\"tickerError\":\"ticker: no memory\"") != std::string::npos);

    // Nothing reads a null block.
    stocksForceRefresh();
    CHECK(stockRetryInSec(0) == 0 && !stocksAnyValid());

    // The screen says so, not "No tickers".
    clearScreen();
    g_tickerMode.service(on);
    CHECK(saidNoMemory() && !saidNoTickers());

    // Still no room: it tries again on the tick, once, and says so again.
    unsigned tries = blockTries;
    clearScreen();
    g_millis += 1000;
    g_tickerMode.service(on);
    CHECK(blockTries == tries + 1 && !liveBlock && stocksProblem());
    CHECK(statusText().find("tickerError") != std::string::npos);

    // Memory is back: the next tick takes it and shows the tickers.
    failBlock = false;
    clearScreen();
    g_millis += 1000;
    g_tickerMode.service(on);
    CHECK(blockAllocs == 1 && liveBlock && blockPtr() == liveBlock);
    CHECK(stocksCount() == 3 && !stocksProblem());
    CHECK(!saidNoMemory() && !saidNoTickers() && drew("SYM-0"));
    CHECK(statusText().find("tickerError") == std::string::npos);

    // The same at a save: no room at the save, the tick after it takes it.
    failBlock = true;
    g_tickerMode.invalidate(device(MODE_THEME));   // off: given back
    g_tickerMode.invalidate(on);                   // on again, no room
    CHECK(!liveBlock && stocksCount() == 0 && stocksProblem());
    failBlock = false;
    g_millis += 1000;
    g_tickerMode.service(on);
    CHECK(liveBlock && stocksCount() == 3 && !stocksProblem());

    // A save that switches the ticker off while it has no block clears the problem.
    failBlock = true;
    g_tickerMode.invalidate(device(MODE_THEME));
    g_tickerMode.invalidate(on);
    CHECK(stocksProblem());
    g_tickerMode.invalidate(device(MODE_THEME));
    CHECK(!stocksProblem() && statusText().find("tickerError") == std::string::npos);
    tries = blockTries;
    g_millis += 100;
    g_tickerMode.service(device(MODE_THEME));   // not in use: no retry
    CHECK(blockTries == tries && !liveBlock);
    failBlock = false;

    // No symbol is set: when the block comes, the "no memory" page gives way to
    // "No tickers" although nothing else on the page changes.
    Settings none = device(MODE_STOCKS, true, 0);
    failBlock = true;
    g_tickerMode.invalidate(none);
    clearScreen();
    g_tickerMode.service(none);
    CHECK(saidNoMemory() && stocksProblem());
    failBlock = false;
    clearScreen();
    g_millis += 1000;
    g_tickerMode.service(none);
    CHECK(liveBlock && !stocksProblem() && stocksCount() == 0);
    CHECK(saidNoTickers() && !saidNoMemory());
  }

  // ---- D: the fetch path never takes the block -----------------------------
  block("D: a fetch never allocates the block");
  {
    fresh();
    Settings on = device(MODE_STOCKS, true, 1);

    // No block (it failed at the save): a fetch pass takes nothing, reads nothing.
    failBlock = true;
    stocksInit(on);
    CHECK(!liveBlock && stocksProblem());
    failBlock = false;
    unsigned tries = blockTries, reqs = httpRequests();
    body.bytes = "{\"price\":12.5}"; body.pos = 0;
    for (int i = 0; i < 5; i++) { g_millis += 20000; stocksService(on); }
    CHECK(blockTries == tries && !liveBlock && !blockPtr() && stocksCount() == 0);
    CHECK(httpRequests() == reqs);              // no ticker, no fetch

    // With the block: a good fetch fills the price, the block stays the one it was.
    stocksInit(on);
    void* held = liveBlock;
    CHECK(held && blockAllocs == 1);
    tries = blockTries; reqs = httpRequests();
    body.bytes = "{\"price\":12.5,\"changePct\":1.5}"; body.pos = 0;
    stocksService(on);
    CHECK(httpRequests() == reqs + 1 && stockAt(0).valid && !stockAt(0).error && stockAt(0).price == 12.5f);
    CHECK(blockTries == tries && liveBlock == held && blockFrees == 0);

    // A fetch the TLS gate skips (the heap is short): error and lowHeap, same block.
    tlsReady = false;
    g_millis += 1000000;                        // past the poll interval
    body.pos = 0;
    stocksService(on);                          // closes the pass of the good fetch
    stocksService(on);                          // the new pass: the gate says no
    CHECK(stockAt(0).error && stockAt(0).lowHeap);
    CHECK(blockTries == tries && liveBlock == held && blockFrees == 0);
    tlsReady = true;

    // The service tick of the mode keeps the block and the prices it holds.
    stocksInit(on);
    body.bytes = "{\"price\":7.25}"; body.pos = 0;
    unsigned allocs = blockAllocs;
    g_tickerMode.service(on);
    CHECK(stockAt(0).valid && stockAt(0).price == 7.25f);
    g_tickerMode.service(on);
    g_tickerMode.service(on);
    CHECK(stockAt(0).valid && blockAllocs == allocs && liveBlock == held);

    // A save in the middle of a pass starts the next pass at the first symbol.
    Settings two = device(MODE_STOCKS, true, 2);
    stocksInit(two);
    body.bytes = "{\"price\":1.5}"; body.pos = 0;
    stocksService(two);                         // symbol 0 fetched, symbol 1 is next
    CHECK(stockAt(0).valid && !stockAt(1).valid);
    stocksInit(two);                            // a save: all cleared, a new pass
    body.pos = 0;
    stocksService(two);
    CHECK(stockAt(0).valid && !stockAt(1).valid);
  }

  // ---- E: a saved mode that is not compiled in -----------------------------
  block("E: the fallback of activeMode() counts as the ticker in use");
  {
    fresh();
    // The saved mode is the radar, the build has no radar: main.cpp's
    // activeMode() runs the first compiled mode, the ticker.
    compiled({MODE_STOCKS, MODE_USAGE});
    Settings lost = device(MODE_RADAR);
    clearScreen();
    g_tickerMode.begin(lost);
    g_tickerMode.service(lost);
    CHECK(liveBlock && stocksCount() == 3 && !stocksProblem());
    CHECK(!saidNoTickers() && !saidNoMemory() && drew("SYM-0"));

    // The same device with the radar compiled in: the radar runs, no block.
    compiled({MODE_STOCKS, MODE_USAGE, MODE_RADAR});
    g_tickerMode.invalidate(lost);
    CHECK(!liveBlock && stocksCount() == 0);

    // The carousel is no entry of the mode list but is never a fallback.
    compiled({MODE_STOCKS, MODE_USAGE});
    g_tickerMode.invalidate(device(MODE_CAROUSEL, false));
    CHECK(!liveBlock && stocksCount() == 0);
    g_tickerMode.invalidate(device(MODE_CAROUSEL, true));
    CHECK(liveBlock && stocksCount() == 3);

    // The fallback also tries again when there is no room.
    g_tickerMode.invalidate(device(MODE_USAGE));
    CHECK(!liveBlock);
    failBlock = true;
    g_tickerMode.invalidate(lost);
    CHECK(!liveBlock && stocksProblem());
    failBlock = false;
    g_millis += 1000;
    g_tickerMode.service(lost);
    CHECK(liveBlock && !stocksProblem());
  }

  // ---- F: the carousel with no page ticked ---------------------------------
  block("F: the carousel with no page ticked counts as the ticker in use");
  {
    fresh();
    // Carousel.h stays on the first page, the ticker, when no
    // page is ticked, and activeMode() returns it. So the ticker is in use.
    Settings none = device(MODE_CAROUSEL, false);
    none.carouselUsage = none.carouselRadar = none.carouselHa = false;
    none.carouselRain = none.carouselTheme = false;
    CHECK(!appCarouselHasPage(none));
    clearScreen();
    g_tickerMode.begin(none);
    g_tickerMode.service(none);
    CHECK(liveBlock && blockPtr() == liveBlock && stocksCount() == 3 && !stocksProblem());
    CHECK(!saidNoTickers() && !saidNoMemory() && drew("SYM-0"));

    // One page ticked, not the ticker: that page runs, no block.
    Settings usage = none;
    usage.carouselUsage = true;
    g_tickerMode.invalidate(usage);
    CHECK(!liveBlock && stocksCount() == 0 && !stocksProblem());

    // Back to none ticked: taken again, in step with the saves.
    unsigned allocs = blockAllocs;
    g_tickerMode.invalidate(none);
    CHECK(liveBlock && blockAllocs == allocs + 1 && stocksCount() == 3);
    CHECK(blockAllocs - blockFrees == 1);           // never more than one block held

    // Pages that are not compiled in do not count as ticked: with only the
    // ticker and the usage meter in the build, a ticked radar or rain page
    // is no page to show, and the first mode runs.
    compiled({MODE_STOCKS, MODE_USAGE});
    Settings notBuilt = none;
    notBuilt.carouselRadar = notBuilt.carouselRain = notBuilt.carouselHa = notBuilt.carouselTheme = true;
    CHECK(!appCarouselHasPage(notBuilt));
    g_tickerMode.invalidate(usage);                 // a real page ticked: given back
    CHECK(!liveBlock);
    g_tickerMode.invalidate(notBuilt);
    CHECK(liveBlock && stocksCount() == 3);
    compiled({MODE_STOCKS, MODE_USAGE, MODE_RADAR, MODE_RAIN, MODE_HA, MODE_THEME});

    // Other modes are not touched by this: the mode is not the carousel.
    g_tickerMode.invalidate(device(MODE_USAGE));
    CHECK(!liveBlock && stocksCount() == 0);

    // No room: the screen says so, as for any other way of being in use.
    failBlock = true;
    clearScreen();
    g_tickerMode.invalidate(none);
    g_tickerMode.service(none);
    CHECK(!liveBlock && stocksProblem() && saidNoMemory() && !saidNoTickers());
    failBlock = false;
    g_millis += 1000;
    g_tickerMode.service(none);
    CHECK(liveBlock && !stocksProblem() && stocksCount() == 3);
  }

  // ---- G: the retry is throttled to one try a second ------------------------
  block("G: while the block does not fit, at most one try a second");
  {
    fresh();
    Settings on = device(MODE_STOCKS);
    g_millis += 100000;                         // long since the last try of an earlier block
    failBlock = true;
    g_tickerMode.begin(on);                     // the boot try, no room
    CHECK(blockTries == 1 && stocksProblem());

    // The loop calls service() every few ms (about 200 times a second): less
    // than a second after the failed try, no new try.
    for (int i = 0; i < 199; i++) { g_millis += 5; g_tickerMode.service(on); }
    CHECK(blockTries == 1 && stocksProblem());
    CHECK(saidNoMemory() && !saidNoTickers());   // the screen still says so

    // Three more seconds of ticks (up to 3,985 ms after the boot try): one try
    // for each second, at 1,000, 2,000 and 3,000 ms, no more.
    for (int i = 0; i < 598; i++) { g_millis += 5; g_tickerMode.service(on); }
    CHECK(blockTries == 4 && !liveBlock && stocksProblem());

    // Memory comes back 985 ms after the last try: the next try is at the
    // second, then the tickers show and there are no more tries.
    failBlock = false;
    g_millis += 10;                              // 995 ms since the last try
    g_tickerMode.service(on);
    CHECK(blockTries == 4 && !liveBlock);
    clearScreen();
    g_millis += 5;                               // 1,000 ms
    g_tickerMode.service(on);
    CHECK(blockTries == 5 && liveBlock && stocksCount() == 3 && !stocksProblem());
    for (int i = 0; i < 100; i++) { g_millis += 5; g_tickerMode.service(on); }
    CHECK(blockTries == 5 && drew("SYM-0") && !saidNoMemory());

    // A failed try at a save starts the second again: the tick right after it
    // does not try.
    failBlock = true;
    g_tickerMode.invalidate(device(MODE_THEME));
    g_tickerMode.invalidate(on);
    unsigned tries = blockTries;
    CHECK(stocksProblem());
    g_millis += 10;
    g_tickerMode.service(on);
    CHECK(blockTries == tries && stocksProblem());
    g_millis += 990;
    g_tickerMode.service(on);
    CHECK(blockTries == tries + 1);

    // The clock wraps (millis() is 32 bits): still one try a second.
    g_millis = 0xFFFFFF00u;
    g_tickerMode.invalidate(on);                // a failed try just before the wrap
    tries = blockTries;
    for (int i = 0; i < 100; i++) { g_millis += 5; g_tickerMode.service(on); }   // 500 ms, over the wrap
    CHECK(g_millis < 0xFFFFFF00u && blockTries == tries);
    for (int i = 0; i < 100; i++) { g_millis += 5; g_tickerMode.service(on); }   // 1000 ms in all
    CHECK(blockTries == tries + 1);
    failBlock = false;
  }

  block("Yahoo: the fallback host does not share the primary TLS session or probe state");
  {
    fresh();
    Settings on = device(MODE_STOCKS, true, 1);
    on.ticker.symbols[0].source = SRC_YAHOO;
    stocksInit(on);
    g_yahooMfln = true;
    g_yahooConnFails = 0;
    httpStatus() = HTTPC_ERROR_CONNECTION_FAILED;
    const unsigned uses = BearSSL::sessionUses(), requests = httpRequests();
    stocksService(on);
    CHECK(httpRequests() == requests + 1 && BearSSL::sessionUses() == uses + 1);
    CHECK(g_fetchPhase == 1 && g_yahooConnFails == 1);
    stocksService(on);
    CHECK(httpRequests() == requests + 2 && BearSSL::sessionUses() == uses + 1);
    CHECK(g_fetchPhase == 0 && stockAt(0).error && g_yahooConnFails == 1);
    stocksService(on);  // close the pass before the next poll
    httpStatus() = 200;
    g_millis += 1000000;
    body.bytes = R"({"chart":{"result":[{"meta":{"regularMarketPrice":12.5,"chartPreviousClose":10}}]}})";
    body.pos = 0;
    stocksService(on);
    CHECK(BearSSL::sessionUses() == uses + 2 && g_yahooConnFails == 0);
    CHECK(stockAt(0).valid && !stockAt(0).error && stockAt(0).price == 12.5f);
  }

  block("");
  std::printf("%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
