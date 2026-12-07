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

int main() {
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
