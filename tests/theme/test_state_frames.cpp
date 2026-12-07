// Frame hashes that must not change when the per-layer state is restructured (issue #183, PR 2).
//
// This is NOT a red test: it guards behaviour. It drives the real engine through update() and render() with a fake
// Display and fake Assets and keeps one hash per frame (FNV-1a over the dirty rectangles that update() returned and the
// 240 x 240 RGB565 canvas after render() painted them). The literals in kExpected were recorded from the engine of
// commit d98a7172, before any change; the test must pass on that code and on every later one.
//
// Each frame is also painted a second time from scratch (a full repaint of the same engine) and the two canvases
// must be equal: the dirty rectangles cover everything that changed.
//
// All values are made up. `--print` writes the table of the current engine in the form kExpected has.
#include "ThemeEngine.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
using namespace smalltv;

namespace {

// ---- fakes -----------------------------------------------------------------------------------------------------

struct Canvas : Display {
  uint16_t data[240 * 240];
  Canvas() { std::fill(data, data + 240 * 240, uint16_t(0x1234)); }   // a pixel nothing painted shows as 0x1234
  uint8_t glyphColumn(uint8_t c, uint8_t col) const override {
    return uint8_t((c * 73 + col * 29 + 11) ^ (c >> 1));
  }
  void row(int x, int y, const uint16_t* p, int n) override {
    assert(x >= 0 && y >= 0 && n >= 0 && x + n <= 240 && y < 240);
    for (int i = 0; i < n; ++i) data[y * 240 + x + i] = p[i];
  }
};

// A handle is a hash of the path, so the same file has the same handle in every instance; colours and opacity depend on
// the handle and the pixel.
struct Pictures : Assets {
  AssetHandle resolve(const std::string& path) override {
    uint32_t h = 2166136261u;
    for (unsigned char c : path) h = (h ^ c) * 16777619u;
    return AssetHandle(h & 0x7fff);
  }
  bool row(AssetHandle handle, int y, int x, int count, uint16_t* colors, uint8_t* alpha) override {
    for (int i = 0; i < count; ++i) {
      colors[i] = uint16_t(handle * 2711 + y * 7 + (x + i) * 3);
      const int k = (x + i + y + handle) % 5;
      alpha[i] = k == 0 ? 0 : k == 1 ? 128 : 255;
    }
    return true;
  }
  // A package font: every glyph inks columns 1..3 of its advance, with a coverage that depends on glyph and line.
  bool glyphRow(AssetHandle, uint8_t glyph, int line, uint8_t* coverage, int& left, int& inked) override {
    left = 1;
    inked = 3;
    for (int i = 0; i < 3; ++i) coverage[i] = uint8_t(glyph * 13 + line * 7 + i * 5 + 40);
    return true;
  }
};

uint32_t fnv(uint32_t h, uint32_t byte) { return (h ^ (byte & 0xff)) * 16777619u; }
uint32_t fnvWord(uint32_t h, uint32_t v) { return fnv(fnv(h, v), v >> 8); }

// ---- manifests -------------------------------------------------------------------------------------------------

const char* const kData =
  "\"data\":[{\"id\":\"w\",\"url\":\"http://example.test/a.json\",\"interval\":60,"
  "\"fields\":[{\"id\":\"v\",\"path\":\"v\"},{\"id\":\"u\",\"path\":\"u\"}]}],";

std::string manifest(int spec, const std::string& layers, bool data = true) {
  return "{\"spec\":" + std::to_string(spec) + ",\"theme\":{\"id\":\"t\",\"name\":\"T\",\"author\":\"A\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#102030\"}," + (data ? std::string(kData) : std::string()) +
    "\"layers\":[" + layers + "]}";
}
std::string num(int v) { return std::to_string(v); }
std::string text(const std::string& id, int x, int y, const std::string& value, int size, const std::string& extra = "",
                 const std::string& anchor = "top-left", const std::string& color = "#ffffff") {
  return "{\"id\":\"" + id + "\",\"type\":\"text\",\"x\":" + num(x) + ",\"y\":" + num(y) + ",\"anchor\":\"" + anchor +
    "\",\"value\":" + (value[0] == '@' ? value.substr(1) : "\"" + value + "\"") + ",\"size\":" + num(size) + ",\"color\":\"" + color + "\"" + extra + "}";
}
std::string scroll(int width, int speed, const std::string& mode, int pause = 500, int gap = 10) {
  return ",\"scroll\":{\"width\":" + num(width) + ",\"speed\":" + num(speed) + ",\"mode\":\"" + mode + "\",\"pause\":" + num(pause) +
    (mode == "loop" ? ",\"gap\":" + num(gap) : std::string()) + "}";
}
std::string rect(const std::string& id, int x, int y, int w, int h, const std::string& extra = "") {
  return "{\"id\":\"" + id + "\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":" + num(x) + ",\"y\":" + num(y) + ",\"width\":" + num(w) +
    ",\"height\":" + num(h) + ",\"fill\":\"#2060c0\",\"stroke\":\"#f0e000\",\"strokeWidth\":2" + extra + "}";
}
std::string circle(const std::string& id, int x, int y, int r, const std::string& extra = "") {
  return "{\"id\":\"" + id + "\",\"type\":\"shape\",\"shape\":\"circle\",\"x\":" + num(x) + ",\"y\":" + num(y) + ",\"radius\":" + num(r) +
    ",\"fill\":\"#30c060\",\"stroke\":\"#c03030\",\"strokeWidth\":3" + extra + "}";
}
std::string line(const std::string& id, int x, int y, int x2, int y2, const std::string& extra = "") {
  return "{\"id\":\"" + id + "\",\"type\":\"shape\",\"shape\":\"line\",\"x\":" + num(x) + ",\"y\":" + num(y) + ",\"x2\":" + num(x2) +
    ",\"y2\":" + num(y2) + ",\"stroke\":\"#e0e0e0\",\"strokeWidth\":3" + extra + "}";
}
std::string anim(const std::string& id, int x, int y, int w, int h, int frames, int fps, bool loop, const std::string& extra = "") {
  return "{\"id\":\"" + id + "\",\"type\":\"animation\",\"x\":" + num(x) + ",\"y\":" + num(y) + ",\"width\":" + num(w) + ",\"height\":" + num(h) +
    ",\"source\":\"anim/" + id + "\",\"frames\":" + num(frames) + ",\"fps\":" + num(fps) + ",\"loop\":" + (loop ? "true" : "false") + extra + "}";
}
std::string image(const std::string& id, int x, int y, const std::string& extra = "") {
  return "{\"id\":\"" + id + "\",\"type\":\"image\",\"x\":" + num(x) + ",\"y\":" + num(y) + ",\"source\":\"img/" + id + "\"" + extra + "}";
}
// "prop": {"source": s, "input": [i0,i1], "output": [o0,o1]} ; a list of them goes into "bind":{...}
std::string lin(const std::string& prop, const std::string& source, double i0, double i1, int o0, int o1, bool clamp = true) {
  char b[64];
  snprintf(b, sizeof(b), "[%g,%g]", i0, i1);
  return "\"" + prop + "\":{\"source\":\"" + source + "\",\"input\":" + b + ",\"output\":[" + num(o0) + "," + num(o1) + "]" +
    (clamp ? "" : ",\"clamp\":false") + "}";
}
std::string bind(const std::string& body) { return ",\"bind\":{" + body + "}"; }

tm clockAt(int h, int m, int s) {
  tm t{};
  t.tm_year = 126; t.tm_mon = 8; t.tm_mday = 17; t.tm_wday = 4; t.tm_yday = 259;
  t.tm_hour = h; t.tm_min = m; t.tm_sec = s;
  return t;
}

// ---- the recorder ----------------------------------------------------------------------------------------------

struct Expected { const char* name; std::vector<uint32_t> hashes; };
extern const Expected kExpected[];
extern const size_t kExpectedCount;

bool printMode = false;
int failures = 0, scenarios = 0, frames = 0;

struct Recorder {
  const char* name;
  Engine engine;
  Canvas canvas;
  Pictures pictures;
  std::vector<uint32_t> got;
  explicit Recorder(const char* n) : name(n) {}
  void load(int spec, const std::string& layers, bool data = true) {
    Theme theme;
    std::string error;
    if (!parseTheme(manifest(spec, layers, data), theme, error)) { std::cerr << name << ": " << error << "\n"; assert(false); }
    install(theme);
  }
  void install(const Theme& theme) { engine.setTheme(theme, 0); }
  // One frame: update, paint what changed, hash. The same engine then paints the whole canvas into a second one.
  void frame(uint32_t now, const tm* time = nullptr) {
    std::vector<Rect> dirty = engine.update(now, time);
    assert(render(engine, dirty, pictures, canvas));
    uint32_t h = 2166136261u;
    h = fnv(h, uint32_t(dirty.size()));
    for (const Rect& r : dirty) { h = fnvWord(h, uint32_t(r.x)); h = fnvWord(h, uint32_t(r.y)); h = fnvWord(h, uint32_t(r.w)); h = fnvWord(h, uint32_t(r.h)); }
    for (int i = 0; i < 240 * 240; ++i) h = fnvWord(h, canvas.data[i]);
    got.push_back(h);
    Canvas whole;
    Pictures again;
    assert(render(engine, {Rect(0, 0, 240, 240)}, again, whole));
    if (std::memcmp(whole.data, canvas.data, sizeof(whole.data)) != 0) {
      int bad = 0, first = -1;
      for (int i = 0; i < 240 * 240; ++i) if (whole.data[i] != canvas.data[i]) { if (first < 0) first = i; ++bad; }
      std::cerr << name << " frame " << got.size() - 1 << ": the dirty rectangles left " << bad << " pixels stale, the first at ("
                << first % 240 << "," << first / 240 << ")\n";
      ++failures;
    }
  }
  void values(std::vector<ThemeValue> v) { engine.setValues(std::move(v)); }
  void finish() {
    ++scenarios;
    frames += int(got.size());
    if (printMode) {
      std::printf("  {\"%s\", {", name);
      for (size_t i = 0; i < got.size(); ++i) std::printf("%s0x%08xu", i ? ", " : "", got[i]);
      std::printf("}},\n");
      return;
    }
    const Expected* want = nullptr;
    for (size_t i = 0; i < kExpectedCount; ++i) if (std::strcmp(kExpected[i].name, name) == 0) want = &kExpected[i];
    if (!want) { std::cerr << name << ": no expected hashes\n"; ++failures; return; }
    if (want->hashes.size() != got.size()) {
      std::cerr << name << ": " << got.size() << " frames, expected " << want->hashes.size() << "\n";
      ++failures;
      return;
    }
    for (size_t i = 0; i < got.size(); ++i)
      if (got[i] != want->hashes[i]) {
        std::fprintf(stderr, "%s frame %zu: hash 0x%08x, expected 0x%08x\n", name, i, got[i], want->hashes[i]);
        ++failures;
      }
  }
};

// ---- the scenarios ---------------------------------------------------------------------------------------------

// Text with clock and data tokens, every one changing: time moves a second at a time, values change and shrink and grow.
void clockAndData() {
  Recorder r("clock-and-data");
  r.load(2, text("a", 10, 10, "T {HH}:{MM}:{SS}", 16) + "," + text("b", 120, 100, "val {w.v} {w.u}", 24, "", "center") + "," +
            text("c", 230, 230, "{DD} {MON} {WD} {YYYY}", 8, "", "bottom-right", "#c0ffc0"));
  tm t = clockAt(10, 59, 58);
  r.frame(0, &t);
  t = clockAt(10, 59, 59); r.frame(1000, &t);
  t = clockAt(11, 0, 0); r.frame(2000, &t);
  r.values({{"w.v", "12.5"}, {"w.u", "ab"}}); t = clockAt(11, 0, 1); r.frame(3000, &t);
  r.values({{"w.v", "12.5"}, {"w.u", "abcdefghijklmnopqrstuvwxyz01234"}}); r.frame(3100, &t);
  r.values({{"w.v", "--"}, {"w.u", "x"}}); r.frame(3200, &t);
  r.frame(3300, &t);   // nothing changed: no repaint
  t = clockAt(23, 59, 59); r.frame(4000, &t);
  t = clockAt(0, 0, 0); t.tm_mday = 18; t.tm_wday = 5; r.frame(5000, &t);
  r.values({}); r.frame(6000, &t);
  r.frame(7000, nullptr);
  r.finish();
}

// A loop scroll and a bounce scroll with a second loop scroll and a plain text layer between them; through the pauses.
void scrolling() {
  Recorder r("scrolling");
  r.load(1, text("loopA", 5, 5, "ABCDEFGHIJKLMNOPQRSTUVWXYZ", 16, scroll(60, 20, "loop", 500, 10)) + "," +
            text("plain", 5, 30, "static", 16) + "," +
            text("bounce", 5, 60, "0123456789abcdefghij", 16, scroll(50, 15, "bounce", 400)) + "," +
            text("loopB", 120, 90, "centre-anchored loop scroll", 12, scroll(80, 40, "loop", 300, 6), "center") + "," +
            text("bounceR", 235, 120, "right anchored bounce", 8, scroll(70, 30, "bounce", 200), "top-right"));
  const uint32_t times[] = {0, 400, 800, 1300, 1800, 2400, 3000, 3700, 4400, 5200, 6000, 7000, 8000, 9500, 11000, 14000, 14100, 20000};
  for (uint32_t t : times) r.frame(t);
  r.finish();
}

// A scroll that restarts: the text changes, then the width and speed are bound and change.
void scrollRestarts() {
  Recorder r("scroll-restarts");
  r.load(1, text("s", 5, 5, "{w.u} moving text that is long", 16, scroll(60, 20, "loop", 500, 10) +
                  bind(lin("scroll.width", "w.v", 0, 100, 20, 120) + "," + lin("scroll.speed", "w.v", 0, 100, 5, 60))) + "," +
            text("t", 5, 40, "second {w.u}", 16, scroll(40, 25, "bounce", 300)));
  r.frame(0);
  r.frame(1500);
  r.frame(2600);
  r.values({{"w.u", "alpha"}, {"w.v", "10"}}); r.frame(3000);
  r.frame(4200);
  r.values({{"w.u", "alpha"}, {"w.v", "90"}}); r.frame(4300);
  r.frame(5600);
  r.values({{"w.u", "beta"}, {"w.v", "90"}}); r.frame(5700);
  r.frame(7000);
  r.values({{"w.u", "beta"}, {"w.v", "90"}}); r.frame(7100);   // the same values again must not restart anything
  r.frame(9000);
  r.finish();
}

// An animation that loops, one that does not, one with a pause, and one whose frame a value picks, with `group`.
void animations() {
  Recorder r("animations");
  r.load(2, anim("loop", 10, 10, 20, 20, 3, 4, true) + "," + anim("once", 40, 10, 20, 20, 2, 2, false) + "," +
            anim("paused", 70, 10, 20, 20, 2, 5, true, ",\"pause\":600") + "," +
            anim("frame", 100, 10, 20, 20, 6, 5, true, bind("\"frame\":{\"source\":\"w.v\",\"input\":[0,1],\"output\":[0,1],\"group\":3}")) + "," +
            anim("steps", 130, 10, 20, 20, 4, 5, true, bind("\"frame\":{\"source\":\"w.u\",\"stops\":[{\"at\":0,\"frame\":0},{\"at\":5,\"frame\":2},{\"at\":9,\"frame\":3}]}")) + "," +
            image("still", 160, 10) + "," + anim("far", 190, 200, 40, 40, 5, 15, true));
  for (uint32_t t : {0, 100, 250, 500, 800, 1200, 1700, 2100}) r.frame(t);
  r.values({{"w.v", "1"}, {"w.u", "6"}}); r.frame(2300);
  r.frame(2700);
  r.frame(3300);
  r.values({{"w.v", "0"}, {"w.u", "9.5"}}); r.frame(3400);
  r.frame(4100);
  r.frame(6000);
  r.finish();
}

// Bound sizes at their limits and with input past them (the parser limits each output to the property's range).
void boundLimits() {
  Recorder r("bound-limits");
  r.load(2, rect("rect", 5, 5, 20, 20, bind(lin("width", "w.v", 0, 1, 0, 240, false) + "," + lin("height", "w.v", 0, 1, 0, 100, false) + "," +
                                             lin("cornerRadius", "w.u", 0, 1, 0, 120, false))) + "," +
            circle("circ", 120, 120, 10, bind(lin("radius", "w.v", 0, 1, 0, 240, false) + "," + lin("strokeWidth", "w.u", 0, 1, 1, 32, false))) + "," +
            text("txt", 10, 200, "Size", 16, bind(lin("size", "w.v", 0, 1, 8, 96, false))) + "," +
            line("ln", 20, 30, 200, 60, bind(lin("strokeWidth", "w.u", 0, 1, 1, 32, false))) + "," +
            text("sc", 4, 150, "a scrolling text for the bound viewport", 16, scroll(60, 30, "loop") +
                  bind(lin("scroll.width", "w.v", 0, 1, 1, 240, false) + "," + lin("scroll.speed", "w.u", 0, 1, 1, 240, false))));
  r.frame(0);
  const char* values[] = {"0", "0.5", "1", "1.3", "1000000", "-1000000", "0.04", "0.0001", "240", "-0.5", "0.999"};
  uint32_t now = 100;
  for (const char* v : values) {
    r.values({{"w.v", v}, {"w.u", v}});
    r.frame(now);
    now += 700;
  }
  r.values({{"w.v", "1"}, {"w.u", "1000000"}}); r.frame(now);
  r.values({{"w.v", "-1000000"}, {"w.u", "1"}}); r.frame(now + 700);
  r.finish();
}

// Every shape, with fill and stroke, a spec 2 hand that turns with the seconds, ticks and an arc that grows.
void shapes() {
  Recorder r("shapes");
  r.load(2, rect("r1", 5, 5, 50, 30) + "," + rect("r2", 60, 5, 40, 40, ",\"cornerRadius\":12") + "," + circle("c1", 140, 30, 24) + "," +
            line("l1", 5, 60, 100, 110) + "," + line("l2", 100, 110, 20, 100, bind(lin("strokeWidth", "w.v", 0, 10, 1, 12))) + "," +
            "{\"id\":\"arc\",\"type\":\"shape\",\"shape\":\"arc\",\"x\":60,\"y\":170,\"radius\":40,\"start\":-90,\"sweep\":120,\"stroke\":\"#ff8000\",\"strokeWidth\":6" +
              bind(lin("sweep", "w.v", 0, 10, 10, 340)) + "}," +
            "{\"id\":\"hand\",\"type\":\"shape\",\"shape\":\"hand\",\"x\":170,\"y\":170,\"length\":50,\"tail\":10,\"angle\":0,\"stroke\":\"#ffffff\",\"strokeWidth\":3" +
              bind(lin("angle", "time.second", 0, 60, 0, 360)) + "}," +
            "{\"id\":\"ticks\",\"type\":\"shape\",\"shape\":\"ticks\",\"x\":170,\"y\":170,\"radius\":58,\"count\":12,\"length\":6,\"stroke\":\"#80c0ff\",\"strokeWidth\":2}");
  tm t = clockAt(12, 0, 0);
  r.frame(0, &t);
  for (int s : {5, 15, 30, 45, 59}) { t = clockAt(12, 0, s); r.values({{"w.v", num(s / 6)}, {"w.u", "0"}}); r.frame(uint32_t(s) * 1000, &t); }
  r.values({{"w.v", "0"}, {"w.u", "0"}}); t = clockAt(12, 1, 0); r.frame(61000, &t);
  r.finish();
}

// `show` rules on a value and on the clock: a layer hides and shows again.
void showRules() {
  Recorder r("show-rules");
  r.load(2, rect("always", 5, 5, 30, 30) + "," +
            text("onValue", 5, 50, "visible while 10 to 20", 16, ",\"show\":[{\"source\":\"w.v\",\"in\":[[10,20]]}]") + "," +
            circle("onSecond", 150, 150, 25, ",\"show\":[{\"source\":\"time.second\",\"every\":10,\"in\":[[0,4]]}]") + "," +
            text("missingOk", 5, 90, "shown when missing", 16, ",\"show\":[{\"source\":\"w.u\",\"in\":[[1,2]],\"missing\":true}]") + "," +
            text("both", 5, 120, "value and clock", 16, ",\"show\":[{\"source\":\"w.v\",\"in\":[[0,100]]},{\"source\":\"time.second\",\"in\":[[0,29]]}]"));
  tm t = clockAt(9, 0, 0);
  r.frame(0, &t);
  r.values({{"w.v", "15"}, {"w.u", "1"}}); t = clockAt(9, 0, 3); r.frame(3000, &t);
  r.values({{"w.v", "25"}, {"w.u", "5"}}); t = clockAt(9, 0, 7); r.frame(7000, &t);
  t = clockAt(9, 0, 12); r.frame(12000, &t);
  r.values({{"w.v", "12"}, {"w.u", "--"}}); t = clockAt(9, 0, 31); r.frame(31000, &t);
  t = clockAt(9, 0, 40); r.frame(40000, &t);
  r.values({{"w.v", "x"}, {"w.u", "2"}}); r.frame(40100, &t);
  t = clockAt(9, 0, 50); r.frame(50000, &t);
  r.finish();
}

// A spec 2 text per language, and the device language moving through all six.
void languages() {
  Recorder r("languages");
  r.load(2, text("g", 5, 5, "@{\"en\":\"Hello {DD} {MON}\",\"pt\":\"Ola {DD} {MON}\",\"es\":\"Hola {DD} {MON}\",\"fr\":\"Salut {DD} {MON}\",\"de\":\"Hallo {DD} {MON}\",\"it\":\"Ciao {DD} {MON}\"}", 16) + "," +
            text("only", 5, 40, "{WD} {MONTH}", 16, "", "top-left", "#80ff80") + "," +
            text("scrolls", 5, 80, "@{\"en\":\"Good morning to the whole wide world\",\"de\":\"Guten Morgen an die ganze weite Welt\"}", 16, scroll(100, 30, "loop")));
  tm t = clockAt(8, 30, 0);
  r.frame(0, &t);
  uint32_t now = 500;
  for (uint8_t language : {1, 2, 3, 4, 5, 0, 4}) { r.engine.setLanguage(language); r.frame(now, &t); now += 900; }
  r.frame(now + 3000, &t);
  r.finish();
}

// Text wider than the screen, with each of the nine anchors, and each one moved by a value so its old and new box differ.
void wideTexts() {
  Recorder r("wide-texts");
  const char* anchors[] = {"top-left", "top-center", "top-right", "center-left", "center", "center-right", "bottom-left", "bottom-center", "bottom-right"};
  std::string layers;
  for (int i = 0; i < 9; ++i) {
    if (i) layers += ",";
    const int y = 14 + i * 25;
    layers += text("w" + num(i), 120, y, "wide text layer number " + num(i) + " is far past the screen {w.u}", 12 + 2 * (i % 3),
                   bind(lin("x", "w.v", 0, 1, -100, 300)), anchors[i], "#" + std::string(i % 2 ? "ffd080" : "80d0ff") + "");
  }
  r.load(2, layers);
  r.frame(0);
  const char* xs[] = {"0.5", "0", "1", "0.2", "0.9", "0.5"};
  uint32_t now = 100;
  for (const char* v : xs) { r.values({{"w.v", v}, {"w.u", now % 2000 ? "A" : "B"}}); r.frame(now); now += 100; }
  r.values({{"w.v", "0.5"}, {"w.u", "a much longer data value that cuts"}}); r.frame(now);
  r.finish();
}

// A text layer that moves in y and x and changes its text, so the old and the new box must both be repainted.
void movingText() {
  Recorder r("moving-text");
  r.load(1, text("m", 30, 30, "move {w.u}", 24, bind(lin("x", "w.v", 0, 100, 0, 170) + "," + lin("y", "w.v", 0, 100, 0, 200))) + "," +
            rect("under", 60, 60, 120, 120, ",\"cornerRadius\":8") + "," + circle("bg", 120, 120, 70));
  r.frame(0);
  const char* vs[] = {"0", "25", "50", "75", "100", "60", "10", "0"};
  uint32_t now = 100;
  int i = 0;
  for (const char* v : vs) { r.values({{"w.v", v}, {"w.u", i % 2 ? "this is longer" : "x"}}); r.frame(now); now += 100; ++i; }
  r.finish();
}

// A theme with 32 layers of mixed kinds, some of them moving.
void thirtyTwoLayers() {
  Recorder r("thirty-two-layers");
  std::string layers;
  for (int i = 0; i < 32; ++i) {
    if (i) layers += ",";
    const std::string id = "l" + num(i);
    const int x = (i * 37) % 200, y = (i * 29) % 200;
    switch (i % 8) {
      case 0: layers += text(id, x, y, "layer " + num(i) + " {w.v}", 8 + (i % 4) * 4); break;
      case 1: layers += rect(id, x, y, 20 + i, 12 + i); break;
      case 2: layers += circle(id, x + 20, y + 20, 8 + i % 7); break;
      case 3: layers += line(id, x, y, x + 30, y + 20 + i); break;
      case 4: layers += anim(id, x, y, 16, 16, 3, 3 + i % 5, i % 3 != 0); break;
      case 5: layers += text(id, x, y, "scrolling text number " + num(i), 12, scroll(50, 10 + i, i % 2 ? "bounce" : "loop")); break;
      case 6: layers += rect(id, x, y, 24, 24, bind(lin("x", "w.v", 0, 10, x, x + 30) + "," + lin("height", "w.v", 0, 10, 4, 40))); break;
      default: layers += image(id, x, y); break;
    }
  }
  r.load(1, layers);
  r.frame(0);
  for (int step = 1; step <= 9; ++step) {
    if (step % 3 == 0) r.values({{"w.v", num(step)}, {"w.u", "u"}});
    r.frame(uint32_t(step) * 450);
  }
  r.finish();
}

// A package font: its text is as wide as its advances, static, scrolling and moved.
void packageFont() {
  Recorder r("package-font");
  Theme theme;
  std::string error;
  const std::string layers =
    text("a", 10, 10, "Font text {w.v}", 8) + "," + text("b", 10, 60, "scrolls along a package font line", 8, scroll(90, 30, "loop")) + "," +
    text("c", 230, 120, "right end", 8, bind(lin("y", "w.v", 0, 100, 100, 180)), "top-right");
  assert(parseTheme(manifest(2, layers), theme, error));
  // What Package::load does for a font: the advances, and the line height as the layers' size.
  theme.fonts.emplace_back();
  theme.fonts[0].name = "f";
  theme.fonts[0].first = 32;
  theme.fonts[0].fallback = '?';
  for (int i = 0; i < 95; ++i) theme.fonts[0].advances.push_back(uint8_t(5 + (i * 7) % 6));
  for (Layer& l : theme.layers) { l.font = 1; l.size = 14; }
  r.install(theme);
  r.frame(0);
  r.frame(700);
  r.values({{"w.v", "50"}, {"w.u", "x"}}); r.frame(1400);
  r.frame(2600);
  r.values({{"w.v", "100"}, {"w.u", "x"}}); r.frame(3000);
  r.frame(5200);
  r.finish();
}

// Pictures that overlap, move and change frame under a text layer.
void pictures() {
  Recorder r("pictures");
  r.load(2, image("back", 20, 20) + "," + image("front", 35, 30, bind(lin("x", "w.v", 0, 10, 35, 120))) + "," +
            anim("spin", 50, 50, 40, 40, 4, 6, true) + "," + text("over", 40, 60, "over {w.v}", 16) + "," + image("last", 150, 150));
  r.frame(0);
  r.frame(400);
  r.values({{"w.v", "5"}, {"w.u", "0"}}); r.frame(900);
  r.frame(1300);
  r.values({{"w.v", "10"}, {"w.u", "0"}}); r.frame(1700);
  r.finish();
}

// A running engine is given a second theme: nothing of the first one shows, and the first frame is a full repaint.
void reload() {
  Recorder r("reload");
  r.load(1, text("first", 5, 5, "first theme {w.v}", 16, scroll(80, 30, "loop")) + "," + rect("box", 20, 100, 60, 60) + "," +
            anim("an", 100, 100, 20, 20, 3, 5, true));
  r.values({{"w.v", "9"}, {"w.u", "z"}});
  r.frame(0);
  r.frame(900);
  r.frame(2500);
  Theme second;
  std::string error;
  assert(parseTheme(manifest(1, text("second", 5, 100, "second {w.u}", 24) + "," + circle("dot", 120, 40, 20)), second, error));
  r.install(second);
  r.frame(2600);
  r.frame(3000);
  r.values({{"w.v", "1"}, {"w.u", "ok"}}); r.frame(3100);
  r.engine.invalidate();
  r.frame(3200);
  r.finish();
}

// Texts wider than 16 bits: 25 data tokens, each a value of 31 characters, at the largest size are over 56,000 pixels wide
// (a package font's glyph is up to 120 wide: over 90,000). Left, centre and right anchored, then moved and shortened. The
// engine's box for such a layer may be cut (it is kept in 16 bits); what is drawn must not change. (Added to this test
// after the first twelve scenarios; its hashes too are those of the engine of d98a7172.)
void hugeTexts() {
  Recorder r("huge-texts");
  std::string value;
  for (int i = 0; i < 25; ++i) value += "{w.v}";
  value += "abc";
  Theme theme;
  std::string error;
  const std::string moved = bind(lin("x", "w.u", 0, 100, -200, 400));
  const std::string layers =
    text("L", 10, 0, value, 96, moved, "top-left", "#ffffff") + "," + text("C", 120, 70, value, 96, moved, "top-center", "#ff8080") + "," +
    text("R", 230, 140, value, 96, moved, "top-right", "#80ff80") + "," + text("F", 200, 210, value, 8, moved, "top-right", "#8080ff") + "," +
    text("S", 5, 5, "small {w.v}", 8);
  assert(parseTheme(manifest(1, layers), theme, error));
  theme.fonts.emplace_back();
  theme.fonts[0].name = "wide";
  theme.fonts[0].first = 32;
  theme.fonts[0].fallback = '?';
  theme.fonts[0].advances.assign(95, 120);
  theme.layers[3].font = 1;
  theme.layers[3].size = 20;
  r.install(theme);
  r.frame(0);
  r.values({{"w.v", "0123456789abcdefghijklmnopqrstu"}, {"w.u", "50"}}); r.frame(100);
  r.values({{"w.v", "ZYXWVUTSRQPONMLKJIHGFEDCBA98765"}, {"w.u", "50"}}); r.frame(200);
  r.values({{"w.v", "ZYXWVUTSRQPONMLKJIHGFEDCBA98765"}, {"w.u", "0"}}); r.frame(300);
  r.values({{"w.v", "ZYXWVUTSRQPONMLKJIHGFEDCBA98765"}, {"w.u", "100"}}); r.frame(400);
  r.values({{"w.v", "ZYXWVUTSRQPONMLKJIHGFEDCBA98765"}, {"w.u", "27"}}); r.frame(500);
  r.values({{"w.v", "ab"}, {"w.u", "27"}}); r.frame(600);
  r.values({{"w.v", "0123456789abcdefghijklmnopqrstu"}, {"w.u", "90"}}); r.frame(700);
  r.values({{"w.v", "--"}, {"w.u", "10"}}); r.frame(800);
  r.finish();
}

}  // namespace

int main(int argc, char** argv) {
  printMode = argc > 1 && std::strcmp(argv[1], "--print") == 0;
  if (printMode) std::printf("const Expected kExpected[] = {\n");
  clockAndData();
  scrolling();
  scrollRestarts();
  animations();
  boundLimits();
  shapes();
  showRules();
  languages();
  wideTexts();
  movingText();
  thirtyTwoLayers();
  packageFont();
  pictures();
  reload();
  hugeTexts();
  if (printMode) { std::printf("};\n"); return failures ? 1 : 0; }
  if (failures) { std::cerr << "state frames: " << failures << " failures\n"; return 1; }
  std::cout << "state frames tests passed: " << scenarios << " scenarios, " << frames << " frames\n";
  return 0;
}

namespace {
// Recorded from the engine of d98a7172 (`--print`); the same on every later commit of the series.
const Expected kExpected[] = {
  {"clock-and-data", {0x59baf5ecu, 0x75aaa8d4u, 0x4e4d1254u, 0x6ab2b7fau, 0x062fad23u, 0x424be3c7u, 0x8fa572f8u, 0xc74ec6dfu, 0x2db5be76u, 0xc146e20du, 0x5f05501du}},
  {"scrolling", {0xab46d79cu, 0x7f821e56u, 0x33dc024cu, 0xf96c0f20u, 0xe4d9583cu, 0x8f1423e3u, 0x02a5773fu, 0xf4bd2688u, 0x5b7ac3bcu, 0xb0646cd7u, 0x670774b7u, 0xa631a234u, 0x59ead073u, 0x5cb48893u, 0x949312c4u, 0x57c98bb2u, 0x8fa883b0u, 0x5378ca5cu}},
  {"scroll-restarts", {0x1b909a8cu, 0x48f9b1a4u, 0xb8ac8a78u, 0x1527bb24u, 0xd5215112u, 0x43bf4a6au, 0x630f25c2u, 0x7017af36u, 0x8013640au, 0x3930d182u, 0x01bd5afeu}},
  {"animations", {0xcb5b3d29u, 0xcbda1ce6u, 0xf273efd9u, 0x5a22bb3du, 0xf9f273cau, 0xb19b580du, 0x305f3290u, 0x98464f18u, 0x3e41bb58u, 0xe85a7dabu, 0x0db0b819u, 0x4bb7728eu, 0xd5872ca6u, 0x758aa606u}},
  {"bound-limits", {0x0f823763u, 0xd1bc5f68u, 0xb6272b63u, 0xee2fc83fu, 0xa8960eb5u, 0xb48babbdu, 0x138477acu, 0x4d76f955u, 0x79d98f51u, 0xee2fc83fu, 0x138477acu, 0xee2fc83fu, 0x9774473du, 0xc8c341ecu}},
  {"shapes", {0xdac9cb22u, 0xc7576ff6u, 0x44591143u, 0x0cbc3001u, 0x464281c5u, 0x3b6d6bcbu, 0xe8c30bb2u}},
  {"show-rules", {0x25c686fbu, 0x918e41afu, 0xf61545b1u, 0xf561f25fu, 0x8ee2c27bu, 0x649ee9d8u, 0x173c5ad7u, 0x3d26007cu}},
  {"languages", {0xbfac0774u, 0xe95a5a14u, 0x93d9a4aau, 0xdb4bd43au, 0x2392d20eu, 0xa1a51b72u, 0xddbe3fc2u, 0x220f1b52u, 0xffa044c5u}},
  {"wide-texts", {0x445ce893u, 0x7b743b4au, 0xdfda80bdu, 0x3c742bfdu, 0x093c5df5u, 0xd8fc3505u, 0x276ef8e2u, 0xe3e65ef6u}},
  {"moving-text", {0xe93a6a63u, 0xfc6cb4dau, 0x8f88a13du, 0x9b3e2b35u, 0xb615579fu, 0x892fca48u, 0x88adfbc7u, 0xd0f5ec12u, 0xc1d40d33u}},
  {"thirty-two-layers", {0xe9b28432u, 0x864cafc5u, 0x16dacb84u, 0xd25153b6u, 0xf6cc4b7bu, 0x1a10f6feu, 0x28434791u, 0x901272d7u, 0x12e19735u, 0x6367e824u}},
  {"package-font", {0xf9b463e3u, 0x97291684u, 0x656d424cu, 0xc8af942cu, 0xb4f4327au, 0x1a49ac8au}},
  {"pictures", {0x0e0aa8c1u, 0x56033b4cu, 0xdf67b177u, 0xc8ed0f36u, 0x61a01abeu}},
  {"reload", {0xc5db3b4du, 0x80a0fd48u, 0xde802b6cu, 0x3cc0c270u, 0xe804b51bu, 0x95e3644bu, 0xfe058ed8u}},
  {"huge-texts", {0x10ef9d5bu, 0x13b78573u, 0x158bac1cu, 0xdc61f27cu, 0x47cba6efu, 0x3f3d04bcu, 0x213f2ff6u, 0xae1e8541u, 0xffcff507u}},
};
const size_t kExpectedCount = sizeof(kExpected) / sizeof(kExpected[0]);
}
