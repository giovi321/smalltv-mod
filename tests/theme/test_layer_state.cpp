// What a running theme keeps for each layer (issue #183, PR 2): the text of a text layer and the schedule of a scrolling
// text layer live in lists that have an entry only for those layers, and a layer finds its entry by a slot number. These
// cases hold what that must not change: every layer keeps its own text and its own schedule, a layer without either reads
// as empty and at rest, and a new theme starts from nothing.
#include "ThemeEngine.h"
#include <cassert>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>
using namespace smalltv;

// A check that fails is counted and reported; main() fails at the end, so one run shows every failing check.
static int checks = 0, failures = 0;
static void expectInt(const char* what, long got, long want) {
  ++checks;
  if (got != want) {
    std::fprintf(stderr, "%s: got %ld, expected %ld\n", what, got, want);
    ++failures;
  }
}
static void expectAtMost(const char* what, long got, long limit) {
  ++checks;
  if (got > limit) {
    std::fprintf(stderr, "%s: got %ld, expected at most %ld\n", what, got, limit);
    ++failures;
  }
}
static void expectText(const char* what, const std::string& got, const std::string& want) {
  ++checks;
  if (got != want) {
    std::fprintf(stderr, "%s: got \"%s\", expected \"%s\"\n", what, got.c_str(), want.c_str());
    ++failures;
  }
}

static std::string manifest(const std::string& layers) {
  return "{\"spec\":1,\"theme\":{\"id\":\"t\",\"name\":\"T\",\"author\":\"A\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"layers\":[" + layers + "]}";
}
static std::string text(const std::string& id, int y, const std::string& value, const std::string& scroll = "") {
  return "{\"id\":\"" + id + "\",\"type\":\"text\",\"x\":4,\"y\":" + std::to_string(y) + ",\"value\":\"" + value +
    "\",\"size\":16,\"color\":\"#ffffff\"" + scroll + "}";
}
static std::string loopScroll(int width, int speed, int pause, int gap) {
  return ",\"scroll\":{\"width\":" + std::to_string(width) + ",\"speed\":" + std::to_string(speed) + ",\"mode\":\"loop\",\"pause\":" +
    std::to_string(pause) + ",\"gap\":" + std::to_string(gap) + "}";
}
static std::string bounceScroll(int width, int speed, int pause) {
  return ",\"scroll\":{\"width\":" + std::to_string(width) + ",\"speed\":" + std::to_string(speed) + ",\"mode\":\"bounce\",\"pause\":" +
    std::to_string(pause) + "}";
}
static std::string shape(const std::string& id, int y) {
  return "{\"id\":\"" + id + "\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":4,\"y\":" + std::to_string(y) +
    ",\"width\":10,\"height\":10,\"fill\":\"#ff0000\"}";
}
static Theme parse(const std::string& layers) {
  Theme theme;
  std::string error;
  if (!parseTheme(manifest(layers), theme, error)) { std::cerr << error << "\n"; assert(false); }
  return theme;
}
static bool sameSchedule(const Engine& a, size_t i, const Engine& b, size_t j) {
  const auto x = a.states()[i], y = b.states()[j];
  return x.scrollOffset == y.scrollOffset && x.scrollDirection == y.scrollDirection && x.scrollPhase == y.scrollPhase &&
    x.scrollLastMs == y.scrollLastMs && x.scrollPauseUntil == y.scrollPauseUntil;
}

// Two scrolling layers with a plain text layer between them: each keeps its own schedule (compared with the same layer
// alone in a theme, at every step), the middle one has none and keeps its text.
static void testSchedulesAreOwn() {
  const std::string a = text("a", 0, "ABCDEFGHIJKLMNOPQRSTUVWXYZ", loopScroll(60, 20, 500, 10));
  const std::string mid = text("m", 30, "plain");
  const std::string b = text("b", 60, "0123456789abcdefghij", bounceScroll(50, 15, 400));
  Engine all, onlyA, onlyB;
  all.setTheme(parse(a + "," + mid + "," + b), 0);
  onlyA.setTheme(parse(a), 0);
  onlyB.setTheme(parse(b), 0);
  const uint32_t times[] = {0, 400, 800, 1300, 1800, 2400, 3000, 3700, 4400, 5200, 6000, 7000, 8000, 9500};
  bool moved = false;
  for (uint32_t t : times) {
    all.update(t, nullptr);
    onlyA.update(t, nullptr);
    onlyB.update(t, nullptr);
    expectInt("layer 0 offset", all.states()[0].scrollOffset, onlyA.states()[0].scrollOffset);
    expectInt("layer 2 offset", all.states()[2].scrollOffset, onlyB.states()[0].scrollOffset);
    ++checks;
    if (!sameSchedule(all, 0, onlyA, 0)) { std::fprintf(stderr, "t=%u: layer 0 has not the schedule of the same layer alone\n", t); ++failures; }
    if (!sameSchedule(all, 2, onlyB, 0)) { std::fprintf(stderr, "t=%u: layer 2 has not the schedule of the same layer alone\n", t); ++failures; }
    if (all.states()[0].scrollOffset != all.states()[2].scrollOffset) moved = true;
    // The middle layer has no schedule: at rest.
    expectInt("middle offset", all.states()[1].scrollOffset, 0);
    expectInt("middle direction", all.states()[1].scrollDirection, -1);
    expectInt("middle phase", long(all.states()[1].scrollPhase), 0);
    expectInt("middle last", long(all.states()[1].scrollLastMs), 0);
    expectInt("middle pause", long(all.states()[1].scrollPauseUntil), 0);
    expectText("middle text", all.states()[1].text, "plain");
    expectText("layer 0 text", all.states()[0].text, "ABCDEFGHIJKLMNOPQRSTUVWXYZ");
    expectText("layer 2 text", all.states()[2].text, "0123456789abcdefghij");
  }
  ++checks;
  assert(moved);   // the two schedules really differ, or the comparison above would prove nothing
  // The bounce layer reached its far edge and turned back; the loop layer never has a direction but -1.
  expectInt("loop direction", all.states()[0].scrollDirection, -1);
}

// A layer with no text and no schedule reads as empty and at rest.
static void testViewOfLayerWithoutEntries() {
  Engine e;
  e.setTheme(parse(shape("s", 0) + "," + text("t", 20, "hello")), 0);
  e.update(0, nullptr);
  expectInt("states", long(e.states().size()), 2);
  expectText("shape text", e.states()[0].text, "");
  expectInt("shape offset", e.states()[0].scrollOffset, 0);
  expectInt("shape direction", e.states()[0].scrollDirection, -1);
  expectInt("shape phase", long(e.states()[0].scrollPhase), 0);
  expectInt("shape last", long(e.states()[0].scrollLastMs), 0);
  expectInt("shape pause", long(e.states()[0].scrollPauseUntil), 0);
  expectText("text text", e.states()[1].text, "hello");
  expectInt("text offset", e.states()[1].scrollOffset, 0);
  expectInt("text direction", e.states()[1].scrollDirection, -1);
}

// The lists have an entry only for the layers that need one.
static void testListSizes() {
  std::string layers;
  for (int i = 0; i < 20; ++i) layers += (i ? "," : "") + shape("s" + std::to_string(i), i * 10);
  Engine few;
  few.setTheme(parse(layers + "," + text("a", 210, "first") + "," + text("b", 226, "second")), 0);
  few.update(0, nullptr);
  expectInt("22 layers, texts", long(few.textCount()), 2);
  expectInt("22 layers, schedules", long(few.scrollCount()), 0);
  expectInt("22 layers, states", long(few.states().size()), 22);
  expectText("text of layer 20", few.states()[20].text, "first");
  expectText("text of layer 21", few.states()[21].text, "second");
  Engine none;
  none.setTheme(parse(layers), 0);
  none.update(0, nullptr);
  expectInt("shapes only, texts", long(none.textCount()), 0);
  expectInt("shapes only, schedules", long(none.scrollCount()), 0);
  // Five text layers, two of them scrolling: five strings and two schedules, each found through its own layer.
  Engine mixed;
  mixed.setTheme(parse(text("t0", 0, "zero") + "," + text("t1", 20, "one is long enough to scroll", loopScroll(40, 30, 200, 6)) + "," +
                       shape("sh", 40) + "," + text("t3", 60, "three") + "," +
                       text("t4", 80, "four is long enough to scroll too", bounceScroll(40, 30, 200))), 0);
  mixed.update(0, nullptr);
  expectInt("mixed, texts", long(mixed.textCount()), 4);
  expectInt("mixed, schedules", long(mixed.scrollCount()), 2);
  expectText("mixed text 0", mixed.states()[0].text, "zero");
  expectText("mixed text 1", mixed.states()[1].text, "one is long enough to scroll");
  expectText("mixed text 2", mixed.states()[2].text, "");
  expectText("mixed text 3", mixed.states()[3].text, "three");
  expectText("mixed text 4", mixed.states()[4].text, "four is long enough to scroll too");
}

// A reload shows nothing of the old theme: no text, no schedule, not in the lists and not through the view.
static void testReload() {
  Engine e;
  e.setTheme(parse(text("a", 0, "old alpha text that scrolls", loopScroll(40, 30, 100, 6)) + "," + text("b", 20, "old bravo") + "," +
                   text("c", 40, "old charlie text that bounces", bounceScroll(40, 30, 100))), 0);
  e.update(0, nullptr);
  e.update(1500, nullptr);
  expectInt("old texts", long(e.textCount()), 3);
  expectInt("old schedules", long(e.scrollCount()), 2);
  assert(e.states()[0].scrollOffset != 0 || e.states()[2].scrollOffset != 0);   // the old schedules had moved
  // A theme with a shape and one plain text: the lists shrink, and nothing of the old ones is left.
  e.setTheme(parse(shape("s", 0) + "," + text("n", 20, "new")), 5000);
  expectInt("states after reload", long(e.states().size()), 2);
  expectInt("texts after reload", long(e.textCount()), 1);
  expectInt("schedules after reload", long(e.scrollCount()), 0);
  expectText("shape text before the first update", e.states()[0].text, "");
  expectText("text before the first update", e.states()[1].text, "");   // the first update() expands it
  e.update(5000, nullptr);
  expectText("shape text", e.states()[0].text, "");
  expectText("new text", e.states()[1].text, "new");
  expectInt("offset", e.states()[1].scrollOffset, 0);
  expectInt("direction", e.states()[1].scrollDirection, -1);
  // And with no text layer at all.
  e.setTheme(parse(shape("s", 0)), 6000);
  e.update(6000, nullptr);
  expectInt("texts, shapes only", long(e.textCount()), 0);
  expectText("no text", e.states()[0].text, "");
  // Back to a scrolling text: its schedule starts at rest, not where the old one was.
  e.setTheme(parse(text("a", 0, "old alpha text that scrolls", loopScroll(40, 30, 100, 6))), 7000);
  expectInt("fresh offset", e.states()[0].scrollOffset, 0);
  expectInt("fresh phase", long(e.states()[0].scrollPhase), 0);
  expectInt("fresh direction", e.states()[0].scrollDirection, -1);
  e.update(7000, nullptr);
  expectInt("fresh pause", long(e.states()[0].scrollPauseUntil), 7100);
}

// ---- The resolved sizes are bytes (PR 2) -----------------------------------------------------------------------
//
// A layer's resolved width, height, radius, corner radius, size, stroke width and scroll viewport and speed are never
// above 240 (the parser and the binding clamp see to it), so each is one byte. These cases hold the largest value of
// each, through the parser and through a binding, and what a number that does not fit becomes: it saturates, never wraps.

static std::string version2(const std::string& layers, const std::string& data = "") {
  return "{\"spec\":2,\"theme\":{\"id\":\"t\",\"name\":\"T\",\"author\":\"A\",\"version\":\"1\"},\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"}," +
    data + "\"layers\":[" + layers + "]}";
}
static const char* const kData = "\"data\":[{\"id\":\"w\",\"url\":\"http://example.test/a.json\",\"interval\":60,\"fields\":[{\"id\":\"v\",\"path\":\"v\"}]}],";
static Theme parse2(const std::string& layers, bool data = false) {
  Theme theme;
  std::string error;
  if (!parseTheme(version2(layers, data ? kData : ""), theme, error)) { std::cerr << error << "\n"; assert(false); }
  return theme;
}
static std::string bindLinear(const std::string& property, int lo, int hi) {
  return ",\"bind\":{\"" + property + "\":{\"source\":\"w.v\",\"input\":[0,1],\"output\":[" + std::to_string(lo) + "," + std::to_string(hi) + "],\"clamp\":false}}";
}
static ResolvedLayer resolvedWith(const std::string& layer, const std::string& value) {
  Engine e;
  e.setTheme(parse2(layer, true), 0);
  e.setValues({{"w.v", value}});
  e.update(0, nullptr);
  return e.states()[0].resolved;
}
static const std::string kRect240 = "{\"id\":\"r\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":0,\"y\":0,\"width\":240,\"height\":240,\"cornerRadius\":120,\"fill\":\"#ff0000\",\"strokeWidth\":32,\"stroke\":\"#00ff00\"";

static void testLargestValues() {
  // From the manifest: the parser's own limits.
  const ResolvedLayer rect = resolvedWith(kRect240 + "}", "0");
  expectInt("rectangle width", rect.width, 240);
  expectInt("rectangle height", rect.height, 240);
  expectInt("rectangle corner radius", rect.cornerRadius, 120);
  expectInt("rectangle stroke width", rect.strokeWidth, 32);
  const ResolvedLayer circle = resolvedWith("{\"id\":\"c\",\"type\":\"shape\",\"shape\":\"circle\",\"x\":0,\"y\":0,\"radius\":240,\"fill\":\"#ff0000\"}", "0");
  expectInt("circle radius", circle.radius, 240);
  const ResolvedLayer text = resolvedWith("{\"id\":\"t\",\"type\":\"text\",\"x\":0,\"y\":0,\"value\":\"x\",\"size\":96,\"color\":\"#ffffff\",\"scroll\":{\"width\":240,\"speed\":240,\"mode\":\"loop\"}}", "0");
  expectInt("text size", text.size, 96);
  expectInt("scroll width", text.scrollWidth, 240);
  expectInt("scroll speed", text.scrollSpeed, 240);
  const ResolvedLayer hand = resolvedWith("{\"id\":\"h\",\"type\":\"shape\",\"shape\":\"hand\",\"x\":0,\"y\":0,\"length\":240,\"tail\":240,\"angle\":-360,\"stroke\":\"#ffffff\",\"strokeWidth\":32}", "0");
  expectInt("hand length", hand.radius, 240);
  expectInt("hand tail", hand.cornerRadius, 240);
  expectInt("hand angle", hand.x2, -360);   // an angle is 16 bits, as are x, y and y2
  expectInt("hand stroke width", hand.strokeWidth, 32);
  const ResolvedLayer arc = resolvedWith("{\"id\":\"a\",\"type\":\"shape\",\"shape\":\"arc\",\"x\":479,\"y\":-240,\"radius\":240,\"start\":360,\"sweep\":-360,\"stroke\":\"#ffffff\"}", "0");
  expectInt("arc radius", arc.radius, 240);
  expectInt("arc x", arc.x, 479);
  expectInt("arc y", arc.y, -240);
  expectInt("arc start", arc.x2, 360);
  expectInt("arc sweep", arc.y2, -360);
  // The default of a size and a stroke width that the manifest leaves out.
  const ResolvedLayer line = resolvedWith("{\"id\":\"l\",\"type\":\"shape\",\"shape\":\"line\",\"x\":1,\"y\":2,\"x2\":3,\"y2\":4,\"stroke\":\"#ffffff\"}", "0");
  expectInt("line stroke width", line.strokeWidth, 1);
}

// A binding fed a value far past its limit comes out at the limit of the property, never wrapped.
static int pick(const ResolvedLayer& r, const std::string& property) {
  return property == "width" ? r.width : property == "height" ? r.height : property == "radius" ? r.radius :
    property == "cornerRadius" ? r.cornerRadius : property == "size" ? r.size : property == "strokeWidth" ? r.strokeWidth :
    property == "scroll.width" ? r.scrollWidth : r.scrollSpeed;
}
static void testBindingsAtTheirLimits() {
  struct Case { const char* name; std::string layer; std::string property; int lo, hi; };
  const std::string rect = "{\"id\":\"r\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":0,\"y\":0,\"width\":240,\"height\":240,\"fill\":\"#ff0000\"";
  const std::string circle = "{\"id\":\"c\",\"type\":\"shape\",\"shape\":\"circle\",\"x\":0,\"y\":0,\"radius\":240,\"fill\":\"#ff0000\"";
  const std::string text = "{\"id\":\"t\",\"type\":\"text\",\"x\":0,\"y\":0,\"value\":\"x\",\"size\":16,\"color\":\"#ffffff\"";
  const std::string scrolling = "{\"id\":\"s\",\"type\":\"text\",\"x\":0,\"y\":0,\"value\":\"x\",\"size\":16,\"color\":\"#ffffff\",\"scroll\":{\"width\":50,\"speed\":50,\"mode\":\"loop\"}";
  const Case cases[] = {
    {"width", rect, "width", 0, 240}, {"height", rect, "height", 0, 240}, {"radius", circle, "radius", 0, 240},
    {"corner radius", kRect240, "cornerRadius", 0, 120}, {"size", text, "size", 8, 96}, {"stroke width", circle, "strokeWidth", 1, 32},
    {"scroll width", scrolling, "scroll.width", 1, 240}, {"scroll speed", scrolling, "scroll.speed", 1, 240},
  };
  for (const Case& c : cases) {
    const std::string layer = c.layer + bindLinear(c.property, c.lo, c.hi) + "}";
    for (const char* huge : {"1000000", "100000000000"}) {
      const std::string name = std::string(c.name) + " bound to " + huge;
      expectInt((name + ", far above").c_str(), pick(resolvedWith(layer, huge), c.property), c.hi);
      expectInt((name + ", far below").c_str(), pick(resolvedWith(layer, std::string("-") + huge), c.property), c.lo);
    }
    // The two ends of the map itself.
    expectInt((std::string(c.name) + " at the top").c_str(), pick(resolvedWith(layer, "1"), c.property), c.hi);
    expectInt((std::string(c.name) + " at the bottom").c_str(), pick(resolvedWith(layer, "0"), c.property), c.lo);
  }
}

// A Layer built by hand (not by the parser) may hold a size that does not fit a byte: it saturates at 255, and a negative
// one at 0, and never wraps (1000 would be 232 as a wrapped byte, 256 would be 0).
static void testHandBuiltLayersSaturate() {
  Theme theme = parse2("{\"id\":\"r\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":0,\"y\":0,\"width\":10,\"height\":10,\"fill\":\"#ff0000\"},"
                       "{\"id\":\"t\",\"type\":\"text\",\"x\":0,\"y\":0,\"value\":\"x\",\"size\":16,\"color\":\"#ffffff\",\"scroll\":{\"width\":50,\"speed\":50,\"mode\":\"loop\"}}");
  Layer& rect = theme.layers[0];
  rect.width = 1000; rect.height = 256; rect.radius = 255; rect.cornerRadius = -5; rect.strokeWidth = 32767;
  Layer& text = theme.layers[1];
  text.size = 300; text.scroll.width = -1000; text.scroll.speed = 511;
  Engine e;
  e.setTheme(theme, 0);
  const ResolvedLayer r = e.states()[0].resolved, t = e.states()[1].resolved;
  expectInt("width 1000", r.width, 255);
  expectInt("height 256", r.height, 255);
  expectInt("radius 255", r.radius, 255);
  expectInt("corner radius -5", r.cornerRadius, 0);
  expectInt("stroke width 32767", r.strokeWidth, 255);
  expectInt("size 300", t.size, 255);
  expectInt("scroll width -1000", t.scrollWidth, 0);
  expectInt("scroll speed 511", t.scrollSpeed, 255);
  // What a package font gives a text layer: a size of 0..255 (the font's line height), which a byte holds.
  Theme font = parse2("{\"id\":\"t\",\"type\":\"text\",\"x\":0,\"y\":0,\"value\":\"x\",\"size\":16,\"color\":\"#ffffff\"}");
  font.layers[0].size = 255;
  Engine f;
  f.setTheme(font, 0);
  expectInt("package font size 255", f.states()[0].resolved.size, 255);
}

// A rectangle's corner radius is cut to half its smaller side after the bindings, as before.
static void testCornerClampAfterBindings() {
  const std::string rect = "{\"id\":\"r\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":0,\"y\":0,\"width\":100,\"height\":100,\"cornerRadius\":60,\"fill\":\"#ff0000\"";
  expectInt("static corner radius 60 on 100 x 100", resolvedWith(rect + "}", "0").cornerRadius, 50);
  expectInt("bound width 10", resolvedWith(rect + bindLinear("width", 0, 240) + "}", "0.0416666").cornerRadius, 5);
  expectInt("bound width 11 (odd)", resolvedWith(rect + bindLinear("width", 0, 240) + "}", "0.0458333").cornerRadius, 5);
  expectInt("bound width 0", resolvedWith(rect + bindLinear("width", 0, 240) + "}", "0").cornerRadius, 0);
  expectInt("bound height 30", resolvedWith(rect + bindLinear("height", 0, 240) + "}", "0.125").cornerRadius, 15);
}

// ---- The repaint box is four 16-bit numbers (PR 2) ------------------------------------------------------------
//
// Every layer keeps the box it last painted. A box of every shape fits 16 bits (positions are -240 to 479 and shapes
// are at most a few hundred pixels wide), but a text can be wider: 25 data tokens of 31 characters at size 96 are over
// 56,000 pixels. The box then is cut to a window of -16384 to 16383 on each axis. The window holds the whole canvas, so
// the part of the box that matters, the part inside 0..240, is what it was, whichever side the text is anchored on; and
// a box never wraps.

static bool sameRect(const Rect& a, const Rect& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }
static void expectRect(const char* what, const Rect& got, const Rect& want) {
  ++checks;
  if (!sameRect(got, want)) {
    std::fprintf(stderr, "%s: got (%d,%d,%d,%d), expected (%d,%d,%d,%d)\n", what, got.x, got.y, got.w, got.h, want.x, want.y, want.w, want.h);
    ++failures;
  }
}
static const Rect canvas(0, 0, 240, 240);

static void testBoxRepresentation() {
  expectInt("sizeof(Box)", long(sizeof(Box)), 8);
  expectInt("sizeof a Box number", long(sizeof(Box().x)), 2);
  // Everything a window holds is kept as it is.
  for (int x : {-16384, -240, -1, 0, 1, 239, 479, 1000, 16000})
    for (int w : {0, 1, 100, 240, 720, 16000}) {
      const Rect r(x, x / 4, w, w / 3 + 1);
      if (x + w > 16383) continue;
      expectRect("a box inside the window", Box::from(r).rect(), r);
    }
  expectRect("an empty box keeps its place", Box::from(Rect(5, 6, 0, 0)).rect(), Rect(5, 6, 0, 0));
  // A rectangle at the largest and the smallest 16-bit position does not wrap into the canvas.
  expectInt("a box at 32767 meets the canvas", intersect(Box::from(Rect(32767, 10, 5, 5)).rect(), canvas).empty() ? 0 : 1, 0);
  expectInt("a box at -32768 meets the canvas", intersect(Box::from(Rect(-32768, 0, 5, 5)).rect(), canvas).empty() ? 0 : 1, 0);
  expectInt("a box at 32767 is not at a negative place", Box::from(Rect(32767, 10, 5, 5)).x >= 0 ? 1 : 0, 1);
  expectInt("a box at -32768 is not at a positive place", Box::from(Rect(-32768, 0, 5, 5)).x <= 0 ? 1 : 0, 1);
  // A wide box keeps what it covers of the canvas: anchored left, in the centre and on the right (the numbers are the
  // ones the engine makes of a text 56,016 pixels wide at x 10, 120 and 230), and with a size beyond a 16-bit width.
  expectRect("left-anchored, 56016 wide", intersect(Box::from(Rect(10, 0, 56016, 96)).rect(), canvas), Rect(10, 0, 230, 96));
  expectRect("centre-anchored, 56016 wide", intersect(Box::from(Rect(120 - 28008, 70, 56016, 96)).rect(), canvas), Rect(0, 70, 240, 96));
  expectRect("right-anchored, 56016 wide", intersect(Box::from(Rect(230 - 56016, 140, 56016, 96)).rect(), canvas), Rect(0, 140, 230, 96));
  expectRect("right-anchored, 105360 wide", intersect(Box::from(Rect(479 - 105360, 0, 105360, 20)).rect(), canvas), Rect(0, 0, 240, 20));
  expectRect("from -32768 over the canvas", intersect(Box::from(Rect(-32768, 0, 40000, 10)).rect(), canvas), Rect(0, 0, 240, 10));
  expectRect("from -100000 to 100000", intersect(Box::from(Rect(-100000, 0, 200000, 10)).rect(), canvas), Rect(0, 0, 240, 10));
  expectRect("from 200 to 100200", intersect(Box::from(Rect(200, 0, 100000, 10)).rect(), canvas), Rect(200, 0, 40, 10));
  // Whatever the input, the stored numbers are 16 bits and the width is not negative.
  for (const Rect& r : {Rect(-100000, -5, 300000, 70000), Rect(40000, 0, 70000, 10), Rect(-40000, 0, 10, 10), Rect(0, 0, 100000, 100000)}) {
    const Box box = Box::from(r);
    ++checks;
    const long left = box.x, right = long(box.x) + box.w, top = box.y, bottom = long(box.y) + box.h;
    if (box.w < 0 || box.h < 0 || left < -16384 || right > 16383 || top < -16384 || bottom > 16383) {
      std::fprintf(stderr, "a box of (%d,%d,%d,%d) is (%d,%d,%d,%d)\n", r.x, r.y, r.w, r.h, box.x, box.y, box.w, box.h);
      ++failures;
    }
  }
}

// A text layer that is very wide: its box has no number above 16 bits, and it covers what the text covers of the canvas.
static void testWideTextBoxes() {
  std::string value;
  for (int i = 0; i < 25; ++i) value += "{w.v}";
  value += "abc";
  const char* anchors[] = {"top-left", "top-center", "top-right"};
  const int xs[] = {10, 120, 230};
  std::string layers;
  for (int i = 0; i < 3; ++i) {
    layers += std::string(i ? "," : "") + "{\"id\":\"w" + std::to_string(i) + "\",\"type\":\"text\",\"x\":" + std::to_string(xs[i]) + ",\"y\":" + std::to_string(i * 70) +
      ",\"anchor\":\"" + anchors[i] + "\",\"value\":\"" + value + "\",\"size\":96,\"color\":\"#ffffff\"}";
  }
  Engine e;
  e.setTheme(parse2(layers, true), 0);
  e.setValues({{"w.v", "0123456789abcdefghijklmnopqrstu"}});
  e.update(0, nullptr);
  expectInt("a text of 25 values, characters", long(e.states()[0].text.size()), 25 * 31 + 3);
  const Rect left = e.states()[0].bounds, centre = e.states()[1].bounds, right = e.states()[2].bounds;
  // Each box is cut to a width a 16-bit number holds, and still reaches what the text reaches of the canvas.
  expectAtMost("left box width", left.w, 32767);
  expectAtMost("centre box width", centre.w, 32767);
  expectAtMost("right box width", right.w, 32767);
  expectAtMost("left box x, negated", -long(left.x), 32768);
  expectAtMost("centre box x, negated", -long(centre.x), 32768);
  expectAtMost("right box x, negated", -long(right.x), 32768);
  expectRect("left box on the canvas", intersect(left, canvas), Rect(10, 0, 230, 96));
  expectRect("centre box on the canvas", intersect(centre, canvas), Rect(0, 70, 240, 96));
  expectRect("right box on the canvas", intersect(right, canvas), Rect(0, 140, 230, 96));
}

int main() {
  testBoxRepresentation();
  testWideTextBoxes();
  testLargestValues();
  testBindingsAtTheirLimits();
  testHandBuiltLayersSaturate();
  testCornerClampAfterBindings();
  testSchedulesAreOwn();
  testViewOfLayerWithoutEntries();
  testListSizes();
  testReload();
  if (failures) {
    std::fprintf(stderr, "layer state tests: %d of %d checks failed\n", failures, checks);
    return 1;
  }
  std::cout << "layer state tests passed: " << checks << " checks\n";
  return 0;
}
