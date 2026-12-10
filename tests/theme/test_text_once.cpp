// How the engine builds the text of a text layer (issue #205, item 6).
//
// A label with no token ("{") reads neither the clock nor a fetched value, so it is expanded when the theme is
// installed (the first update) and when the language changes, and not again every second. Its string is built
// with the exact room it needs: one allocation of length + 1 bytes, where a string grown one character at a time
// takes 31, 61, 121 ... bytes on the way. A text with a token keeps what it did.
//
// The engine's allocations are counted by a replacement of operator new that records the size asked for. 32-bit
// with double alignment (as the memory test), so the sizes are the device's.
#include "ThemeEngine.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <new>
#include <string>
#include <vector>
using namespace smalltv;

static const size_t Max = 512;
static size_t asked[Max];
static size_t askedCount = 0;
static bool recording = false;
void* operator new(size_t n) {
  void* p = std::malloc(n ? n : 1);
  if (!p) throw std::bad_alloc();
  if (recording && askedCount < Max) asked[askedCount++] = n;
  return p;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }

static int checks = 0, failures = 0;
static void expectInt(const std::string& what, long got, long want) {
  ++checks;
  if (got != want) {
    std::fprintf(stderr, "%s: got %ld, expected %ld\n", what.c_str(), got, want);
    ++failures;
  }
}
static void expectText(const std::string& what, const std::string& got, const std::string& want) {
  ++checks;
  if (got != want) {
    std::fprintf(stderr, "%s: got \"%s\", expected \"%s\"\n", what.c_str(), got.c_str(), want.c_str());
    ++failures;
  }
}
static std::string listOf(const std::vector<size_t>& sizes) {
  std::string out = "{";
  for (size_t i = 0; i < sizes.size(); ++i) out += (i ? "," : "") + std::to_string(sizes[i]);
  return out + "}";
}
// The sizes of the allocations a call made, in the order made.
static std::vector<size_t> sizesOf(const std::function<void()>& call) {
  askedCount = 0;
  recording = true;
  call();
  recording = false;
  return std::vector<size_t>(asked, asked + askedCount);
}
static std::vector<size_t> sorted(std::vector<size_t> sizes) {
  std::sort(sizes.begin(), sizes.end());
  return sizes;
}
static void expectSizes(const std::string& what, const std::vector<size_t>& got, const std::vector<size_t>& want) {
  ++checks;
  if (got != want) {
    std::fprintf(stderr, "%s: allocations %s, expected %s\n", what.c_str(), listOf(got).c_str(), listOf(want).c_str());
    ++failures;
  }
}

static std::string head() {
  return "{\"spec\":2,\"theme\":{\"id\":\"once\",\"name\":\"Once\",\"author\":\"A\",\"version\":\"1\"},"
         "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"layers\":[";
}
// A text layer with `value` as JSON (a string in quotes, or an object for the translations).
static std::string layer(int index, const std::string& value, const std::string& more = "") {
  return "{\"id\":\"t" + std::to_string(index) + "\",\"type\":\"text\",\"x\":0,\"y\":" + std::to_string(index * 20) +
         ",\"size\":16,\"color\":\"#ffffff\",\"value\":" + value + more + "}";
}
static std::string quoted(const std::string& text) { return "\"" + text + "\""; }
static std::string manifestOf(const std::vector<std::string>& layers) {
  std::string json = head();
  for (size_t i = 0; i < layers.size(); ++i) json += (i ? "," : "") + layers[i];
  return json + "]}";
}
static Theme parse(const std::string& json) {
  Theme theme;
  std::string error;
  const bool ok = parseTheme(json, theme, error);
  if (!ok) std::cerr << error << '\n';
  assert(ok);
  return theme;
}
static tm clockAt(int second) {
  tm t{};
  t.tm_year = 126; t.tm_mon = 9; t.tm_mday = 23; t.tm_wday = 5; t.tm_yday = 295;
  t.tm_hour = 16; t.tm_min = 15; t.tm_sec = second;
  return t;
}
static std::vector<size_t> updateSizes(Engine& engine, uint32_t now, const tm* time) {
  std::vector<Rect> dirty;
  const std::vector<size_t> sizes = sizesOf([&] { dirty = engine.update(now, time); });
  return sizes;
}

// ---- (a) A label with no token is not built again every second ----
static void testNotBuiltAgain() {
  std::vector<std::string> layers;
  for (int i = 0; i < 8; ++i) layers.push_back(layer(i, quoted(std::string(31, char('a' + i)))));
  Engine engine;
  engine.setTheme(parse(manifestOf(layers)), 0);
  tm t = clockAt(0);
  engine.update(1000, &t);   // the first update builds them
  for (int sec = 1; sec <= 5; ++sec) {
    t = clockAt(sec);
    expectSizes("8 labels of 31, second " + std::to_string(sec), updateSizes(engine, 1000 + sec * 1000, &t), {});
  }
  // The clock arriving after a first update with none, and a value that is no part of the text.
  Engine late;
  late.setTheme(parse(manifestOf(layers)), 0);
  late.update(1000, nullptr);
  t = clockAt(7);
  expectSizes("8 labels of 31, the clock arrives", updateSizes(late, 2000, &t), {});
  late.setValues({{"weather.temp", "21"}});
  expectSizes("8 labels of 31, an unrelated value", updateSizes(late, 3000, &t), {});
  late.setDeviceValues({{"device.streak", "4"}});
  expectSizes("8 labels of 31, a device value", updateSizes(late, 4000, &t), {});
  // The same labels beside a text with a token: the update costs what the token text alone costs.
  const std::string token = quoted("{HH}:{MM}:{SS} {WEEKDAY} {MONTH} {DD}");
  Engine alone, beside;
  alone.setTheme(parse(manifestOf({layer(0, token)})), 0);
  std::vector<std::string> mixed = {layer(0, token)};
  for (int i = 1; i <= 8; ++i) mixed.push_back(layer(i, quoted(std::string(31, char('a' + i)))));
  beside.setTheme(parse(manifestOf(mixed)), 0);
  t = clockAt(0);
  alone.update(1000, &t);
  beside.update(1000, &t);
  for (int sec = 1; sec <= 3; ++sec) {
    t = clockAt(sec);
    const std::vector<size_t> a = updateSizes(alone, 1000 + sec * 1000, &t), b = updateSizes(beside, 1000 + sec * 1000, &t);
    expectSizes("token text beside 8 labels, second " + std::to_string(sec), b, a);
  }
  // A plain label that scrolls keeps scrolling: only its text is not built again.
  Engine scrolling;
  scrolling.setTheme(parse(manifestOf({layer(0, quoted(std::string(40, 's')), ",\"scroll\":{\"width\":60,\"speed\":20,\"mode\":\"loop\",\"pause\":0,\"gap\":10}")})), 0);
  t = clockAt(0);
  scrolling.update(1000, &t);
  // 20 px a second, a step of half a second: the offset is 10 px more at every step (the same on main before this change).
  expectInt("a plain scrolling label: offset at the start", scrolling.scrollOf(scrolling.layerState(0)).scrollOffset, 0);
  for (int step = 1; step <= 10; ++step) {
    t = clockAt(step);
    scrolling.update(1000 + step * 500, &t);
    expectInt("a plain scrolling label: offset at step " + std::to_string(step), scrolling.scrollOf(scrolling.layerState(0)).scrollOffset, step * 10);
  }
}

// ---- (b) The room of a label with no token: one allocation, as big as the text ----
static void testExactRoom() {
  for (size_t length : {size_t(1), size_t(14), size_t(15), size_t(16), size_t(17), size_t(29), size_t(30), size_t(31), size_t(61), size_t(100), size_t(128)}) {
    const std::string value(length, 'x');
    Engine engine;
    engine.setTheme(parse(manifestOf({layer(0, quoted(value))})), 0);
    const tm t = clockAt(3);
    const std::vector<size_t> sizes = updateSizes(engine, 1000, &t);
    // The first update also returns the whole canvas as one rectangle.
    std::vector<size_t> want = {sizeof(Rect)};
    if (length > 15) want.push_back(length + 1);
    expectSizes("a label of " + std::to_string(length) + " characters", sorted(sizes), sorted(want));
    expectText("a label of " + std::to_string(length) + " characters: the text", engine.textOf(engine.layerState(0)), value);
    if (length > 15) expectInt("a label of " + std::to_string(length) + " characters: the capacity", long(engine.textOf(engine.layerState(0)).capacity()), long(length));
  }
}

// ---- (c) A text with a token is built as before ----
// The allocations of the first update and of the next one, measured on the code before this change (main, 1f81250).
static void expectTokenText(const std::string& what, const std::string& value, const std::vector<size_t>& first, const std::vector<size_t>& next,
                            const std::string& shownFirst, const std::string& shownNext) {
  Engine engine;
  engine.setTheme(parse(manifestOf({layer(0, quoted(value))})), 0);
  tm t = clockAt(3);
  expectSizes(what + ": first update", updateSizes(engine, 1000, &t), first);
  expectText(what + ": first text", engine.textOf(engine.layerState(0)), shownFirst);
  t = clockAt(4);
  expectSizes(what + ": next update", updateSizes(engine, 2000, &t), next);
  expectText(what + ": next text", engine.textOf(engine.layerState(0)), shownNext);
}
static void testTokenTextsUnchanged() {
  const size_t rect = sizeof(Rect);
  // The 16 bytes in a list are a Rect: the first update returns the whole canvas, a later one the box of a text
  // that changed. Five {SS}: 24 characters in the manifest, 10 shown, and nothing else on the heap.
  expectTokenText("five {SS}", "{SS}{SS}{SS}{SS}{SS}", {rect}, {rect}, "0303030303", "0404040404");
  // A clock line of 26 characters: grown 15, 30; built again every second, and kept when only the second changed.
  expectTokenText("clock and names", "{HH}:{MM}:{SS} {WEEKDAY} {MONTH} {DD}", {31, rect}, {31, rect},
                  "16:15:03 Friday October 23", "16:15:04 Friday October 23");
  // 27 characters that do not change from one second to the next: built again, and nothing kept.
  expectTokenText("20 characters and {MONTH}", "xxxxxxxxxxxxxxxxxxxx{MONTH}", {31, rect}, {31},
                  "xxxxxxxxxxxxxxxxxxxxOctober", "xxxxxxxxxxxxxxxxxxxxOctober");
}

// ---- (e) A label that has to change is built again ----
static void testChangesAreSeen() {
  const std::string pt = "Ola, este e o texto em portugues da etiqueta";
  const std::string en = "Hello, this is the English text of the label";
  const std::string localized = "{\"en\":\"" + en + "\",\"pt\":\"" + pt + "\",\"es\":\"Hola\",\"fr\":\"Bonjour\",\"de\":\"Hallo\",\"it\":\"Ciao\"}";
  Engine engine;
  engine.setTheme(parse(manifestOf({layer(0, localized), layer(1, quoted(std::string(33, 'p')))})), 0);
  tm t = clockAt(3);
  engine.update(1000, &t);
  expectText("localized: English at the start", engine.textOf(engine.layerState(0)), en);
  // The language changes with the clock where it was.
  engine.setLanguage(1);
  engine.update(1000, &t);
  expectText("localized: Portuguese after setLanguage", engine.textOf(engine.layerState(0)), pt);
  expectText("a plain label stays", engine.textOf(engine.layerState(1)), std::string(33, 'p'));
  engine.setLanguage(5);
  engine.update(1000, &t);
  expectText("localized: Italian", engine.textOf(engine.layerState(0)), "Ciao");
  engine.setLanguage(0);
  engine.update(1000, &t);
  expectText("localized: English again", engine.textOf(engine.layerState(0)), en);
  // A device value reaches a text with a token and leaves the plain label as it is.
  Engine device;
  device.setTheme(parse(manifestOf({layer(0, quoted("Streak {device.streak} days")), layer(1, quoted(std::string(33, 'q')))})), 0);
  t = clockAt(3);
  device.update(1000, &t);
  expectText("device: no value yet", device.textOf(device.layerState(0)), "Streak -- days");
  device.setDeviceValues({{"device.streak", "12"}});
  device.update(1000, &t);   // the same second: only the value changed
  expectText("device: the value arrives", device.textOf(device.layerState(0)), "Streak 12 days");
  expectText("device: the plain label", device.textOf(device.layerState(1)), std::string(33, 'q'));
  // A new theme in the engine shows its own text, not the text the slot held before.
  device.setTheme(parse(manifestOf({layer(0, quoted(std::string(40, 'n'))), layer(1, quoted("short"))})), 5000);
  device.update(6000, &t);
  expectText("a new theme: first label", device.textOf(device.layerState(0)), std::string(40, 'n'));
  expectText("a new theme: second label", device.textOf(device.layerState(1)), "short");
  // The first update with no clock shows a plain label at once.
  Engine early;
  early.setTheme(parse(manifestOf({layer(0, quoted(std::string(33, 'e')))})), 0);
  early.update(1000, nullptr);
  expectText("a plain label before the clock is set", early.textOf(early.layerState(0)), std::string(33, 'e'));
  // invalidate() repaints; the text is still there afterwards.
  early.invalidate();
  early.update(2000, nullptr);
  expectText("after invalidate()", early.textOf(early.layerState(0)), std::string(33, 'e'));
  // The same theme set again starts from nothing and builds its labels again.
  early.setTheme(parse(manifestOf({layer(0, quoted(std::string(35, 'f')))})), 3000);
  early.update(4000, &t);
  expectText("the same slot, a new text", early.textOf(early.layerState(0)), std::string(35, 'f'));
  // A spec 1 theme (no languages) with a plain label.
  const std::string spec1 = "{\"spec\":1,\"theme\":{\"id\":\"one\",\"name\":\"One\",\"author\":\"A\",\"version\":\"1\"},"
                            "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"layers\":[" +
                            layer(0, quoted(std::string(33, 'o'))) + "," + layer(1, quoted("{HH}:{MM}")) + "]}";
  Engine old;
  old.setTheme(parse(spec1), 0);
  t = clockAt(3);
  old.update(1000, &t);
  expectText("spec 1: plain label", old.textOf(old.layerState(0)), std::string(33, 'o'));
  expectText("spec 1: clock label", old.textOf(old.layerState(1)), "16:15");
  t.tm_min = 16;
  // The clock label changed, so its box (16 B) is the only allocation.
  expectSizes("spec 1: the plain label is not built again", updateSizes(old, 2000, &t), {sizeof(Rect)});
  expectText("spec 1: the clock label follows", old.textOf(old.layerState(1)), "16:16");
}

// ---- (f) A text with only "}" and a text with an unclosed "{" ----
// The parser refuses both (validText(): "}" is not allowed outside a token, and a "{" needs its "}"), so a package
// cannot hold them; the engine is given the text by hand here, as it would be by a caller that did not parse. What
// the engine shows is what main showed before this change: the text as it is, a "{" with no "}" copied to the end.
// What differs is the room: a text with no "{" ("}" only) holds its length + 1 bytes and is built once; a text with a
// "{" (unclosed or not) is a text with a token, built as before: grown 15, 30, 60 and built again every second.
static void expectBraceText(const std::string& what, const std::string& value, const std::string& shown,
                            const std::vector<size_t>& first, const std::vector<size_t>& next) {
  Theme refused;
  std::string error;
  expectInt(what + ": the parser refuses it", parseTheme(manifestOf({layer(0, quoted(value))}), refused, error) ? 1 : 0, 0);
  Theme theme = parse(manifestOf({layer(0, quoted("x"))}));
  theme.layers[0].content = value;
  Engine engine;
  engine.setTheme(theme, 0);
  tm t = clockAt(3);
  expectSizes(what + ": first update", updateSizes(engine, 1000, &t), first);
  expectText(what + ": first text", engine.textOf(engine.layerState(0)), shown);
  for (int sec = 4; sec <= 5; ++sec) {
    t = clockAt(sec);
    expectSizes(what + ": update at second " + std::to_string(sec), updateSizes(engine, 1000 + (sec - 3) * 1000, &t), next);
    expectText(what + ": text at second " + std::to_string(sec), engine.textOf(engine.layerState(0)), shown);
  }
}
static void testBraceTexts() {
  const size_t rect = sizeof(Rect);
  // Only "}": the text as it is. Up to 15 characters it lives in the string itself; over that it holds length + 1
  // (on main: 31 for 20 characters, and 31, 61 for 31, and built again every second).
  expectBraceText("\"}\"", "}", "}", {rect}, {});
  expectBraceText("\"a}b\"", "a}b", "a}b", {rect}, {});
  expectBraceText("20 times \"}\"", std::string(20, '}'), std::string(20, '}'), {21, rect}, {});
  expectBraceText("31 times \"}\"", std::string(31, '}'), std::string(31, '}'), {32, rect}, {});
  // An unclosed "{": the rest of the text is copied as it is. A text with a "{" is built as before: nothing over 15
  // characters is kept (on main the same allocations, 31 for 21 characters, every second).
  expectBraceText("\"{\"", "{", "{", {rect}, {});
  expectBraceText("\"abc{\"", "abc{", "abc{", {rect}, {});
  expectBraceText("\"{HH\"", "{HH", "{HH", {rect}, {});
  expectBraceText("20 times \"x\" and \"{\"", std::string(20, 'x') + "{", std::string(20, 'x') + "{", {31, rect}, {31});
  expectBraceText("20 times \"x\" and \"{HH\"", std::string(20, 'x') + "{HH", std::string(20, 'x') + "{HH", {31, rect}, {31});
  // A "}" beside a token: the token is read, the other "}" is a character.
  expectBraceText("\"{HH}}\"", "{HH}}", "16}", {rect}, {});
  expectBraceText("\"}{HH}\"", "}{HH}", "}16", {rect}, {});
  expectBraceText("\"{{HH}}\"", "{{HH}}", "--}", {rect}, {});
}

int main() {
  testNotBuiltAgain();
  testExactRoom();
  testTokenTextsUnchanged();
  testChangesAreSeen();
  testBraceTexts();
  std::printf("text built once: %d checks, %d failed\n", checks, failures);
  assert(failures == 0);
  std::cout << "text once tests passed\n";
}
