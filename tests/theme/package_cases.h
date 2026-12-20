// Made-up .stheme packages for the tests that compare what Package does with them: test_package_verdicts.cpp
// (pins what load() answers) and test_validate_parity.cpp (validate() must answer the same). Every package is
// built here from plain bytes; nothing is read from a device. Header only, so each test includes it whole.
#pragma once
#include "ThemePackage.h"
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace cases {
struct MemSource : smalltv::Source {
  std::string bytes;
  uint32_t size() const override { return bytes.size(); }
  bool read(uint32_t offset, void* dest, size_t count) override {
    if (offset > bytes.size() || count > bytes.size() - offset) return false;
    memcpy(dest, bytes.data() + offset, count);
    return true;
  }
};
inline void put16(std::string& s, unsigned v) { s += char(v & 255); s += char(v >> 8 & 255); }
inline void put32(std::string& s, uint32_t v) { put16(s, v & 0xffff); put16(s, v >> 16); }
struct File { std::string path, payload; };
inline std::string package(const std::vector<File>& files) {
  std::string out = "STH1";
  put16(out, files.size());
  put16(out, 0);
  for (const auto& f : files) { put16(out, f.path.size()); put32(out, f.payload.size()); out += f.path + f.payload; }
  return out;
}
// STI1, no alpha: w x h pixels of one colour.
inline std::string image(int w, int h) {
  std::string p = "STI1";
  put16(p, w);
  put16(p, h);
  p += std::string(4, '\0');
  p += std::string(size_t(w) * h * 2, '\x11');
  return p;
}
// STI2 with alpha, w (1 to 64) x h: each row one run of one repeated pixel.
inline std::string image2(int w, int h) {
  std::string p = "STI2";
  put16(p, w);
  put16(p, h);
  p += char(1);
  p.append(3, '\0');
  std::string row;
  row += char(0x40 | (w - 1));
  put16(row, 0xf800);
  row += char(255);
  for (int y = 0; y < h; ++y) put32(p, y * row.size());
  for (int y = 0; y < h; ++y) p += row;
  return p;
}
// A font as test_font.cpp builds it: line height 8, baseline 6, code points 'A' to 'C', fallback 'A'.
inline void record(std::string& s, unsigned offset, unsigned advance, unsigned left, unsigned top, unsigned width, unsigned rows) {
  put16(s, offset);
  s += char(advance);
  s += char(left);
  s += char(top);
  s += char(width);
  s += char(rows);
  s += '\0';
}
inline std::string font() {
  std::string s = "STF1";
  s += char(8);
  s += char(6);
  s += 'A';
  s += char(3);
  s += 'A';
  s.append(3, '\0');
  record(s, 0, 4, 1, 2, 3, 2);
  record(s, 0, 0, 0, 0, 0, 0);
  record(s, 0, 2, 0, 0, 0, 0);
  s += char(0xf8);
  s += '\0';
  s += char(0x3f);
  s += char(0xf0);
  return s;
}
inline std::string head(int spec, const std::string& id = "par", const std::string& more = "") {
  return "{\"spec\":" + std::to_string(spec) + ",\"theme\":{\"id\":\"" + id + "\",\"name\":\"Par\",\"author\":\"A\",\"version\":\"1\"},"
         "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"}" + more + ",\"layers\":[";
}
inline std::string rect(const std::string& id, const std::string& extra = "") {
  return "{\"id\":\"" + id + "\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":1,\"y\":1,\"width\":5,\"height\":5,\"fill\":\"#ffffff\"" + extra + "}";
}
inline std::string text(const std::string& id, const std::string& value, const std::string& extra = "") {
  return "{\"id\":\"" + id + "\",\"type\":\"text\",\"x\":0,\"y\":0,\"value\":\"" + value + "\",\"size\":16,\"color\":\"#ffffff\"" + extra + "}";
}
// A text layer whose `value` is the JSON given (an object of texts by language).
inline std::string languages(const std::string& id, const std::string& valueJson) {
  return "{\"id\":\"" + id + "\",\"type\":\"text\",\"x\":0,\"y\":0,\"value\":" + valueJson + ",\"size\":16,\"color\":\"#ffffff\"}";
}
inline std::string fontText(const std::string& id, const std::string& fontName) {
  return "{\"id\":\"" + id + "\",\"type\":\"text\",\"x\":0,\"y\":0,\"value\":\"ABC\",\"font\":\"" + fontName + "\",\"color\":\"#ffffff\"}";
}
inline std::string picture(const std::string& id, const std::string& source) {
  return "{\"id\":\"" + id + "\",\"type\":\"image\",\"x\":0,\"y\":0,\"source\":\"" + source + "\"}";
}
inline std::string anim(const std::string& id, int w, int h, int frames, const std::string& source) {
  return "{\"id\":\"" + id + "\",\"type\":\"animation\",\"x\":0,\"y\":0,\"width\":" + std::to_string(w) + ",\"height\":" + std::to_string(h) +
         ",\"frames\":" + std::to_string(frames) + ",\"fps\":5,\"loop\":true,\"source\":\"" + source + "\"}";
}
inline std::string join(const std::vector<std::string>& layers) {
  std::string m;
  for (size_t i = 0; i < layers.size(); ++i) m += (i ? "," : "") + layers[i];
  return m;
}
struct Case {
  std::string name, bytes;
};
// All the made-up packages, in a fixed order. `name` is the key the pinned table in test_package_verdicts.cpp uses.
inline std::vector<Case> madeUp() {
  std::vector<Case> out;
  auto add = [&](const std::string& name, const std::string& bytes) { out.push_back({name, bytes}); };
  auto manifest = [&](const std::string& name, int spec, const std::vector<std::string>& layers, std::vector<File> extra = {}, const std::string& more = "") {
    std::vector<File> files{{"theme.json", head(spec, "par", more) + join(layers) + "]}"}};
    for (auto& f : extra) files.push_back(f);
    add(name, package(files));
  };
  // ---- the 15 packages of the first check (result/stackissue53, parity.cpp) ----
  std::vector<std::string> many;
  for (int i = 0; i < 40; ++i) many.push_back(rect("r" + std::to_string(i)));
  manifest("40 rectangles", 2, many);
  many.push_back(rect("r40"));
  manifest("41 rectangles (over the limit)", 2, many);
  manifest("spec 1, one rectangle", 1, {rect("a")});
  manifest("empty layers", 2, {});
  manifest("image with its asset", 2, {rect("a"), picture("p", "p.png")}, {{"p.png.sti", image(2, 2)}});
  manifest("image without its asset (layer 2)", 2, {rect("a"), rect("b"), picture("p", "p.png")});
  manifest("text with a missing font (layer 3)", 2, {rect("a"), rect("b"), rect("c"), fontText("t", "nofont")});
  manifest("animation, frames missing", 2, {anim("p", 2, 2, 2, "anim")});
  manifest("animation, wrong frame size", 2, {anim("p", 3, 3, 2, "anim")}, {{"anim/000.png.sti", image(2, 2)}, {"anim/001.png.sti", image(2, 2)}});
  manifest("duplicate layer ID (layer 4)", 2, {rect("a"), rect("b"), rect("c"), rect("d"), rect("a")});
  manifest("bad layer type (layer 1)", 2, {rect("a"), "{\"id\":\"z\",\"type\":\"star\",\"x\":0,\"y\":0}"});
  manifest("show rule with an unknown source (layer 5)", 2,
           {rect("a"), rect("b"), rect("c"), rect("d"), rect("e"), rect("f", ",\"show\":[{\"source\":\"nosuch.field\"}]")});
  manifest("show rule on a time source (layer 2)", 2, {rect("a"), rect("b"), rect("c", ",\"show\":[{\"source\":\"time.hour\",\"in\":[[6,18]]}]")});
  add("no theme.json", package({{"other.txt", "x"}}));
  add("no theme.json, one picture", package({{"p.png.sti", image(2, 2)}}));
  add("not a package", "garbage");
  // ---- layers at and over the limit; every layer kind ----
  many.clear();
  for (int i = 0; i < 40; ++i) many.push_back(text("t" + std::to_string(i), std::string(128, 'x')));
  manifest("40 texts of 128 characters", 1, many);
  many.push_back(text("t40", "x"));
  manifest("41 texts", 1, many);
  manifest("spec 1, text, image, animation, shape", 1,
           {text("t", "hello"), picture("p", "p.png"), anim("a", 2, 2, 2, "anim"), rect("r")},
           {{"p.png.sti", image(3, 4)}, {"anim/000.png.sti", image(2, 2)}, {"anim/001.png.sti", image(2, 2)}});
  manifest("spec 2, circle, line, arc, hand, ticks", 2,
           {"{\"id\":\"c\",\"type\":\"shape\",\"shape\":\"circle\",\"x\":10,\"y\":10,\"radius\":5,\"fill\":\"#ffffff\"}",
            "{\"id\":\"l\",\"type\":\"shape\",\"shape\":\"line\",\"x\":0,\"y\":0,\"x2\":9,\"y2\":9,\"stroke\":\"#ffffff\"}",
            "{\"id\":\"a\",\"type\":\"shape\",\"shape\":\"arc\",\"x\":100,\"y\":100,\"radius\":20,\"start\":0,\"sweep\":90,\"stroke\":\"#ffffff\"}",
            "{\"id\":\"h\",\"type\":\"shape\",\"shape\":\"hand\",\"x\":100,\"y\":100,\"length\":30,\"angle\":45,\"stroke\":\"#ffffff\"}",
            "{\"id\":\"k\",\"type\":\"shape\",\"shape\":\"ticks\",\"x\":100,\"y\":100,\"radius\":40,\"count\":12,\"length\":4,\"stroke\":\"#ffffff\"}"});
  manifest("spec 1 with an arc", 1, {"{\"id\":\"a\",\"type\":\"shape\",\"shape\":\"arc\",\"x\":100,\"y\":100,\"radius\":20,\"start\":0,\"sweep\":90,\"stroke\":\"#ffffff\"}"});
  // ---- show rules at and over the limit (THEME_MAX_SHOW_RULES), 4 to a layer ----
  {
    const std::string rule = "{\"source\":\"time.hour\",\"in\":[[6,18]]}";
    const std::string rules4 = ",\"show\":[" + rule + "," + rule + "," + rule + "," + rule + "]";
    std::vector<std::string> layers;
    for (int i = 0; i < 9; ++i) layers.push_back(rect("s" + std::to_string(i), rules4));   // 36 rules, the limit
    manifest("36 show rules in 9 layers", 2, layers);
    layers.push_back(rect("s9", ",\"show\":[" + rule + "]"));                                 // 37 rules
    manifest("37 show rules in 10 layers", 2, layers);
    manifest("show rules on spec 1", 1, {rect("s", ",\"show\":[" + rule + "]")});
    manifest("5 show rules on one layer", 2, {rect("s", ",\"show\":[" + rule + "," + rule + "," + rule + "," + rule + "," + rule + "]")});
  }
  // ---- duplicate IDs, bad IDs ----
  manifest("duplicate layer ID (layer 1)", 2, {rect("a"), rect("a")});
  manifest("duplicate layer ID (layer 39)", 2, [&] {
    std::vector<std::string> l;
    for (int i = 0; i < 39; ++i) l.push_back(rect("r" + std::to_string(i)));
    l.push_back(rect("r0"));
    return l;
  }());
  manifest("bad layer ID", 2, {rect("a b")});
  add("bad theme ID", package({{"theme.json", head(2, "bad id") + rect("a") + "]}"}}));
  // ---- pictures ----
  manifest("missing picture, one layer", 2, {picture("p", "no.png")});
  manifest("missing picture, second of two", 2, {picture("p", "p.png"), picture("q", "no.png")}, {{"p.png.sti", image(2, 2)}});
  manifest("picture of 240 x 240", 2, {picture("p", "p.png")}, {{"p.png.sti", image(240, 240)}});
  manifest("picture too wide", 2, {picture("p", "p.png")}, {{"p.png.sti", image(241, 1)}});
  manifest("picture cut short", 2, {picture("p", "p.png")}, {{"p.png.sti", image(3, 3).substr(0, 20)}});
  manifest("STI2 picture on spec 2", 2, {picture("p", "p.png")}, {{"p.png.sti", image2(5, 3)}});
  manifest("STI2 picture on spec 1", 1, {picture("p", "p.png")}, {{"p.png.sti", image2(5, 3)}});
  manifest("STI2 file that no layer uses, spec 1", 1, {rect("a")}, {{"unused.sti", image2(5, 3)}});
  manifest("animation of 3 frames", 2, {anim("a", 2, 2, 3, "anim")},
           {{"anim/000.png.sti", image(2, 2)}, {"anim/001.png.sti", image(2, 2)}, {"anim/002.png.sti", image(2, 2)}});
  manifest("animation, last frame missing", 2, {anim("a", 2, 2, 3, "anim")}, {{"anim/000.png.sti", image(2, 2)}, {"anim/001.png.sti", image(2, 2)}});
  manifest("animation, wrong size in the second frame", 2, {anim("a", 2, 2, 2, "anim")}, {{"anim/000.png.sti", image(2, 2)}, {"anim/001.png.sti", image(2, 3)}});
  manifest("animation, frames out of order", 2, {anim("a", 2, 2, 2, "anim")}, {{"anim/001.png.sti", image(2, 2)}, {"anim/000.png.sti", image(2, 2)}});
  manifest("asset error in layer 1, bad type in layer 3", 2, {rect("a"), picture("p", "no.png"), rect("b"), "{\"id\":\"z\",\"type\":\"star\",\"x\":0,\"y\":0}"});
  manifest("asset error in layer 1, duplicate ID in layer 3", 2, {rect("a"), picture("p", "no.png"), rect("b"), rect("a")});
  manifest("asset error before a font error", 2, {fontText("t", "test"), picture("p", "no.png")}, {{"fonts/test.stf", font()}});
  manifest("font error before an asset error", 2, {fontText("t", "nofont"), picture("p", "no.png")});
  // ---- fonts ----
  manifest("text with a font", 2, {fontText("t", "test")}, {{"fonts/test.stf", font()}});
  manifest("two text layers, one font", 2, {fontText("t", "test"), fontText("u", "test")}, {{"fonts/test.stf", font()}});
  manifest("a font on spec 1", 1, {fontText("t", "test")}, {{"fonts/test.stf", font()}});
  manifest("font file that no layer uses, spec 1", 1, {rect("a")}, {{"fonts/test.stf", font()}});
  manifest("font file that no layer uses, spec 2", 2, {rect("a")}, {{"fonts/test.stf", font()}});
  manifest("font named by a layer, file missing", 2, {fontText("t", "test")}, {{"fonts/other.stf", font()}});
  manifest("font with a size as well", 2, {text("t", "A", ",\"font\":\"test\"")}, {{"fonts/test.stf", font()}});
  manifest("missing font in layer 0, bad type in layer 2", 2, {fontText("t", "nofont"), rect("a"), "{\"id\":\"z\",\"type\":\"star\",\"x\":0,\"y\":0}"});
  manifest("missing fonts in layers 1 and 3", 2, {rect("a"), fontText("t", "nofont"), rect("b"), fontText("u", "alsonot")});
  manifest("missing pictures in layers 0 and 1", 2, {picture("p", "no.png"), picture("q", "nor.png")});
  manifest("STI2 on spec 1, picture missing in layer 1", 1, {rect("a"), picture("p", "no.png")}, {{"unused.sti", image2(5, 3)}});
  manifest("font file on spec 1, picture missing in layer 1", 1, {rect("a"), picture("p", "no.png")}, {{"fonts/test.stf", font()}});
  manifest("font of the same name as an image", 2, {fontText("t", "test")}, {{"fonts/test.stf.sti", image(2, 2)}});
  {
    std::vector<File> fonts;
    for (int i = 0; i < 4; ++i) fonts.push_back({"fonts/f" + std::to_string(i) + ".stf", font()});
    manifest("4 fonts", 2, {fontText("a", "f0"), fontText("b", "f1"), fontText("c", "f2"), fontText("d", "f3")}, fonts);
    fonts.push_back({"fonts/f4.stf", font()});
    manifest("5 font files", 2, {fontText("a", "f0")}, fonts);
    manifest("5 fonts named by layers", 2, {fontText("a", "f0"), fontText("b", "f1"), fontText("c", "f2"), fontText("d", "f3"), fontText("e", "f4")}, fonts);
  }
  // A font cut short, and each kind of bad glyph data (the font check runs at the index, for every font).
  {
    auto withFont = [&](const std::string& name, const std::string& stf) { manifest(name, 2, {fontText("t", "test")}, {{"fonts/test.stf", stf}}); };
    withFont("font cut short by 1 byte", font().substr(0, font().size() - 1));
    withFont("font cut short to its header", font().substr(0, 12));
    withFont("font cut short to 11 bytes", font().substr(0, 11));
    withFont("font with 3 bytes too many", font() + "abc");
    std::string s = font();
    s[4] = 5;
    withFont("font line height 5", s);
    s = font();
    s[5] = 0;
    withFont("font baseline 0", s);
    s = font();
    s[5] = 9;
    withFont("font baseline over the line height", s);
    s = font();
    s[6] = 31;
    withFont("font first code point 31", s);
    s = font();
    s[7] = 0;
    withFont("font with no glyphs", s);
    s = font();
    s[8] = 'D';
    withFont("font fallback outside the range", s);
    s = font();
    s[9] = 1;
    withFont("font reserved byte set", s);
    s = font();
    s[12 + 2] = 0;
    withFont("glyph A with an advance of 0", s);
    s = font();
    s[12 + 2] = 121;
    withFont("glyph A with an advance of 121", s);
    s = font();
    s[12 + 0] = 1;
    withFont("glyph A with a wrong bitmap offset", s);
    s = font();
    s[12 + 3] = 3;
    withFont("glyph A left + width over its advance", s);
    s = font();
    s[12 + 4] = 7;
    withFont("glyph A top + rows over the line height", s);
    s = font();
    s[12 + 7] = 1;
    withFont("glyph A with its last record byte set", s);
    s = font();
    s[font().size() - 1] = char(0xf1);
    withFont("glyph A with a padding nibble set", s);
    s = font();
    s[12 + 8 + 2] = 4;
    withFont("glyph B with an advance and no ink (a space)", s);
    s = font();
    s[12 + 16 + 2] = 121;
    withFont("glyph C (a space) with an advance of 121", s);
    s = font();
    s[8] = 'B';
    withFont("font whose fallback has no glyph", s);
    s = font();
    s[0] = 'X';
    withFont("font with a wrong magic", s);
  }
  // ---- manifests: broken at several places ----
  {
    const std::string good = head(2) + rect("a") + "," + rect("b") + "]}";
    auto broken = [&](const std::string& name, std::string m) { add(name, package({{"theme.json", m}})); };
    broken("manifest, good", good);
    for (size_t at : {size_t(0), size_t(1), size_t(8), size_t(20), size_t(60), good.size() / 2, good.size() - 3, good.size() - 1})
      broken("manifest cut at " + std::to_string(at), good.substr(0, at));
    for (size_t at : {size_t(1), size_t(10), size_t(70), good.size() / 2, good.size() - 2}) {
      std::string m = good;
      m[at] = '#';
      broken("manifest with a # at " + std::to_string(at), m);
    }
    broken("manifest with trailing text", good + " x");
    broken("manifest with trailing white space", good + " \n");
    broken("manifest, empty", "");
    broken("manifest, an array", "[]");
    broken("manifest, unknown root key", head(2).substr(0, 1) + "\"extra\":1," + head(2).substr(1) + rect("a") + "]}");
    broken("manifest, no layers key", "{\"spec\":2,\"theme\":{\"id\":\"par\",\"name\":\"Par\",\"author\":\"A\",\"version\":\"1\"},\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"}}");
    broken("manifest, layers is an object", head(2).substr(0, head(2).size() - 1) + "{}}");
    broken("manifest, layer is not an object", head(2) + "1]}");
    broken("manifest, spec 3", head(3) + rect("a") + "]}");
    broken("manifest, spec 0", head(0) + rect("a") + "]}");
    broken("manifest, width 241", head(2).replace(head(2).find("240"), 3, "241") + rect("a") + "]}");
    broken("manifest, a layer in the 40th place is bad", [&] {
      std::vector<std::string> l;
      for (int i = 0; i < 39; ++i) l.push_back(rect("r" + std::to_string(i)));
      l.push_back("{\"id\":\"last\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":1,\"y\":1,\"width\":0,\"height\":5,\"fill\":\"#ffffff\"}");
      return head(2) + join(l) + "]}";
    }());
    broken("manifest, nesting too deep in a layer", head(2) + rect("a", ",\"bind\":{\"x\":{\"a\":{\"b\":{\"c\":{\"d\":{}}}}}}") + "]}");
    broken("manifest of 16,384 bytes", [&] {
      std::string m = head(2) + rect("a") + "]}";
      m.insert(m.size() - 2, std::string(16384 - m.size(), ' '));
      return m;
    }());
    broken("manifest of 16,385 bytes", [&] {
      std::string m = head(2) + rect("a") + "]}";
      m.insert(m.size() - 2, std::string(16385 - m.size(), ' '));
      return m;
    }());
    broken("manifest of 70,000 bytes", head(2) + rect("a") + "]}" + std::string(70000, ' '));
  }
  // ---- data sources, translations, bindings ----
  {
    const std::string data = ",\"data\":[{\"id\":\"w\",\"url\":\"http://198.51.100.10/d.json\",\"interval\":30,\"fields\":[{\"id\":\"p\",\"path\":\"p\"}]}]";
    manifest("a data source and a text that shows it", 1, {text("t", "{w.p}")}, {}, data);
    manifest("a text that names an undeclared source", 1, {text("t", "{x.p}")}, {}, data);
    manifest("a data source with an https URL and no opt-in", 1, {rect("a")}, {},
             ",\"data\":[{\"id\":\"w\",\"url\":\"https://198.51.100.10/d.json\",\"interval\":30,\"fields\":[{\"id\":\"p\",\"path\":\"p\"}]}]");
    manifest("a show rule on a declared field", 2, {rect("a", ",\"show\":[{\"source\":\"w.p\",\"in\":[[1,5]]}]")}, {}, data);
    manifest("a binding on a declared field", 2, {rect("a", ",\"bind\":{\"width\":{\"source\":\"w.p\",\"input\":[0,100],\"output\":[0,200]}}")}, {}, data);
    manifest("a binding on an undeclared field", 2, {rect("a", ",\"bind\":{\"width\":{\"source\":\"w.q\",\"input\":[0,100],\"output\":[0,200]}}")}, {}, data);
    manifest("a text in two languages", 2, {languages("t", "{\"en\":\"Hello\",\"de\":\"Hallo\"}")});
    manifest("a text in a language that is unknown", 2, {languages("t", "{\"en\":\"Hello\",\"xx\":\"Hallo\"}")});
    manifest("a text in two languages on spec 1", 1, {languages("t", "{\"en\":\"Hello\",\"de\":\"Hallo\"}")});
    manifest("a text in two languages without en", 2, {languages("t", "{\"de\":\"Hallo\",\"fr\":\"Salut\"}")});
    {
      // The translations of a theme share MaxTranslationBytes (1,024) of RAM: 20 layers of 3 long texts is over.
      const std::string v = "{\"en\":\"" + std::string(60, 'e') + "\",\"de\":\"" + std::string(60, 'd') + "\",\"fr\":\"" + std::string(60, 'f') + "\"}";
      std::vector<std::string> l;
      for (int i = 0; i < 20; ++i) l.push_back(languages("t" + std::to_string(i), v));
      manifest("20 layers of 3 languages (translation budget)", 2, l);
      l.resize(2);
      manifest("2 layers of 3 languages", 2, l);
      l.resize(1);
      l.push_back(rect("a"));
      l.push_back(picture("p", "no.png"));
      manifest("translations, then a missing picture", 2, l);
    }
  }
  // ---- data sources that send the device location: what validate() keeps of their hosts (ThemeSummary::hosts).
  // test_validate_parity.cpp (hostCases) says which hosts each of these packages has. ----
  {
    auto source = [](const std::string& id, const std::string& url, bool location) {
      return "{\"id\":\"" + id + "\",\"url\":\"" + url + "\",\"interval\":30," + (location ? "\"location\":true," : "") +
             "\"fields\":[{\"id\":\"p\",\"path\":\"p\"}]}";
    };
    auto sources = [](const std::vector<std::string>& list) { return ",\"data\":[" + join(list) + "]"; };
    const std::string q = "/f?q={lat}";
    const std::vector<std::string> shown{text("t", "{s0.p}")};
    manifest("two data sources, none sends the location", 2, shown, {},
             sources({source("s0", "http://a.example/f", false), source("s1", "http://b.example/f", false)}));
    manifest("one location source", 2, shown, {}, sources({source("s0", "http://wx.example" + q, true)}));
    manifest("a plain source, then a location source", 2, shown, {},
             sources({source("s0", "http://plain.example/f", false), source("s1", "http://wx.example" + q, true)}));
    manifest("two location sources, two hosts", 2, shown, {},
             sources({source("s0", "http://a.example" + q, true), source("s1", "http://b.example/g?q={lon}", true)}));
    manifest("a host that comes again", 2, shown, {},
             sources({source("s0", "http://a.example" + q, true), source("s1", "http://b.example" + q, true),
                      source("s2", "http://A.Example:8080/g?q={lon}", true), source("s3", "http://b.example/h?q={lat}", true)}));
    manifest("four location sources, four hosts", 2, shown, {},
             sources({source("s0", "http://a.example" + q, true), source("s1", "http://b.example" + q, true),
                      source("s2", "http://c.example" + q, true), source("s3", "http://d.example:81" + q, true)}));
    manifest("a location host of 96 bytes", 2, shown, {}, sources({source("s0", "http://" + std::string(96, 'h') + q, true)}));
    manifest("a location host of 97 bytes", 2, shown, {}, sources({source("s0", "http://" + std::string(97, 'h') + q, true)}));
  }
  return out;
}
}  // namespace cases
