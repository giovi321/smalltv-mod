// Frame hashes that must not change (issue #183, pull request 3: a smaller Layer).
//
// A characterization test. It builds every theme from manifest JSON text, as a
// package in memory (theme.json and its picture and font files), loads it with
// Package and draws it with the real engine: update() for the dirty rectangles,
// render() into a fake Display, a hash after every step. It never assigns a
// field of a Layer, so the same file compiles before and after the record's
// fields are renamed and narrowed, and the hashes are the numbers of the code
// it was recorded on. The test is green on the old code and has to stay green:
// what a theme draws does not change.
//
// A frame's hash: FNV-1a over the canvas (240 x 240 RGB565, row by row, low byte
// first) as the dirty rectangles left it, then over a second canvas that
// render() fills whole from the same engine state. So a wrong dirty rectangle
// and a wrong pixel both change it. Every picture and glyph is made up here.
//
// `--record` prints the table below for the current build instead of comparing.
#include "ThemePackage.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <utility>
#include <vector>
using namespace smalltv;

struct Memory : Source {
  std::string data;
  uint32_t size() const override { return data.size(); }
  bool read(uint32_t offset, void* dest, size_t count) override {
    if (offset > data.size() || count > data.size() - offset) return false;
    memcpy(dest, data.data() + offset, count);
    return true;
  }
};
struct Canvas : Display {
  uint16_t data[240 * 240];
  Canvas() { clear(); }
  void clear() { for (uint16_t& p : data) p = 0x4321; }   // a value no theme draws: a row that is never written shows
  // Columns of a made-up font: every character has ink in the first five columns, and not all the same.
  uint8_t glyphColumn(uint8_t c, uint8_t column) const override { return uint8_t(((c * 37u + column * 91u + 13u) ^ (c >> 1)) | 1u) & 0x7f; }
  void row(int x, int y, const uint16_t* p, int n) override {
    assert(x >= 0 && y >= 0 && n >= 0 && x + n <= 240 && y < 240);
    for (int i = 0; i < n; ++i) data[y * 240 + x + i] = p[i];
  }
};
static uint32_t fnv(uint32_t h, const uint16_t* pixels, size_t count) {
  for (size_t i = 0; i < count; ++i) {
    h = (h ^ (pixels[i] & 0xff)) * 16777619u;
    h = (h ^ (pixels[i] >> 8)) * 16777619u;
  }
  return h;
}

// ---- the package ----
static void u16(std::string& s, unsigned n) { s += char(n); s += char(n >> 8); }
static void u32(std::string& s, unsigned n) { u16(s, n); u16(s, n >> 16); }
typedef std::vector<std::pair<std::string, std::string>> Files;   // path, payload
static std::string packageOf(const std::string& manifest, const Files& files) {
  std::string s = "STH1";
  u16(s, files.size() + 1); u16(s, 0);
  u16(s, 10); u32(s, manifest.size()); s += "theme.json" + manifest;
  for (const auto& f : files) { u16(s, f.first.size()); u32(s, f.second.size()); s += f.first + f.second; }
  return s;
}
// A picture: STI1 (rows of pixels) or STI2 (a run of literal pixels a row), with or without alpha. The pixels are a
// function of the position and the seed; the alpha is 255, 0 and everything between.
static unsigned colorOf(unsigned seed, int x, int y) { return (seed * 2713u + x * 977u + y * 131u + 0x1234u) ^ (x * 40503u); }
static unsigned alphaOf(unsigned seed, int x, int y) {
  const unsigned a = (seed * 37u + x * 53u + y * 29u) & 255;
  return (x + y) % 5 == 0 ? 255 : (x + y) % 7 == 0 ? 0 : a;
}
static void pixel(std::string& s, bool alpha, unsigned seed, int x, int y) {
  u16(s, colorOf(seed, x, y) & 0xffff);
  if (alpha) s += char(alphaOf(seed, x, y));
}
static std::string picture(int w, int h, unsigned seed, bool alpha = false, bool sti2 = false) {
  std::string s = sti2 ? "STI2" : "STI1";
  u16(s, w); u16(s, h);
  s += char(alpha ? 1 : 0);
  s.append(3, '\0');
  if (!sti2) {
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) pixel(s, alpha, seed, x, y);
    return s;
  }
  std::string rows;   // STI2: one literal run per row (at most 128 pixels)
  for (int y = 0; y < h; ++y) {
    u32(s, rows.size());
    rows += char(0x80 | (w - 1));
    for (int x = 0; x < w; ++x) pixel(rows, alpha, seed, x, y);
  }
  return s + rows;
}
// A font: line height `height`, glyph 'A' a `width` x `rows` bitmap, 'B' no glyph, 'C' a space; 'A' is the fallback.
static void record(std::string& s, unsigned offset, unsigned advance, unsigned left, unsigned top, unsigned width, unsigned rows) {
  u16(s, offset); s += char(advance); s += char(left); s += char(top); s += char(width); s += char(rows); s += '\0';
}
static std::string font(unsigned height, unsigned width, unsigned rows) {
  std::string s = "STF1";
  s += char(height); s += char(height * 3 / 4); s += 'A'; s += char(3); s += 'A'; s.append(3, '\0');
  record(s, 0, width + 2, 1, 1, width, rows);
  record(s, 0, 0, 0, 0, 0, 0);
  record(s, 0, 3, 0, 0, 0, 0);
  const unsigned bytes = (width + 1) / 2;
  for (unsigned y = 0; y < rows; ++y)
    for (unsigned b = 0; b < bytes; ++b) {
      unsigned hi = (b * 2 * 5 + y * 3 + 1) & 15, lo = (b * 2 + 1 < width) ? ((b * 2 + 1) * 5 + y * 3 + 1) & 15 : 0;   // an odd width pads with 0
      s += char(hi << 4 | lo);
    }
  return s;
}

// ---- layers, as manifest JSON ----
static std::string num(int n) { return std::to_string(n); }
static std::string q(const std::string& s) { return "\"" + s + "\""; }
static std::string text(const std::string& id, int x, int y, const std::string& value, int size, const std::string& extra = "",
                        const std::string& color = "#e0f0ff") {
  return "{\"id\":" + q(id) + ",\"type\":\"text\",\"x\":" + num(x) + ",\"y\":" + num(y) + ",\"value\":" + value + ",\"size\":" + num(size) +
         ",\"color\":" + q(color) + extra + "}";
}
static std::string fontText(const std::string& id, int x, int y, const std::string& value, const std::string& name, const std::string& extra = "") {
  return "{\"id\":" + q(id) + ",\"type\":\"text\",\"x\":" + num(x) + ",\"y\":" + num(y) + ",\"value\":" + value + ",\"font\":" + q(name) +
         ",\"color\":\"#ffd060\"" + extra + "}";
}
static std::string shape(const std::string& id, const std::string& kind, int x, int y, const std::string& body) {
  return "{\"id\":" + q(id) + ",\"type\":\"shape\",\"shape\":" + q(kind) + ",\"x\":" + num(x) + ",\"y\":" + num(y) + "," + body + "}";
}
static std::string rect(const std::string& id, int x, int y, int w, int h, const std::string& paint, const std::string& extra = "") {
  return shape(id, "rectangle", x, y, "\"width\":" + num(w) + ",\"height\":" + num(h) + "," + paint + extra);
}
static const std::string fillRed = "\"fill\":\"#f04020\"", strokeBlue = "\"stroke\":\"#2060ff\"";
static std::string picture(const std::string& id, int x, int y, const std::string& source, const std::string& extra = "") {
  return "{\"id\":" + q(id) + ",\"type\":\"image\",\"x\":" + num(x) + ",\"y\":" + num(y) + ",\"source\":" + q(source) + extra + "}";
}
static std::string anim(const std::string& id, int x, int y, int w, int h, const std::string& source, int frames, int fps, bool loop,
                        const std::string& extra = "") {
  return "{\"id\":" + q(id) + ",\"type\":\"animation\",\"x\":" + num(x) + ",\"y\":" + num(y) + ",\"width\":" + num(w) + ",\"height\":" + num(h) +
         ",\"source\":" + q(source) + ",\"frames\":" + num(frames) + ",\"fps\":" + num(fps) + ",\"loop\":" + (loop ? "true" : "false") + extra + "}";
}
static std::string linear(const std::string& source, int in0, int in1, int out0, int out1, const std::string& extra = "") {
  return "{\"source\":" + q(source) + ",\"input\":[" + num(in0) + "," + num(in1) + "],\"output\":[" + num(out0) + "," + num(out1) + "]" + extra + "}";
}
static const std::string redToGreen = "{\"source\":\"d.a\",\"stops\":[{\"at\":0,\"value\":\"#ff0000\"},{\"at\":50,\"value\":\"#ffff00\"},{\"at\":100,\"value\":\"#00ff00\"}]}";
static std::string join(const std::vector<std::string>& layers) {
  std::string s;
  for (size_t i = 0; i < layers.size(); ++i) s += (i ? "," : "") + layers[i];
  return s;
}
static std::string manifestOf(int spec, const std::string& layers) {
  return "{\"spec\":" + num(spec) + ",\"theme\":{\"id\":\"frames\",\"name\":\"Frames\",\"author\":\"Me\",\"version\":\"1\"},"
         "\"display\":{\"width\":240,\"height\":240,\"background\":\"#101820\"},"
         "\"data\":[{\"id\":\"d\",\"url\":\"http://example.test/a.json\",\"interval\":60,\"fields\":[{\"id\":\"a\",\"path\":\"a\"},{\"id\":\"b\",\"path\":\"b\"}]}],"
         "\"layers\":[" + layers + "]}";
}

// ---- the steps of a scenario ----
// `hour` < 0: no clock yet. `a` and `b` are the fetched values d.a and d.b (null: not fetched).
struct Step {
  uint32_t ms;
  int hour, min, sec;
  const char* a;
  const char* b;
  uint8_t language;
};
static Step at(uint32_t ms, const char* a = nullptr, const char* b = nullptr, int hour = 10, int min = 20, int sec = 30, uint8_t language = 0) {
  return Step{ms, hour, min, sec, a, b, language};
}
static Step noClock(uint32_t ms, const char* a = nullptr, const char* b = nullptr) { return Step{ms, -1, 0, 0, a, b, 0}; }
struct Scenario {
  const char* name;
  int spec;
  std::string layers;
  Files files;
  std::vector<Step> steps;
};
struct Expected {
  const char* name;
  std::vector<uint32_t> hashes;
};

// What a scenario draws, a hash a step. `ink`, when given, gets the number of pixels that are not the background at each step
// (the table is read with it: a scenario that draws nothing has a hash that cannot fail).
static std::vector<uint32_t> hashes(const Scenario& sc, std::vector<size_t>* ink = nullptr) {
  Memory source;
  source.data = packageOf(manifestOf(sc.spec, sc.layers), sc.files);
  Package package(source);
  Theme theme;
  std::string error;
  if (!package.load(theme, error)) { fprintf(stderr, "%s: %s\n", sc.name, error.c_str()); assert(!"the package loads"); }
  Engine engine;
  engine.setTheme(std::move(theme), 0);
  Canvas incremental, whole;
  std::vector<uint32_t> out;
  for (const Step& step : sc.steps) {
    std::vector<ThemeValue> values;
    if (step.a) values.push_back({"d.a", step.a});
    if (step.b) values.push_back({"d.b", step.b});
    engine.setValues(values);
    engine.setLanguage(step.language);
    tm clock{};
    clock.tm_year = 126; clock.tm_mon = 8; clock.tm_mday = 17; clock.tm_wday = 4;   // Thursday 17 September 2026
    clock.tm_hour = step.hour; clock.tm_min = step.min; clock.tm_sec = step.sec;
    const std::vector<Rect> dirty = engine.update(step.ms, step.hour < 0 ? nullptr : &clock);
    if (!render(engine, dirty, package, incremental)) { fprintf(stderr, "%s: render failed at %u ms\n", sc.name, step.ms); assert(!"render"); }
    whole.clear();
    if (!render(engine, {Rect(0, 0, 240, 240)}, package, whole)) { fprintf(stderr, "%s: full render failed at %u ms\n", sc.name, step.ms); assert(!"render"); }
    uint32_t h = 2166136261u;
    h = fnv(h, incremental.data, 240 * 240);
    h = fnv(h, whole.data, 240 * 240);
    out.push_back(h);
    if (ink) {
      size_t n = 0;
      for (uint16_t p : whole.data) n += p != engine.theme().background;
      ink->push_back(n);
    }
  }
  return out;
}

// The scenarios. Every value is made up.
static std::vector<Scenario> scenarios() {
  std::vector<Scenario> all;
  const std::vector<Step> still = {at(0), at(100)};
  const std::vector<Step> clocks = {at(0, nullptr, nullptr, 9, 5, 7), at(1000, nullptr, nullptr, 9, 5, 8), at(2000, nullptr, nullptr, 23, 59, 59),
                                    at(3000, nullptr, nullptr, 0, 0, 0), noClock(4000)};
  // ---- text ----
  all.push_back({"text-size-8", 1, text("t", 5, 5, q("Ab1 Zz9"), 8), {}, still});
  all.push_back({"text-size-96", 1, text("t", 10, 20, q("Hi"), 96) + "," + text("u", 0, 150, q("Q"), 96, "", "#ff8000"), {}, still});
  all.push_back({"text-sizes", 1, join({text("a", 0, 0, q("eight"), 8), text("b", 0, 10, q("twelve"), 12), text("c", 0, 24, q("sixteen"), 16),
                                        text("d", 0, 44, q("twenty"), 20), text("e", 0, 70, q("thirty-one"), 31), text("f", 0, 105, q("48 px"), 48),
                                        text("g", 0, 160, q("odd 53"), 53)}), {}, still});
  {
    std::vector<std::string> layers;
    const char* anchors[] = {"top-left", "top-center", "top-right", "center-left", "center", "center-right", "bottom-left", "bottom-center", "bottom-right"};
    for (int i = 0; i < 9; ++i)
      layers.push_back(text("a" + num(i), 120, 120, q(std::string("A") + char('1' + i) + "-" + char('a' + i)), 16 + i, ",\"anchor\":" + q(anchors[i]),
                            i % 2 ? "#40ff80" : "#ff6040"));
    all.push_back({"text-anchors", 1, join(layers), {}, still});
  }
  all.push_back({"text-coordinates", 1, join({text("far-a", -240, -240, q("off"), 16), text("far-b", 479, 479, q("off"), 16), text("left", -20, 100, q("clipped left"), 16),
                                              text("right", 200, 100, q("clipped right"), 16), text("top", 60, -8, q("clipped top"), 16),
                                              text("bottom", 60, 232, q("clipped bottom"), 16)}), {}, still});
  all.push_back({"text-clock-tokens", 1, join({text("a", 4, 4, q("{HH}:{MM}:{SS}"), 24), text("b", 4, 40, q("{hh}:{MM} {DD} {MON} {YYYY}"), 12),
                                               text("c", 4, 60, q("{WEEKDAY} {WD} {MONTH}"), 12)}), {}, clocks});
  all.push_back({"text-clock-tokens-2", 2, join({text("a", 4, 4, q("{H}h {hh} {AMPM} {MO}"), 16), text("b", 4, 30, q("week {WW} {YY}"), 16)}), {}, clocks});
  all.push_back({"text-data-values", 1, join({text("a", 4, 4, q("a={d.a}"), 16), text("b", 4, 30, q("b={d.b}"), 16), text("c", 4, 56, q("{d.a}/{d.b}"), 24)}), {},
                 {at(0), at(100, "12"), at(200, "12", "3.5"), at(300, "hello", "x"), at(400, "12345678901234567890123456789012345", ""), at(500)}});
  all.push_back({"text-spec1-value", 1, text("t", 0, 0, q("Spec one"), 24), {}, still});
  all.push_back({"text-spec2-value", 2, text("t", 0, 0, q("Spec two"), 24), {}, still});
  const std::string localized = "{\"en\":\"Hello {DD}\",\"pt\":\"Ola {DD}\",\"es\":\"Hola\",\"it\":\"Ciao {MM}\"}";
  all.push_back({"text-localized", 2, join({text("a", 0, 0, localized, 16), text("plain", 0, 24, q("Plain text"), 16),
                                            text("b", 0, 48, "{\"en\":\"Left\",\"fr\":\"Gauche\",\"de\":\"Links\"}", 16), text("c", 0, 72, localized, 12)}), {},
                 {at(0, nullptr, nullptr, 10, 20, 30, 0), at(100, nullptr, nullptr, 10, 20, 30, 1), at(200, nullptr, nullptr, 10, 20, 30, 2),
                  at(300, nullptr, nullptr, 10, 20, 30, 3), at(400, nullptr, nullptr, 10, 20, 30, 4), at(500, nullptr, nullptr, 10, 20, 30, 5),
                  at(600, nullptr, nullptr, 10, 20, 30, 0)}});
  // ---- fonts ----
  {
    Files files = {{"fonts/small.stf", font(8, 3, 2)}, {"fonts/tall.stf", font(96, 7, 40)}, {"fonts/mid.stf", font(24, 5, 12)}};
    all.push_back({"font-small", 2, join({fontText("a", 4, 4, q("ABCAB"), "small"), fontText("b", 4, 20, q("BBB C A"), "small")}), files, still});
    all.push_back({"font-tall", 2, fontText("a", 2, 10, q("AC"), "tall"), files, still});
    all.push_back({"font-three", 2, join({fontText("a", 4, 4, q("ABC"), "small"), fontText("b", 4, 20, q("AAA"), "mid", ",\"anchor\":\"top-right\""),
                                          fontText("c", 120, 120, q("CAB A"), "mid", ",\"anchor\":\"center\""), text("d", 4, 200, q("plain"), 16)}), files,
                   still});
    all.push_back({"font-localized", 2, fontText("a", 4, 4, "{\"en\":\"AAB\",\"pt\":\"ABC\",\"fr\":\"CCA\"}", "mid"), files,
                   {at(0, nullptr, nullptr, 1, 1, 1, 0), at(100, nullptr, nullptr, 1, 1, 1, 1), at(200, nullptr, nullptr, 1, 1, 1, 4)}});
  }
  // ---- scroll ----
  const std::string longText = q("The quick brown fox jumps over the lazy dog 0123456789");
  const std::vector<Step> run = {at(0), at(250), at(500), at(1000), at(1500), at(2400), at(3300), at(5000), at(8000), at(13000), at(20000)};
  all.push_back({"scroll-loop-gap-24", 1, text("t", 8, 40, longText, 16, ",\"scroll\":{\"width\":120,\"mode\":\"loop\",\"speed\":40}"), {}, run});
  all.push_back({"scroll-loop-gap-0", 1, text("t", 8, 40, longText, 16, ",\"scroll\":{\"width\":120,\"mode\":\"loop\",\"speed\":60,\"gap\":0}"), {}, run});
  all.push_back({"scroll-loop-gap-240-speed-240", 1, text("t", 0, 40, longText, 16, ",\"scroll\":{\"width\":240,\"mode\":\"loop\",\"speed\":240,\"gap\":240}"), {}, run});
  all.push_back({"scroll-loop-speed-1", 1, text("t", 8, 40, longText, 8, ",\"scroll\":{\"width\":1,\"mode\":\"loop\",\"speed\":1,\"gap\":3,\"pause\":0}"), {}, run});
  all.push_back({"scroll-loop-pause-10000", 1, text("t", 8, 40, longText, 16, ",\"scroll\":{\"width\":100,\"mode\":\"loop\",\"speed\":30,\"gap\":10,\"pause\":10000}"), {},
                 run});
  all.push_back({"scroll-bounce-pause-0", 1, text("t", 8, 40, longText, 16, ",\"scroll\":{\"width\":120,\"mode\":\"bounce\",\"speed\":50,\"pause\":0}"), {}, run});
  all.push_back({"scroll-bounce-pause-1000", 1, text("t", 8, 40, longText, 16, ",\"scroll\":{\"width\":120,\"mode\":\"bounce\",\"speed\":25}"), {}, run});
  all.push_back({"scroll-bounce-pause-10000-speed-240", 1, text("t", 8, 40, longText, 16, ",\"scroll\":{\"width\":200,\"mode\":\"bounce\",\"speed\":240,\"pause\":10000}"), {}, run});
  all.push_back({"scroll-bounce-speed-1", 1, text("t", 8, 40, longText, 24, ",\"scroll\":{\"width\":240,\"mode\":\"bounce\",\"speed\":1,\"pause\":1}"), {}, run});
  all.push_back({"scroll-short-text", 1, text("t", 8, 40, q("short"), 16, ",\"scroll\":{\"width\":200,\"mode\":\"loop\",\"speed\":40,\"gap\":0}"), {}, run});
  all.push_back({"scroll-values-reset", 1, text("t", 8, 40, q("{d.a} and a long text to scroll across it"), 16,
                                                ",\"scroll\":{\"width\":100,\"mode\":\"loop\",\"speed\":50,\"gap\":20}"), {},
                 {at(0, "one"), at(500, "one"), at(1000, "one"), at(1500, "two"), at(2000, "two"), at(2500, "three"), at(3000, "three")}});
  all.push_back({"scroll-bound", 2, text("t", 8, 40, longText, 16,
                                         ",\"scroll\":{\"width\":120,\"mode\":\"loop\",\"speed\":40},\"bind\":{\"scroll.width\":" + linear("d.a", 0, 100, 40, 240) +
                                         ",\"scroll.speed\":" + linear("d.b", 0, 100, 10, 200) + "}"), {},
                 {at(0, "0", "0"), at(500, "0", "0"), at(1000, "50", "50"), at(1500, "50", "50"), at(2000, "100", "100"), at(2500, "100", "100")}});
  // ---- pictures ----
  {
    Files files = {{"img/plain.sti", picture(40, 30, 1)}, {"img/alpha.sti", picture(32, 32, 2, true)}, {"img/runs.sti", picture(50, 20, 3, true, true)},
                   {"img/runs-opaque.sti", picture(24, 24, 4, false, true)}, {"img/one.sti", picture(1, 1, 5)}};
    all.push_back({"image-forms", 2, join({picture("a", 10, 10, "img/plain"), picture("b", 60, 10, "img/alpha"), picture("c", 110, 10, "img/runs"),
                                           picture("d", 10, 60, "img/runs-opaque"), picture("e", 120, 120, "img/one")}), files, still});
    all.push_back({"image-overlap", 2, join({rect("bg", 0, 0, 240, 120, fillRed), picture("a", 20, 20, "img/alpha"), picture("b", 30, 30, "img/plain"),
                                             picture("c", 40, 25, "img/runs"), picture("d", 45, 40, "img/alpha"), rect("over", 50, 50, 30, 30, strokeBlue)}),
                   files, still});
    all.push_back({"image-edges", 2, join({picture("a", -10, -5, "img/plain"), picture("b", 215, 5, "img/plain"), picture("c", 20, 215, "img/alpha"),
                                           picture("d", -240, 100, "img/plain"), picture("e", 479, 479, "img/plain"), picture("f", 230, 230, "img/alpha")}),
                   files, still});
    all.push_back({"image-moved", 2, join({picture("a", 10, 10, "img/plain", ",\"bind\":{\"x\":" + linear("d.a", 0, 100, 0, 200) + ",\"y\":" + linear("d.b", 0, 100, 0, 200) + "}"),
                                           picture("b", 10, 150, "img/alpha", ",\"bind\":{\"x\":" + linear("d.a", 0, 100, 200, 0) + "}")}), files,
                   {at(0), at(100, "0", "0"), at(200, "50", "25"), at(300, "100", "100"), at(400, "50", "25"), at(500)}});
  }
  {
    Files files = {{"img/full.sti", picture(240, 240, 6)}, {"img/full-alpha.sti", picture(240, 240, 7, true)}, {"img/strip.sti", picture(240, 1, 8)},
                   {"img/column.sti", picture(1, 240, 9)}};
    all.push_back({"image-240", 2, join({picture("a", 0, 0, "img/full"), picture("b", 0, 0, "img/full-alpha"), picture("c", 0, 100, "img/strip"),
                                         picture("d", 100, 0, "img/column")}), files, still});
  }
  // ---- animations ----
  {
    Files files;
    for (int f = 0; f < 4; ++f) files.push_back({"anim/four/00" + num(f) + ".png.sti", picture(16, 16, 20 + f, f % 2 == 1)});
    for (int f = 0; f < 3; ++f) files.push_back({"anim/three/00" + num(f) + ".png.sti", picture(12, 8, 30 + f, false, true)});
    const std::vector<Step> frames = {at(0), at(250), at(500), at(1000), at(1500), at(2000), at(2750), at(4000), at(5000), at(9000)};
    const Files four(files.begin(), files.begin() + 4);   // a spec 1 package holds no STI2 file
    all.push_back({"anim-loop-fps-2", 1, anim("a", 10, 10, 16, 16, "anim/four", 4, 2, true), four, frames});
    all.push_back({"anim-loop-fps-15", 1, anim("a", 10, 10, 16, 16, "anim/four", 4, 15, true), four,
                   {at(0), at(66), at(67), at(133), at(134), at(200), at(1000), at(1067), at(1500)}});
    all.push_back({"anim-no-loop", 1, anim("a", 10, 10, 16, 16, "anim/four", 4, 3, false), four, frames});
    all.push_back({"anim-pause", 2, anim("a", 10, 10, 16, 16, "anim/four", 4, 4, true, ",\"pause\":1500"), files, frames});
    all.push_back({"anim-pause-60000", 2, anim("a", 10, 10, 12, 8, "anim/three", 3, 15, true, ",\"pause\":60000"), files,
                   {at(0), at(200), at(400), at(600), at(900000), at(901000), at(3600000), at(3600200)}});
    all.push_back({"anim-two", 2, join({anim("a", 10, 10, 16, 16, "anim/four", 4, 2, true), anim("b", 50, 10, 12, 8, "anim/three", 3, 5, false),
                                        anim("c", 10, 50, 16, 16, "anim/four", 4, 1, true, ",\"pause\":2000")}), files, frames});
    all.push_back({"anim-moved", 2, anim("a", 10, 10, 16, 16, "anim/four", 4, 2, true, ",\"bind\":{\"x\":" + linear("d.a", 0, 100, 0, 220) + "}"), files,
                   {at(0, "0"), at(500, "40"), at(1000, "80"), at(1500, "100"), at(2000)}});
  }
  {
    // An animation as large as the screen, two frames, one with alpha.
    Files files = {{"anim/full/000.png.sti", picture(240, 240, 70)}, {"anim/full/001.png.sti", picture(240, 240, 71, true)}};
    all.push_back({"anim-240x240", 2, anim("a", 0, 0, 240, 240, "anim/full", 2, 2, true), files, {at(0), at(499), at(500), at(999), at(1000), at(1500)}});
  }
  {
    Files files;   // 240 frames of one pixel
    for (int f = 0; f < 240; ++f) {
      char path[40];
      snprintf(path, sizeof(path), "anim/many/%03d.png.sti", f);
      files.push_back({path, picture(1, 1, 40 + f)});
    }
    all.push_back({"anim-240-frames", 2, anim("a", 100, 100, 1, 1, "anim/many", 240, 15, true) + "," + anim("b", 102, 100, 1, 1, "anim/many", 240, 1, false), files,
                   {at(0), at(66), at(67), at(1000), at(7000), at(15934), at(16000), at(16001), at(40000), at(400000)}});
    all.push_back({"anim-240-frames-group-240", 2, anim("a", 100, 100, 1, 1, "anim/many", 240, 15, true,
                                                         ",\"bind\":{\"frame\":" + linear("d.a", 0, 1, 0, 0, ",\"group\":240") + "}"), files,
                   {at(0), at(0, "0"), at(500, "0"), at(1000, "1"), at(40000, "1")}});
    all.push_back({"anim-group-120", 2, anim("a", 100, 100, 1, 1, "anim/many", 240, 5, true, ",\"bind\":{\"frame\":" + linear("d.a", 0, 1, 0, 1, ",\"group\":120") + "}"),
                   files, {at(0, "0"), at(1000, "0"), at(2000, "1"), at(3000, "1"), at(30000, "1"), at(31000, "0"), at(32000, "0")}});
  }
  {
    Files files;
    for (int f = 0; f < 6; ++f) files.push_back({"anim/six/00" + num(f) + ".png.sti", picture(10, 10, 60 + f, f % 3 == 0)});
    const std::vector<Step> picks = {at(0), at(100, "0"), at(300, "20"), at(500, "40"), at(700, "60"), at(900, "80"), at(1100, "100"), at(1300, "150"), at(1500, "-10"), at(1700)};
    all.push_back({"anim-frame-bound-linear", 2, anim("a", 10, 10, 10, 10, "anim/six", 6, 4, true, ",\"bind\":{\"frame\":" + linear("d.a", 0, 100, 0, 5) + "}"), files, picks});
    all.push_back({"anim-frame-bound-steps", 2, anim("a", 10, 10, 10, 10, "anim/six", 6, 4, true,
                                                     ",\"bind\":{\"frame\":{\"source\":\"d.a\",\"stops\":[{\"at\":0,\"frame\":5},{\"at\":50,\"frame\":2},{\"at\":90,\"frame\":0}]}}"),
                   files, picks});
    all.push_back({"anim-frame-bound-group", 2, anim("a", 10, 10, 10, 10, "anim/six", 6, 5, true, ",\"bind\":{\"frame\":" + linear("d.a", 0, 1, 0, 1, ",\"group\":3") + "}"),
                   files, {at(0), at(100, "0"), at(400, "0"), at(900, "0"), at(1000, "1"), at(1200, "1"), at(1800, "1"), at(2400, "0"), at(2600, "0")}});
    all.push_back({"anim-frame-bound-time", 2, anim("a", 10, 10, 10, 10, "anim/six", 6, 4, true, ",\"bind\":{\"frame\":" + linear("time.second", 0, 59, 0, 5) + "}"),
                   files, {at(0, nullptr, nullptr, 1, 1, 0), at(100, nullptr, nullptr, 1, 1, 10), at(200, nullptr, nullptr, 1, 1, 30), at(300, nullptr, nullptr, 1, 1, 59),
                           noClock(400)}});
    all.push_back({"anim-frame-bound-clamp", 2, anim("a", 10, 10, 10, 10, "anim/six", 6, 4, true,
                                                     ",\"bind\":{\"frame\":" + linear("d.a", 0, 10, 0, 5, ",\"clamp\":false") + "}"), files, picks});
  }
  // ---- shapes ----
  all.push_back({"rect-fill-only", 1, rect("r", 20, 20, 100, 60, fillRed), {}, still});
  all.push_back({"rect-stroke-only", 1, rect("r", 20, 20, 100, 60, strokeBlue), {}, still});
  all.push_back({"rect-fill-and-stroke", 1, rect("r", 20, 20, 100, 60, fillRed + "," + strokeBlue, ",\"strokeWidth\":4"), {}, still});
  all.push_back({"rect-stroke-widths", 1, join({rect("a", 4, 4, 80, 80, strokeBlue, ",\"strokeWidth\":1"), rect("b", 100, 4, 80, 80, fillRed + "," + strokeBlue, ",\"strokeWidth\":32"),
                                                rect("c", 4, 100, 30, 30, strokeBlue, ",\"strokeWidth\":32")}), {}, still});
  all.push_back({"rect-corners", 1, join({rect("a", 4, 4, 100, 100, fillRed, ",\"cornerRadius\":0"), rect("b", 120, 4, 100, 100, fillRed + "," + strokeBlue, ",\"cornerRadius\":120"),
                                          rect("c", 4, 120, 100, 100, strokeBlue, ",\"cornerRadius\":50,\"strokeWidth\":6"), rect("d", 120, 120, 20, 90, fillRed, ",\"cornerRadius\":99")}),
                 {}, still});
  all.push_back({"rect-240", 1, join({rect("a", 0, 0, 240, 240, fillRed), rect("b", 10, 10, 220, 220, strokeBlue, ",\"strokeWidth\":32,\"cornerRadius\":120")}), {}, still});
  all.push_back({"rect-1x1", 1, join({rect("a", 10, 10, 1, 1, fillRed), rect("b", 20, 10, 1, 240, strokeBlue), rect("c", 30, 10, 240, 1, fillRed)}), {}, still});
  all.push_back({"circle-fill-stroke", 1, join({shape("a", "circle", 60, 60, "\"radius\":50," + fillRed), shape("b", "circle", 170, 60, "\"radius\":50," + strokeBlue),
                                                shape("c", "circle", 60, 170, "\"radius\":40," + fillRed + "," + strokeBlue + ",\"strokeWidth\":10"),
                                                shape("d", "circle", 170, 170, "\"radius\":1," + fillRed)}), {}, still});
  all.push_back({"circle-240", 1, join({shape("a", "circle", 120, 120, "\"radius\":240," + fillRed), shape("b", "circle", 120, 120, "\"radius\":200," + strokeBlue + ",\"strokeWidth\":32")}),
                 {}, still});
  all.push_back({"line", 1, join({shape("a", "line", 10, 10, "\"x2\":230,\"y2\":20," + strokeBlue), shape("b", "line", 10, 30, "\"x2\":20,\"y2\":230,\"stroke\":\"#ffffff\",\"strokeWidth\":32"),
                                  shape("c", "line", 200, 230, "\"x2\":40,\"y2\":40,\"stroke\":\"#00ff00\",\"strokeWidth\":5"), shape("d", "line", -240, -240, "\"x2\":479,\"y2\":479," + strokeBlue),
                                  shape("e", "line", 100, 100, "\"x2\":100,\"y2\":100," + strokeBlue)}), {}, still});
  all.push_back({"arc", 2, join({shape("a", "arc", 120, 120, "\"radius\":100,\"start\":0,\"sweep\":270," + strokeBlue + ",\"strokeWidth\":8"),
                                 shape("b", "arc", 120, 120, "\"radius\":60,\"start\":-360,\"sweep\":-360,\"stroke\":\"#ff00ff\",\"strokeWidth\":32"),
                                 shape("c", "arc", 60, 60, "\"radius\":50,\"start\":180,\"sweep\":360,\"stroke\":\"#00ffff\",\"strokeWidth\":1"),
                                 shape("d", "arc", 200, 200, "\"radius\":30,\"start\":360,\"sweep\":90,\"stroke\":\"#ffffff\""),
                                 shape("e", "arc", 200, 40, "\"radius\":30,\"start\":90,\"sweep\":0,\"stroke\":\"#ff0000\"")}), {}, still});
  all.push_back({"hand", 2, join({shape("a", "hand", 120, 120, "\"length\":100,\"angle\":45," + strokeBlue + ",\"strokeWidth\":3"),
                                  shape("b", "hand", 120, 120, "\"length\":240,\"tail\":240,\"angle\":-360,\"stroke\":\"#ffffff\",\"strokeWidth\":1"),
                                  shape("c", "hand", 120, 120, "\"length\":60,\"tail\":30,\"angle\":360,\"stroke\":\"#00ff00\",\"strokeWidth\":6"),
                                  shape("d", "hand", 60, 60, "\"length\":40,\"tail\":0,\"angle\":180,\"stroke\":\"#ff8000\",\"strokeWidth\":32")}), {}, still});
  all.push_back({"ticks", 2, join({shape("a", "ticks", 120, 120, "\"radius\":110,\"count\":12,\"length\":15," + strokeBlue + ",\"strokeWidth\":3"),
                                   shape("b", "ticks", 120, 120, "\"radius\":240,\"count\":60,\"length\":240,\"stroke\":\"#ffffff\",\"strokeWidth\":1"),
                                   shape("c", "ticks", 60, 60, "\"radius\":50,\"count\":1,\"length\":10,\"stroke\":\"#ff8000\",\"strokeWidth\":32"),
                                   shape("d", "ticks", 180, 180, "\"radius\":40,\"count\":7,\"length\":40,\"stroke\":\"#00ff00\",\"strokeWidth\":2")}), {}, still});
  // ---- bindings ----
  all.push_back({"bind-rect-geometry", 1, rect("r", 10, 10, 20, 20, fillRed + "," + strokeBlue, ",\"cornerRadius\":4,\"strokeWidth\":2,\"bind\":{\"width\":" + linear("d.a", 0, 100, 1, 220) +
                                                  ",\"height\":" + linear("d.b", 0, 100, 1, 220) + ",\"x\":" + linear("d.a", 0, 100, 0, 20) + ",\"y\":" + linear("d.b", 0, 100, 0, 20) +
                                                  ",\"cornerRadius\":" + linear("d.a", 0, 100, 0, 120) + ",\"strokeWidth\":" + linear("d.b", 0, 100, 1, 32) + "}"), {},
                 {at(0), at(100, "0", "0"), at(200, "25", "75"), at(300, "50", "50"), at(400, "100", "100"), at(500, "100", "100"), at(600, "x", "y")}});
  all.push_back({"bind-colors", 1, join({rect("r", 10, 10, 100, 40, fillRed + "," + strokeBlue, ",\"bind\":{\"fill\":" + redToGreen + ",\"stroke\":" + redToGreen + "}"),
                                         text("t", 10, 70, q("color"), 24, ",\"bind\":{\"color\":" + redToGreen + "}")}), {},
                 {at(0), at(100, "0"), at(200, "25"), at(300, "50"), at(400, "75"), at(500, "100"), at(600, "-5"), at(700, "500")}});
  all.push_back({"bind-circle-line", 1, join({shape("c", "circle", 100, 100, "\"radius\":10," + fillRed + ",\"bind\":{\"radius\":" + linear("d.a", 0, 100, 0, 120) + "}"),
                                              shape("l", "line", 10, 10, "\"x2\":20,\"y2\":20," + strokeBlue + ",\"bind\":{\"x2\":" + linear("d.a", 0, 100, 20, 230) + ",\"y2\":" + linear("d.b", 0, 100, 20, 230) + "}")}),
                 {}, {at(0), at(100, "0", "0"), at(200, "50", "100"), at(300, "100", "50"), at(400)}});
  all.push_back({"bind-text-size", 2, text("t", 10, 10, q("size"), 16, ",\"bind\":{\"size\":" + linear("d.a", 0, 100, 8, 96) + "}"), {},
                 {at(0), at(100, "0"), at(200, "30"), at(300, "100"), at(400, "50")}});
  all.push_back({"bind-rotation", 2, join({shape("h", "hand", 120, 120, "\"length\":100,\"angle\":0," + strokeBlue + ",\"strokeWidth\":3,\"bind\":{\"angle\":" + linear("time.secondOfDay", 0, 86399, 0, 360) + "}"),
                                           shape("m", "arc", 120, 120, "\"radius\":110,\"start\":0,\"sweep\":10," + strokeBlue + ",\"bind\":{\"sweep\":" + linear("d.a", 0, 100, 0, 360) + "}"),
                                           shape("t", "ticks", 120, 120, "\"radius\":80,\"count\":12,\"length\":10,\"stroke\":\"#ffffff\",\"bind\":{\"radius\":" + linear("d.b", 0, 100, 20, 120) + "}")}),
                 {}, {at(0, "0", "0", 0, 0, 0), at(100, "25", "25", 3, 0, 0), at(200, "50", "50", 6, 15, 30), at(300, "100", "100", 12, 0, 0), at(400, "100", "100", 18, 30, 15),
                      at(500, "0", "0", 23, 59, 59), noClock(600)}});
  all.push_back({"bind-time-shapes", 2, join({rect("a", 10, 10, 20, 20, fillRed, ",\"bind\":{\"width\":" + linear("time.hour", 0, 23, 1, 200) + "}"),
                                              rect("b", 10, 40, 20, 20, strokeBlue, ",\"bind\":{\"width\":" + linear("time.minute", 0, 59, 1, 200) + "}"),
                                              rect("c", 10, 70, 20, 20, fillRed, ",\"bind\":{\"width\":" + linear("time.second", 0, 59, 1, 200) + ",\"fill\":{\"source\":\"time.second\",\"stops\":[{\"at\":0,\"value\":\"#ff0000\"},{\"at\":59,\"value\":\"#0000ff\"}]}}")}),
                 {}, clocks});
  all.push_back({"show-rules", 2, join({rect("a", 10, 10, 50, 50, fillRed, ",\"show\":[{\"source\":\"d.a\",\"in\":[[0,50]]}]"),
                                        rect("b", 70, 10, 50, 50, strokeBlue, ",\"show\":[{\"source\":\"d.a\",\"in\":[[51,100]],\"missing\":true}]"),
                                        rect("c", 130, 10, 50, 50, fillRed, ",\"show\":[{\"source\":\"time.second\",\"every\":10,\"in\":[[0,4]]}]"),
                                        text("d", 10, 80, q("shown at night"), 16, ",\"show\":[{\"source\":\"time.hour\",\"in\":[[0,6],[20,23]]}]")}), {},
                 {at(0), at(100, "10", nullptr, 3, 0, 2), at(200, "70", nullptr, 12, 0, 7), at(300, "100", nullptr, 22, 0, 12), at(400, nullptr, nullptr, 5, 0, 31), noClock(500)}});
  // ---- the five flags and the whole ----
  {
    Files files;
    for (int f = 0; f < 3; ++f) files.push_back({"anim/loop/00" + num(f) + ".png.sti", picture(8, 8, 90 + f)});
    files.push_back({"img/flag.sti", picture(20, 20, 99, true)});
    all.push_back({"flags-each", 2, join({rect("fill", 5, 5, 40, 40, fillRed), rect("stroke", 55, 5, 40, 40, strokeBlue), rect("both", 105, 5, 40, 40, fillRed + "," + strokeBlue),
                                          rect("timed", 5, 55, 40, 40, fillRed, ",\"bind\":{\"x\":" + linear("time.minute", 0, 59, 5, 150) + "}"),
                                          anim("loops", 55, 55, 8, 8, "anim/loop", 3, 2, true), anim("once", 75, 55, 8, 8, "anim/loop", 3, 2, false),
                                          anim("bound", 95, 55, 8, 8, "anim/loop", 3, 2, true, ",\"bind\":{\"frame\":" + linear("d.a", 0, 100, 0, 2) + "}"),
                                          picture("pic", 115, 55, "img/flag"),
                                          text("txt", 5, 100, q("flags"), 16, ",\"bind\":{\"color\":" + redToGreen + "}")}), files,
                   {at(0, "0", nullptr, 1, 10, 0), at(600, "0", nullptr, 1, 10, 0), at(1200, "50", nullptr, 1, 20, 0), at(1800, "100", nullptr, 1, 30, 0),
                    at(2400, "100", nullptr, 1, 40, 0), at(5000, "100", nullptr, 1, 50, 0)}});
  }
  {
    // 32 layers of mixed kinds (the limit), drawn together.
    Files files;
    for (int f = 0; f < 2; ++f) files.push_back({"anim/pair/00" + num(f) + ".png.sti", picture(6, 6, 120 + f)});
    files.push_back({"img/m0.sti", picture(10, 10, 130, true)});
    files.push_back({"img/m1.sti", picture(12, 8, 131, false, true)});
    std::vector<std::string> layers;
    for (int i = 0; i < 32; ++i) {
      const int x = (i % 8) * 29 + 2, y = (i / 8) * 58 + 2;
      switch (i % 8) {
        case 0: layers.push_back(text("l" + num(i), x, y, q("L" + num(i) + " {d.a}"), 8 + (i % 4) * 4)); break;
        case 1: layers.push_back(rect("l" + num(i), x, y, 24, 24, fillRed + "," + strokeBlue, ",\"cornerRadius\":" + num(i % 12) + ",\"strokeWidth\":" + num(1 + i % 5))); break;
        case 2: layers.push_back(shape("l" + num(i), "circle", x + 12, y + 12, "\"radius\":" + num(4 + i % 9) + "," + fillRed)); break;
        case 3: layers.push_back(shape("l" + num(i), "line", x, y, "\"x2\":" + num(x + 20) + ",\"y2\":" + num(y + 40) + "," + strokeBlue + ",\"strokeWidth\":" + num(1 + i % 4))); break;
        case 4: layers.push_back(picture("l" + num(i), x, y, i % 16 < 8 ? "img/m0" : "img/m1")); break;
        case 5: layers.push_back(anim("l" + num(i), x, y, 6, 6, "anim/pair", 2, 1 + i % 5, i % 3 != 0)); break;
        case 6: layers.push_back(shape("l" + num(i), "hand", x + 12, y + 20, "\"length\":" + num(10 + i % 12) + ",\"angle\":" + num(i * 11) + "," + strokeBlue)); break;
        default: layers.push_back(text("l" + num(i), x, y, q("{hh}:{MM}"), 8, ",\"bind\":{\"color\":" + redToGreen + "}")); break;
      }
    }
    all.push_back({"mixed-32-layers", 2, join(layers), files, {at(0, "5"), at(400, "5"), at(1100, "40"), at(2300, "75"), at(3500, "100", nullptr, 11, 21, 31), at(9000)}});
  }
  {
    // 40 layers of mixed kinds (the limit of a release build, from the pull request that made it the default), drawn together:
    // the same eight kinds as above, five rows of eight. The hashes were recorded on the code before that change, built with
    // -DTHEME_MAX_LAYERS=40, so they are that code's own frames. (A hand's angle is at most 360: i * 11 is taken modulo 360.)
    Files files;
    for (int f = 0; f < 2; ++f) files.push_back({"anim/pair/00" + num(f) + ".png.sti", picture(6, 6, 120 + f)});
    files.push_back({"img/m0.sti", picture(10, 10, 130, true)});
    files.push_back({"img/m1.sti", picture(12, 8, 131, false, true)});
    std::vector<std::string> layers;
    for (int i = 0; i < 40; ++i) {
      const int x = (i % 8) * 29 + 2, y = (i / 8) * 46 + 2;
      switch (i % 8) {
        case 0: layers.push_back(text("l" + num(i), x, y, q("L" + num(i) + " {d.a}"), 8 + (i % 4) * 4)); break;
        case 1: layers.push_back(rect("l" + num(i), x, y, 24, 24, fillRed + "," + strokeBlue, ",\"cornerRadius\":" + num(i % 12) + ",\"strokeWidth\":" + num(1 + i % 5))); break;
        case 2: layers.push_back(shape("l" + num(i), "circle", x + 12, y + 12, "\"radius\":" + num(4 + i % 9) + "," + fillRed)); break;
        case 3: layers.push_back(shape("l" + num(i), "line", x, y, "\"x2\":" + num(x + 20) + ",\"y2\":" + num(y + 40) + "," + strokeBlue + ",\"strokeWidth\":" + num(1 + i % 4))); break;
        case 4: layers.push_back(picture("l" + num(i), x, y, i % 16 < 8 ? "img/m0" : "img/m1")); break;
        case 5: layers.push_back(anim("l" + num(i), x, y, 6, 6, "anim/pair", 2, 1 + i % 5, i % 3 != 0)); break;
        case 6: layers.push_back(shape("l" + num(i), "hand", x + 12, y + 20, "\"length\":" + num(10 + i % 12) + ",\"angle\":" + num((i * 11) % 360) + "," + strokeBlue)); break;
        default: layers.push_back(text("l" + num(i), x, y, q("{hh}:{MM}"), 8, ",\"bind\":{\"color\":" + redToGreen + "}")); break;
      }
    }
    all.push_back({"mixed-40-layers", 2, join(layers), files, {at(0, "5"), at(400, "5"), at(1100, "40"), at(2300, "75"), at(3500, "100", nullptr, 11, 21, 31), at(9000)}});
  }
  return all;
}

// The recorded hashes. Regenerate with `--record` only on purpose: a hash that changes is a drawing that changed.
static const std::vector<Expected> recorded = {
  {"text-size-8", {0xbfc7f579, 0xbfc7f579}},
  {"text-size-96", {0xe7dda005, 0xe7dda005}},
  {"text-sizes", {0x36229db5, 0x36229db5}},
  {"text-anchors", {0x1ecaa655, 0x1ecaa655}},
  {"text-coordinates", {0x3c079eb5, 0x3c079eb5}},
  {"text-clock-tokens", {0x144a9801, 0x8d013fb9, 0x1473eb3d, 0x65e7e8ad, 0x6861738d}},
  {"text-clock-tokens-2", {0xf06d2915, 0xf06d2915, 0x292caf75, 0x6aaeaff5, 0xd282ee15}},
  {"text-data-values", {0x21a7d15d, 0x103cd5b5, 0x36b04eb9, 0xae7409e9, 0x4f9beca5, 0x21a7d15d}},
  {"text-spec1-value", {0x7566fe7d, 0x7566fe7d}},
  {"text-spec2-value", {0x05c23f4d, 0x05c23f4d}},
  {"text-localized", {0x70ff1231, 0xdea98251, 0xff850d8d, 0xe7ae6d31, 0x5a0ee0e1, 0x5ecd670d, 0x70ff1231}},
  {"font-small", {0x99e0d5a5, 0x99e0d5a5}},
  {"font-tall", {0xdb7c2425, 0xdb7c2425}},
  {"font-three", {0xf033252d, 0xf033252d}},
  {"font-localized", {0x138fac51, 0xd87e1345, 0x138fac51}},
  {"scroll-loop-gap-24", {0x147d1bd5, 0x147d1bd5, 0x147d1bd5, 0x147d1bd5, 0xc1b2e835, 0x7cb76295, 0x4edf8765, 0x28c79c55, 0x8a4fe4d5, 0x90117e45, 0xf6548815}},
  {"scroll-loop-gap-0", {0x147d1bd5, 0x147d1bd5, 0x147d1bd5, 0x147d1bd5, 0x083adfb5, 0x45ac1c45, 0x3ce93ef5, 0x6b16d705, 0x7f130da5, 0xffd5e6b5, 0x2f3f5ca5}},
  {"scroll-loop-gap-240-speed-240", {0x8a7f5de5, 0x8a7f5de5, 0x8a7f5de5, 0x8a7f5de5, 0xf618c615, 0x91c7c775, 0xffa24515, 0x8a7f5de5, 0xffa24515, 0x901726c5, 0xd9bf9775}},
  {"scroll-loop-speed-1", {0x20d64bb5, 0x20d64bb5, 0x20d64bb5, 0x5f7207b5, 0x5f7207b5, 0x0b21f1b5, 0xbde3e7b5, 0xf4a1cdc5, 0x737498c9, 0x6ae96bb5, 0x27f36d31}},
  {"scroll-loop-pause-10000", {0x9da63825, 0x9da63825, 0x9da63825, 0x9da63825, 0x9da63825, 0x9da63825, 0x9da63825, 0x9da63825, 0x9da63825, 0x581853f5, 0x7e4613b5}},
  {"scroll-bounce-pause-0", {0x147d1bd5, 0xffd5e6b5, 0x3bfd6195, 0x35e0c375, 0xd9d6fa1d, 0x4e477055, 0xe20ae7a5, 0x750da7d5, 0xd9882425, 0xdd72a7c5, 0x7cb76295}},
  {"scroll-bounce-pause-1000", {0x147d1bd5, 0x147d1bd5, 0x147d1bd5, 0x147d1bd5, 0xffd5e6b5, 0xd64d2925, 0xc41af545, 0x574a5a15, 0x12cc0d15, 0x80250295, 0xe114cb95}},
  {"scroll-bounce-pause-10000-speed-240", {0xc49146d5, 0xc49146d5, 0xc49146d5, 0xc49146d5, 0xc49146d5, 0xc49146d5, 0xc49146d5, 0xc49146d5, 0xc49146d5, 0xc26b3f45, 0xc26b3f45}},
  {"scroll-bounce-speed-1", {0x3f04cfc9, 0x3f04cfc9, 0x3f04cfc9, 0x3f04cfc9, 0xcf29f1b1, 0xdaa700a9, 0xcb85ed69, 0x9aea0019, 0x53a59429, 0x203d32bd, 0xdc1668c1}},
  {"scroll-short-text", {0x96977ee5, 0x96977ee5, 0x96977ee5, 0x96977ee5, 0x96977ee5, 0x96977ee5, 0x96977ee5, 0x96977ee5, 0x96977ee5, 0x96977ee5, 0x96977ee5}},
  {"scroll-values-reset", {0xb676ae65, 0xb676ae65, 0xb676ae65, 0xe3302ba5, 0xe3302ba5, 0xda1ce635, 0xda1ce635}},
  {"scroll-bound", {0x1e557a35, 0x1e557a35, 0x00bce735, 0x00bce735, 0x425b7225, 0x425b7225}},
  {"image-forms", {0x532f4aa9, 0x532f4aa9}},
  {"image-overlap", {0x33ff81f5, 0x33ff81f5}},
  {"image-edges", {0xd2826f15, 0xd2826f15}},
  {"image-moved", {0x6b7c449d, 0x8b674d1d, 0x8319a51d, 0x1611ebed, 0x8319a51d, 0x6b7c449d}},
  {"image-240", {0x51b498ad, 0x51b498ad}},
  {"anim-loop-fps-2", {0x766a64b5, 0x766a64b5, 0x59261775, 0x755eab0d, 0x0951e359, 0x766a64b5, 0x59261775, 0x766a64b5, 0x755eab0d, 0x755eab0d}},
  {"anim-loop-fps-15", {0x766a64b5, 0x766a64b5, 0x59261775, 0x59261775, 0x755eab0d, 0x0951e359, 0x0951e359, 0x766a64b5, 0x755eab0d}},
  {"anim-no-loop", {0x766a64b5, 0x766a64b5, 0x59261775, 0x0951e359, 0x0951e359, 0x0951e359, 0x0951e359, 0x0951e359, 0x0951e359, 0x0951e359}},
  {"anim-pause", {0x766a64b5, 0x59261775, 0x755eab0d, 0xf4a1cdc5, 0xf4a1cdc5, 0xf4a1cdc5, 0x59261775, 0xf4a1cdc5, 0x766a64b5, 0xf4a1cdc5}},
  {"anim-pause-60000", {0x08bdec2d, 0xf4a1cdc5, 0xf4a1cdc5, 0xf4a1cdc5, 0xf4a1cdc5, 0xf4a1cdc5, 0xf4a1cdc5, 0xf4a1cdc5}},
  {"anim-two", {0xb1671b9d, 0x73db5395, 0x93314a0d, 0x159e9d99, 0x7b74f29d, 0x19576e3d, 0x76b80301, 0xcbd21cdd, 0x2f32007d, 0xa28e78c5}},
  {"anim-moved", {0x321349f5, 0x324b22b5, 0x95accfcd, 0x939005f9, 0x766a64b5}},
  {"anim-240x240", {0xb21d233d, 0xb21d233d, 0x807c786d, 0x807c786d, 0xb21d233d, 0x807c786d}},
  {"anim-240-frames", {0x30cf9be5, 0x30cf9be5, 0x6a4bbcb1, 0xe3726899, 0x0d2617dd, 0x43d26695, 0x7815c515, 0x7815c515, 0xa2437965, 0x75956235}},
  {"anim-240-frames-group-240", {0xc0333ef5, 0xc0333ef5, 0x502c86cd, 0x575c1125, 0x1997d5c5}},
  {"anim-group-120", {0xc0333ef5, 0x272592d5, 0x1997d5c5, 0x86617ec9, 0xf73180fd, 0xc0333ef5, 0x272592d5}},
  {"anim-frame-bound-linear", {0xa50fe085, 0xa50fe085, 0x2f8a1a09, 0x2ba0d371, 0x986d9785, 0xaf5b7dc5, 0xfd337159, 0xfd337159, 0xa50fe085, 0xa50fe085}},
  {"anim-frame-bound-steps", {0xa50fe085, 0xfd337159, 0xfd337159, 0xfd337159, 0x2ba0d371, 0x2ba0d371, 0xa50fe085, 0xa50fe085, 0xfd337159, 0xa50fe085}},
  {"anim-frame-bound-group", {0xa50fe085, 0xa50fe085, 0x2ba0d371, 0x2f8a1a09, 0x986d9785, 0xaf5b7dc5, 0xaf5b7dc5, 0xa50fe085, 0x2f8a1a09}},
  {"anim-frame-bound-time", {0xa50fe085, 0x2f8a1a09, 0x986d9785, 0xfd337159, 0xa50fe085}},
  {"anim-frame-bound-clamp", {0xa50fe085, 0xa50fe085, 0xfd337159, 0xfd337159, 0xfd337159, 0xfd337159, 0xfd337159, 0xfd337159, 0xa50fe085, 0xa50fe085}},
  {"rect-fill-only", {0x880c32c5, 0x880c32c5}},
  {"rect-stroke-only", {0x67737195, 0x67737195}},
  {"rect-fill-and-stroke", {0x5f6207c5, 0x5f6207c5}},
  {"rect-stroke-widths", {0x86f01045, 0x86f01045}},
  {"rect-corners", {0x34422cf5, 0x34422cf5}},
  {"rect-240", {0xbeba5f05, 0xbeba5f05}},
  {"rect-1x1", {0xa378339d, 0xa378339d}},
  {"circle-fill-stroke", {0x84de3895, 0x84de3895}},
  {"circle-240", {0x5d3b201d, 0x5d3b201d}},
  {"line", {0xf3305065, 0xf3305065}},
  {"arc", {0xbb0f6b35, 0xbb0f6b35}},
  {"hand", {0x52d90ae5, 0x52d90ae5}},
  {"ticks", {0x7f5b4f29, 0x7f5b4f29}},
  {"bind-rect-geometry", {0xb8b9b875, 0x92bb00d1, 0x6fdeb175, 0xbef8c185, 0x49c383e5, 0x49c383e5, 0xb8b9b875}},
  {"bind-colors", {0x2341b421, 0x4dc5c9d5, 0x4dc5c9d5, 0xc1dadfc5, 0xc1dadfc5, 0x8817a1f5, 0x4dc5c9d5, 0x8817a1f5}},
  {"bind-circle-line", {0x8f313ea5, 0xae6e00c1, 0x1cfcdb75, 0xa8bf878d, 0x8f313ea5}},
  {"bind-text-size", {0x05c8d785, 0x1c58c9a5, 0x80bc0ec1, 0x3330dc45, 0x4afc94cd}},
  {"bind-rotation", {0x7f78808d, 0x8c5632a5, 0x4949fa41, 0x11c836c9, 0xcd497c6d, 0x7f78808d, 0x4126fb0d}},
  {"bind-time-shapes", {0x53cc8b25, 0x66aa04e5, 0x85b67f35, 0xc122f8f5, 0x0c23a415}},
  {"show-rules", {0xfd503eb5, 0xa3973285, 0x25e42e75, 0x9f8bfd35, 0x9f8bfd35, 0x25e42e75}},
  {"flags-each", {0x40fcb2f9, 0x4305eaf9, 0xf884de6d, 0x7fb7c93d, 0x550d1685, 0x4e20a361}},
  {"mixed-32-layers", {0xc36f7871, 0x027a2ce1, 0xbb3efee1, 0x97e84159, 0xb16db379, 0x43e04269}},
  // Recorded on the code before the default went from 32 to 40 layers, built with -DTHEME_MAX_LAYERS=40.
  {"mixed-40-layers", {0xae7eb121, 0x96af6431, 0x71249f69, 0xcaf32f29, 0xf1c15789, 0xef673739}},
};

int main(int argc, char** argv) {
  const bool recording = argc > 1 && strcmp(argv[1], "--record") == 0;
  const std::vector<Scenario> all = scenarios();
  size_t frames = 0, wrong = 0;
  for (const Scenario& sc : all) {
    std::vector<size_t> ink;
    const std::vector<uint32_t> got = hashes(sc, &ink);
    frames += got.size();
    if (recording) {
      printf("  {\"%s\", {", sc.name);
      for (size_t i = 0; i < got.size(); ++i) printf("%s0x%08x", i ? ", " : "", got[i]);
      printf("}},\n");
      fprintf(stderr, "%-40s pixels off the background:", sc.name);
      for (size_t n : ink) fprintf(stderr, " %zu", n);
      fprintf(stderr, "\n");
      continue;
    }
    const Expected* want = nullptr;
    for (const Expected& e : recorded) if (!strcmp(e.name, sc.name)) want = &e;
    if (!want || want->hashes.size() != got.size()) {
      fprintf(stderr, "%s: %zu frames, recorded %zu\n", sc.name, got.size(), want ? want->hashes.size() : size_t(0));
      ++wrong;
      continue;
    }
    for (size_t i = 0; i < got.size(); ++i)
      if (got[i] != want->hashes[i]) {
        fprintf(stderr, "%s frame %zu: hash %08x, recorded %08x\n", sc.name, i, got[i], want->hashes[i]);
        ++wrong;
      }
  }
  if (recording) return 0;
  if (recorded.size() != all.size()) { fprintf(stderr, "%zu scenarios, %zu recorded\n", all.size(), recorded.size()); ++wrong; }
  if (wrong) { fprintf(stderr, "%zu frames or scenarios differ\n", wrong); return 1; }
  std::cout << "layer frame tests passed: " << all.size() << " scenarios, " << frames << " frames\n";
  return 0;
}
