// The Layer record (issue #183, pull request 3: a smaller Layer).
//
// What a parsed manifest layer keeps, field by field, and that it keeps it in
// the narrower form of the record: one `content` string for a text layer's
// text or a picture layer's path, sizes in bytes, flags in bits, a smaller
// Scroll. Built 32-bit with the device's double alignment, like test_memory,
// so that sizeof() is the device's.
//
// The manifest keys do not change: a text layer's text is `value`, a picture
// layer's path is `source`, and a text layer with a `source`, or a picture
// layer with a `value`, is refused as an unknown field.
#include "ThemePackage.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <utility>
#include <vector>
using namespace smalltv;

static_assert(sizeof(void*) == 4 && alignof(double) == 8, "build with -m32 -malign-double: sizeof() is the device's");

static int failures = 0;
static void expectText(const char* what, const std::string& got, const std::string& want) {
  if (got == want) return;
  fprintf(stderr, "FAIL %s: got \"%s\" (%zu bytes), wanted \"%s\" (%zu bytes)\n", what, got.c_str(), got.size(), want.c_str(), want.size());
  ++failures;
}
static void expectNumber(const char* what, long got, long want) {
  if (got == want) return;
  fprintf(stderr, "FAIL %s: got %ld, wanted %ld\n", what, got, want);
  ++failures;
}

static std::string manifest(int spec, const std::string& layers) {
  return "{\"spec\":" + std::to_string(spec) + ",\"theme\":{\"id\":\"rec\",\"name\":\"Rec\",\"author\":\"A\",\"version\":\"1\"},"
    "\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"},\"layers\":[" + layers + "]}";
}
static bool parse(int spec, const std::string& layers, Theme& theme, std::string& error) {
  return parseTheme(manifest(spec, layers), theme, error);
}
static const std::string textLayer(const std::string& value, const std::string& id = "t") {
  return "{\"id\":\"" + id + "\",\"type\":\"text\",\"x\":1,\"y\":2,\"value\":" + value + ",\"size\":16,\"color\":\"#ffffff\"}";
}
static std::string imageLayer(const std::string& source, const std::string& id = "i") {
  return "{\"id\":\"" + id + "\",\"type\":\"image\",\"x\":3,\"y\":4,\"source\":\"" + source + "\"}";
}
static std::string animationLayer(const std::string& source, int frames, const std::string& id = "a") {
  return "{\"id\":\"" + id + "\",\"type\":\"animation\",\"x\":5,\"y\":6,\"width\":20,\"height\":10,\"source\":\"" + source + "\",\"frames\":" +
    std::to_string(frames) + ",\"fps\":4,\"loop\":true}";
}
static const std::string shapes[] = {
  "{\"id\":\"s\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":0,\"y\":0,\"width\":10,\"height\":10,\"fill\":\"#ff0000\"}",
  "{\"id\":\"s\",\"type\":\"shape\",\"shape\":\"circle\",\"x\":50,\"y\":50,\"radius\":10,\"stroke\":\"#ff0000\"}",
  "{\"id\":\"s\",\"type\":\"shape\",\"shape\":\"line\",\"x\":0,\"y\":0,\"x2\":50,\"y2\":50,\"stroke\":\"#ff0000\"}",
  "{\"id\":\"s\",\"type\":\"shape\",\"shape\":\"arc\",\"x\":50,\"y\":50,\"radius\":10,\"start\":0,\"sweep\":90,\"stroke\":\"#ff0000\"}",
  "{\"id\":\"s\",\"type\":\"shape\",\"shape\":\"hand\",\"x\":50,\"y\":50,\"length\":10,\"angle\":90,\"stroke\":\"#ff0000\"}",
  "{\"id\":\"s\",\"type\":\"shape\",\"shape\":\"ticks\",\"x\":50,\"y\":50,\"radius\":10,\"count\":12,\"length\":3,\"stroke\":\"#ff0000\"}"};

// ---- T2: one string, `content`, for a text layer's text or a picture layer's path ----
static void testContent() {
  Theme theme;
  std::string error;
  // A text layer's `value`, in spec 1 and in spec 2.
  for (int spec : {1, 2}) {
    if (!parse(spec, textLayer("\"Hello {HH}\""), theme, error)) { fprintf(stderr, "FAIL text spec %d: %s\n", spec, error.c_str()); ++failures; continue; }
    expectText(spec == 1 ? "text, spec 1: content" : "text, spec 2: content", theme.layers[0].content, "Hello {HH}");
  }
  // An image layer's `source`, and the path that is asked for.
  if (!parse(2, imageLayer("img/pic"), theme, error)) { fprintf(stderr, "FAIL image: %s\n", error.c_str()); ++failures; }
  else {
    expectText("image: content", theme.layers[0].content, "img/pic");
    expectText("image: assetPath(0)", assetPath(theme.layers[0], 0), "img/pic.sti");
    expectText("image: assetPath(5) (a picture has one file)", assetPath(theme.layers[0], 5), "img/pic.sti");
  }
  // An animation layer's `source` is its folder; its frames are numbered.
  if (!parse(2, animationLayer("anim/spin", 20), theme, error)) { fprintf(stderr, "FAIL animation: %s\n", error.c_str()); ++failures; }
  else {
    expectText("animation: content", theme.layers[0].content, "anim/spin");
    expectText("animation: assetPath(0)", assetPath(theme.layers[0], 0), "anim/spin/000.png.sti");
    expectText("animation: assetPath(7)", assetPath(theme.layers[0], 7), "anim/spin/007.png.sti");
    expectText("animation: assetPath(19)", assetPath(theme.layers[0], 19), "anim/spin/019.png.sti");
  }
  // A shape uses neither.
  for (const std::string& shape : shapes) {
    if (!parse(2, shape, theme, error)) { fprintf(stderr, "FAIL shape: %s\n", error.c_str()); ++failures; continue; }
    expectText("shape: content", theme.layers[0].content, "");
  }
  // Four layers of four kinds: each keeps its own.
  if (!parse(2, textLayer("\"first\"", "a") + "," + imageLayer("p/one", "b") + "," + shapes[0] + "," + animationLayer("p/two", 3, "d") + "," + textLayer("\"last\"", "e"), theme, error)) {
    fprintf(stderr, "FAIL mixed: %s\n", error.c_str());
    ++failures;
  } else {
    expectNumber("mixed: layers", long(theme.layers.size()), 5);
    expectText("mixed: text", theme.layers[0].content, "first");
    expectText("mixed: image", theme.layers[1].content, "p/one");
    expectText("mixed: shape", theme.layers[2].content, "");
    expectText("mixed: animation", theme.layers[3].content, "p/two");
    expectText("mixed: text", theme.layers[4].content, "last");
  }
  // The longest text (128 bytes) and the longest path (110 bytes) are kept whole; one byte more is refused as before.
  const std::string longText(128, 'x'), longPath = "d/" + std::string(108, 'p');
  if (!parse(1, textLayer("\"" + longText + "\""), theme, error)) { fprintf(stderr, "FAIL 128-byte text: %s\n", error.c_str()); ++failures; }
  else expectText("128-byte text", theme.layers[0].content, longText);
  if (!parse(2, imageLayer(longPath), theme, error)) { fprintf(stderr, "FAIL 110-byte path: %s\n", error.c_str()); ++failures; }
  else expectText("110-byte path", theme.layers[0].content, longPath);
  expectNumber("110-byte path: size", long(longPath.size()), 110);
  expectText("129-byte text refused", parse(1, textLayer("\"" + longText + "x\""), theme, error) ? "accepted" : error, "layers[0].value: expected 1 to 128 bytes");
  expectText("111-byte path refused", parse(2, imageLayer(longPath + "p"), theme, error) ? "accepted" : error, "layers[0].source: expected 1 to 110 bytes");
  // An animation's folder, with "/NNN.png.sti" added, is at most 120 bytes.
  const std::string folder108 = "f/" + std::string(106, 'q');
  expectText("108-byte folder", parse(2, animationLayer(folder108, 3), theme, error) ? theme.layers[0].content : error, folder108);
  expectText("109-byte folder refused", parse(2, animationLayer(folder108 + "q", 3), theme, error) ? "accepted" : error,
             "layers[0].source: compiled asset path exceeds 120 bytes");
  // The manifest's keys are not renamed: a text layer has no `source`, a picture layer no `value`, a shape neither.
  expectText("text with source", parse(1, "{\"id\":\"t\",\"type\":\"text\",\"x\":0,\"y\":0,\"value\":\"x\",\"source\":\"s\",\"size\":16,\"color\":\"#ffffff\"}", theme, error) ? "accepted" : error,
             "layers[0].source: unknown field");
  expectText("text with content", parse(1, "{\"id\":\"t\",\"type\":\"text\",\"x\":0,\"y\":0,\"content\":\"x\",\"size\":16,\"color\":\"#ffffff\"}", theme, error) ? "accepted" : error,
             "layers[0].content: unknown field");
  expectText("image with value", parse(2, "{\"id\":\"i\",\"type\":\"image\",\"x\":0,\"y\":0,\"source\":\"s\",\"value\":\"x\"}", theme, error) ? "accepted" : error,
             "layers[0].value: unknown field");
  expectText("image with content", parse(2, "{\"id\":\"i\",\"type\":\"image\",\"x\":0,\"y\":0,\"content\":\"s\"}", theme, error) ? "accepted" : error,
             "layers[0].content: unknown field");
  expectText("animation with value", parse(2, "{\"id\":\"a\",\"type\":\"animation\",\"x\":0,\"y\":0,\"width\":2,\"height\":2,\"source\":\"s\",\"frames\":2,\"fps\":1,\"loop\":true,\"value\":\"x\"}", theme, error) ? "accepted" : error,
             "layers[0].value: unknown field");
  expectText("text without value", parse(1, "{\"id\":\"t\",\"type\":\"text\",\"x\":0,\"y\":0,\"size\":16,\"color\":\"#ffffff\"}", theme, error) ? "accepted" : error,
             "layers[0].value: expected a string");
  expectText("image without source", parse(2, "{\"id\":\"i\",\"type\":\"image\",\"x\":0,\"y\":0}", theme, error) ? "accepted" : error, "layers[0].source: expected a string");
  expectText("shape with value", parse(2, "{\"id\":\"s\",\"type\":\"shape\",\"shape\":\"circle\",\"x\":5,\"y\":5,\"radius\":4,\"fill\":\"#ffffff\",\"value\":\"x\"}", theme, error) ? "accepted" : error,
             "layers[0].value: unknown field");
  expectText("shape with source", parse(2, "{\"id\":\"s\",\"type\":\"shape\",\"shape\":\"circle\",\"x\":5,\"y\":5,\"radius\":4,\"fill\":\"#ffffff\",\"source\":\"x\"}", theme, error) ? "accepted" : error,
             "layers[0].source: unknown field");
}
// Spec 2: a localized text layer keeps its English text in `content` and the other languages in Theme::translations.
static void testLocalizedContent() {
  Theme theme;
  std::string error;
  const std::string first = "{\"en\":\"Hello\",\"pt\":\"Ola\",\"es\":\"Hola\"}", second = "{\"it\":\"Ciao\",\"en\":\"Hi\",\"de\":\"Hallo\"}";
  if (!parse(2, textLayer(first, "a") + "," + textLayer("\"plain\"", "b") + "," + textLayer(second, "c"), theme, error)) {
    fprintf(stderr, "FAIL localized: %s\n", error.c_str());
    ++failures;
    return;
  }
  expectText("localized: English text", theme.layers[0].content, "Hello");
  expectText("plain text next to it", theme.layers[1].content, "plain");
  expectText("localized: English text, language listed first is not English", theme.layers[2].content, "Hi");
  expectNumber("localized: translations", long(theme.translations.size()), 4);
  expectNumber("first layer: translationCount", theme.layers[0].translationCount, 2);
  expectNumber("first layer: firstTranslation", theme.layers[0].firstTranslation, 0);
  expectNumber("plain layer: translationCount", theme.layers[1].translationCount, 0);
  expectNumber("third layer: translationCount", theme.layers[2].translationCount, 2);
  expectNumber("third layer: firstTranslation", theme.layers[2].firstTranslation, 2);
  expectText("translation 0", theme.translations[0].text, "Ola");
  expectText("translation 1", theme.translations[1].text, "Hola");
  expectText("translation 2", theme.translations[2].text, "Ciao");
  expectText("translation 3", theme.translations[3].text, "Hallo");
  // The text each language shows.
  Engine engine;
  engine.setTheme(theme, 0);
  tm clock{};
  clock.tm_year = 126; clock.tm_mon = 8; clock.tm_mday = 17; clock.tm_wday = 4;
  const struct { const char* code; const char* a; const char* c; } shown[] = {{"en", "Hello", "Hi"}, {"pt", "Ola", "Hi"}, {"es", "Hola", "Hi"}, {"it", "Hello", "Ciao"},
                                                                              {"de", "Hello", "Hallo"}, {"fr", "Hello", "Hi"}};
  for (const auto& s : shown) {
    engine.setLanguage(languageFromCode(s.code));
    engine.update(0, &clock);
    expectText((std::string("language ") + s.code + ": first layer").c_str(), engine.states()[0].text, s.a);
    expectText((std::string("language ") + s.code + ": plain layer").c_str(), engine.states()[1].text, "plain");
    expectText((std::string("language ") + s.code + ": third layer").c_str(), engine.states()[2].text, s.c);
  }
}
// What the engine shows from `content`: a text layer's expanded text, the same as from the old `value`.
static void testContentShown() {
  Theme theme;
  std::string error;
  if (!parse(1, textLayer("\"At {HH}:{MM}\"") + "," + imageLayer("p/one", "b"), theme, error)) { fprintf(stderr, "FAIL shown: %s\n", error.c_str()); ++failures; return; }
  Engine engine;
  engine.setTheme(theme, 0);
  tm clock{};
  clock.tm_year = 126; clock.tm_mon = 8; clock.tm_mday = 17; clock.tm_wday = 4; clock.tm_hour = 7; clock.tm_min = 5;
  engine.update(0, &clock);
  expectText("shown: text layer", engine.states()[0].text, "At 07:05");
  expectText("shown: picture layer shows no text", engine.states()[1].text, "");
}

// ---- T3: sizes in bytes, a smaller Scroll ----
//
// Every field that holds a number the manifest bounds is as narrow as its bound. The tests hold, for each field: the lowest and
// the highest value load and read back exactly; one past either end is refused with the parser's own message; and a value that
// would wrap in the narrow type (the highest + 256, or + 65536) is refused as well, never stored as its remainder.
struct Bounded {
  const char* what;
  const char* key;                 // the manifest key as the message names it, with its object
  int lo, hi;
  std::string (*layer)(int value);
  long (*read)(const Layer&);
};
static std::string withKey(const std::string& base, const char* key, int value) {   // `base` ends with '}'; the key is added before it
  return base.substr(0, base.size() - 1) + ",\"" + key + "\":" + std::to_string(value) + "}";
}
static const std::string textBase = "{\"id\":\"l\",\"type\":\"text\",\"x\":10,\"y\":20,\"value\":\"hello\",\"color\":\"#ffffff\"}";
static std::string textWith(const char* key, int value) {
  std::string base = textBase;
  if (strcmp(key, "x") == 0 || strcmp(key, "y") == 0) {   // already in the base: replace it
    const std::string old = std::string("\"") + key + "\":" + (key[0] == 'x' ? "10" : "20");
    base.replace(base.find(old), old.size(), std::string("\"") + key + "\":" + std::to_string(value));
    return withKey(base, "size", 16);
  }
  return withKey(base, key, value);
}
static std::string rectWith(int width, int height, int corner, int stroke) {
  return "{\"id\":\"l\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":0,\"y\":0,\"width\":" + std::to_string(width) + ",\"height\":" + std::to_string(height) +
    ",\"cornerRadius\":" + std::to_string(corner) + ",\"strokeWidth\":" + std::to_string(stroke) + ",\"fill\":\"#00ff00\",\"stroke\":\"#0000ff\"}";
}
static std::string scrollWith(int width, int speed, int pause, int gap) {
  return "{\"id\":\"l\",\"type\":\"text\",\"x\":0,\"y\":0,\"value\":\"scrolling\",\"size\":16,\"color\":\"#ffffff\",\"scroll\":{\"width\":" + std::to_string(width) +
    ",\"mode\":\"loop\",\"speed\":" + std::to_string(speed) + ",\"pause\":" + std::to_string(pause) + ",\"gap\":" + std::to_string(gap) + "}}";
}
static std::string animationWith(int width, int height, int frames, int fps, int pause) {
  return "{\"id\":\"l\",\"type\":\"animation\",\"x\":0,\"y\":0,\"width\":" + std::to_string(width) + ",\"height\":" + std::to_string(height) + ",\"source\":\"a/b\",\"frames\":" +
    std::to_string(frames) + ",\"fps\":" + std::to_string(fps) + ",\"loop\":true,\"pause\":" + std::to_string(pause) + "}";
}
static std::string groupedWith(int group) {   // 240 frames, grouped: the output is counted in groups
  return "{\"id\":\"l\",\"type\":\"animation\",\"x\":0,\"y\":0,\"width\":4,\"height\":4,\"source\":\"a/b\",\"frames\":240,\"fps\":5,\"loop\":true,"
    "\"bind\":{\"frame\":{\"source\":\"d.a\",\"input\":[0,1],\"output\":[0,0],\"group\":" + std::to_string(group) + "}}}";
}
static std::string shapeWith(const char* shape, const char* body) {
  return std::string("{\"id\":\"l\",\"type\":\"shape\",\"shape\":\"") + shape + "\",\"x\":0,\"y\":0," + body + ",\"stroke\":\"#ff00ff\"}";
}
static const std::string dataBlock = "\"data\":[{\"id\":\"d\",\"url\":\"http://example.test/a.json\",\"interval\":60,\"fields\":[{\"id\":\"a\",\"path\":\"a\"}]}],";
static bool parseWithData(const std::string& layer, Theme& theme, std::string& error) {
  return parseTheme("{\"spec\":2,\"theme\":{\"id\":\"rec\",\"name\":\"Rec\",\"author\":\"A\",\"version\":\"1\"},\"display\":{\"width\":240,\"height\":240,\"background\":\"#000000\"}," +
                    dataBlock + "\"layers\":[" + layer + "]}", theme, error);
}
static void testBounded() {
  const Bounded cases[] = {
    {"text size", "size", 8, 96, [](int v) { return textWith("size", v); }, [](const Layer& l) { return long(l.size); }},
    {"text x", "x", -240, 479, [](int v) { return textWith("x", v); }, [](const Layer& l) { return long(l.x); }},
    {"text y", "y", -240, 479, [](int v) { return textWith("y", v); }, [](const Layer& l) { return long(l.y); }},
    {"rectangle width", "width", 1, 240, [](int v) { return rectWith(v, 50, 0, 1); }, [](const Layer& l) { return long(l.width); }},
    {"rectangle height", "height", 1, 240, [](int v) { return rectWith(50, v, 0, 1); }, [](const Layer& l) { return long(l.height); }},
    {"rectangle cornerRadius", "cornerRadius", 0, 120, [](int v) { return rectWith(50, 50, v, 1); }, [](const Layer& l) { return long(l.cornerRadius); }},
    {"rectangle strokeWidth", "strokeWidth", 1, 32, [](int v) { return rectWith(50, 50, 0, v); }, [](const Layer& l) { return long(l.strokeWidth); }},
    {"circle radius", "radius", 1, 240, [](int v) { return shapeWith("circle", ("\"radius\":" + std::to_string(v)).c_str()); }, [](const Layer& l) { return long(l.radius); }},
    {"line x2", "x2", -240, 479, [](int v) { return shapeWith("line", ("\"x2\":" + std::to_string(v) + ",\"y2\":5").c_str()); }, [](const Layer& l) { return long(l.x2); }},
    {"line y2", "y2", -240, 479, [](int v) { return shapeWith("line", ("\"x2\":5,\"y2\":" + std::to_string(v)).c_str()); }, [](const Layer& l) { return long(l.y2); }},
    {"arc radius", "radius", 1, 240, [](int v) { return shapeWith("arc", ("\"radius\":" + std::to_string(v) + ",\"start\":0,\"sweep\":90").c_str()); }, [](const Layer& l) { return long(l.radius); }},
    {"arc start", "start", -360, 360, [](int v) { return shapeWith("arc", ("\"radius\":9,\"start\":" + std::to_string(v) + ",\"sweep\":90").c_str()); }, [](const Layer& l) { return long(l.x2); }},
    {"arc sweep", "sweep", -360, 360, [](int v) { return shapeWith("arc", ("\"radius\":9,\"start\":0,\"sweep\":" + std::to_string(v)).c_str()); }, [](const Layer& l) { return long(l.y2); }},
    {"hand length", "length", 1, 240, [](int v) { return shapeWith("hand", ("\"length\":" + std::to_string(v) + ",\"angle\":0").c_str()); }, [](const Layer& l) { return long(l.radius); }},
    {"hand tail", "tail", 0, 240, [](int v) { return shapeWith("hand", ("\"length\":9,\"tail\":" + std::to_string(v) + ",\"angle\":0").c_str()); }, [](const Layer& l) { return long(l.cornerRadius); }},
    {"hand angle", "angle", -360, 360, [](int v) { return shapeWith("hand", ("\"length\":9,\"angle\":" + std::to_string(v)).c_str()); }, [](const Layer& l) { return long(l.x2); }},
    {"ticks radius", "radius", 1, 240, [](int v) { return shapeWith("ticks", ("\"radius\":" + std::to_string(v) + ",\"count\":12,\"length\":3").c_str()); }, [](const Layer& l) { return long(l.radius); }},
    {"ticks count", "count", 1, 60, [](int v) { return shapeWith("ticks", ("\"radius\":50,\"count\":" + std::to_string(v) + ",\"length\":3").c_str()); }, [](const Layer& l) { return long(l.x2); }},
    {"ticks length", "length", 1, 240, [](int v) { return shapeWith("ticks", ("\"radius\":50,\"count\":12,\"length\":" + std::to_string(v)).c_str()); }, [](const Layer& l) { return long(l.y2); }},
    {"animation width", "width", 1, 240, [](int v) { return animationWith(v, 10, 2, 5, 0); }, [](const Layer& l) { return long(l.width); }},
    {"animation height", "height", 1, 240, [](int v) { return animationWith(10, v, 2, 5, 0); }, [](const Layer& l) { return long(l.height); }},
    {"animation frames", "frames", 1, 240, [](int v) { return animationWith(10, 10, v, 5, 0); }, [](const Layer& l) { return long(l.frames); }},
    {"animation fps", "fps", 1, 15, [](int v) { return animationWith(10, 10, 2, v, 0); }, [](const Layer& l) { return long(l.fps); }},
    {"animation frame group", "bind.frame.group", 1, 240, [](int v) { return groupedWith(v); }, [](const Layer& l) { return long(l.group); }},
    {"scroll width", "scroll.width", 1, 240, [](int v) { return scrollWith(v, 20, 1000, 24); }, [](const Layer& l) { return long(l.scroll.width); }},
    {"scroll speed", "scroll.speed", 1, 240, [](int v) { return scrollWith(100, v, 1000, 24); }, [](const Layer& l) { return long(l.scroll.speed); }},
    {"scroll pause", "scroll.pause", 0, 10000, [](int v) { return scrollWith(100, 20, v, 24); }, [](const Layer& l) { return long(l.scroll.pauseMs); }},
    {"scroll gap", "scroll.gap", 0, 240, [](int v) { return scrollWith(100, 20, 1000, v); }, [](const Layer& l) { return long(l.scroll.gap); }},
  };
  long checks = 0;
  for (const Bounded& c : cases) {
    const std::string name = c.what;
    Theme theme;
    std::string error;
    for (int v : {c.lo, c.hi, (c.lo + c.hi) / 2}) {
      if (!parseWithData(c.layer(v), theme, error)) { fprintf(stderr, "FAIL %s %d: %s\n", c.what, v, error.c_str()); ++failures; continue; }
      expectNumber((name + " " + std::to_string(v) + ": read back").c_str(), c.read(theme.layers[0]), v);
      ++checks;
    }
    const std::string path = "layers[0]." + std::string(c.key) + ": expected an integer from " + std::to_string(c.lo) + " to " + std::to_string(c.hi);
    // One past either end, and the values that would wrap in 8 and in 16 bits. (A key whose range runs from a negative number has
    // no value below it that wraps to something inside: -241 and -361 are tested as the first past the end.)
    for (int v : {c.lo - 1, c.hi + 1, c.hi + 256, c.lo + 256 > c.hi ? c.lo + 256 : c.hi + 257, c.hi + 65536, c.lo - 65536}) {
      std::string got = parseWithData(c.layer(v), theme, error) ? "accepted, read back " + std::to_string(c.read(theme.layers[0])) : error;
      if (strcmp(c.key, "bind.frame.group") == 0 && got.compare(0, 26, "layers[0].bind.frame.group") != 0) got = "refused: " + got;
      std::string want = path;
      if (strcmp(c.key, "bind.frame.group") == 0) want = "layers[0].bind.frame.group: expected an integer from 1 to 240";
      expectText((name + " " + std::to_string(v) + ": refused").c_str(), got, want);
      ++checks;
    }
  }
  printf("bounded fields: %ld checks over %zu fields\n", checks, sizeof(cases) / sizeof(cases[0]));
}
// `pause` is stored as whole frames, (pause * fps + 999) / 1000, and stays 16 bits wide: the longest pause at the highest fps.
static void testPauseFrames() {
  Theme theme;
  std::string error;
  const struct { int pause, fps, frames; } cases[] = {{0, 5, 0}, {1, 1, 1}, {1000, 1, 1}, {1001, 1, 2}, {60000, 15, 900}, {60000, 1, 60}, {59999, 15, 900}};
  for (const auto& c : cases) {
    if (!parseWithData(animationWith(10, 10, 4, c.fps, c.pause), theme, error)) { fprintf(stderr, "FAIL pause %d: %s\n", c.pause, error.c_str()); ++failures; continue; }
    expectNumber(("pauseFrames of pause " + std::to_string(c.pause) + " at " + std::to_string(c.fps) + " fps").c_str(), theme.layers[0].pauseFrames, c.frames);
  }
  expectText("pause 60001 refused", parseWithData(animationWith(10, 10, 4, 5, 60001), theme, error) ? "accepted" : error, "layers[0].pause: expected an integer from 0 to 60000");
}
// What a layer without the optional keys gets, and that a field is stored in its own place and not a neighbour's.
static void testDefaultsAndNeighbours() {
  Theme theme;
  std::string error;
  // The Scroll defaults: pause 1000 ms, gap 24, loop mode; nothing else is set.
  if (!parseWithData("{\"id\":\"l\",\"type\":\"text\",\"x\":0,\"y\":0,\"value\":\"abc\",\"size\":16,\"color\":\"#ffffff\",\"scroll\":{\"width\":100,\"mode\":\"loop\",\"speed\":50}}", theme, error)) {
    fprintf(stderr, "FAIL default scroll: %s\n", error.c_str());
    ++failures;
  } else {
    const Scroll& s = theme.layers[0].scroll;
    expectNumber("default scroll: enabled", s.enabled, 1);
    expectNumber("default scroll: width", s.width, 100);
    expectNumber("default scroll: speed", s.speed, 50);
    expectNumber("default scroll: pause", s.pauseMs, 1000);
    expectNumber("default scroll: gap", s.gap, 24);
    expectNumber("default scroll: mode", long(s.mode), long(ScrollMode::Loop));
  }
  if (!parseWithData("{\"id\":\"l\",\"type\":\"text\",\"x\":0,\"y\":0,\"value\":\"abc\",\"size\":16,\"color\":\"#ffffff\",\"scroll\":{\"width\":7,\"mode\":\"bounce\",\"speed\":9,\"pause\":0}}", theme, error)) {
    fprintf(stderr, "FAIL bounce scroll: %s\n", error.c_str());
    ++failures;
  } else {
    const Scroll& s = theme.layers[0].scroll;
    expectNumber("bounce scroll: width", s.width, 7);
    expectNumber("bounce scroll: speed", s.speed, 9);
    expectNumber("bounce scroll: pause", s.pauseMs, 0);
    expectNumber("bounce scroll: gap (the default; the key is not allowed)", s.gap, 24);
    expectNumber("bounce scroll: mode", long(s.mode), long(ScrollMode::Bounce));
  }
  const Scroll untouched;
  expectNumber("Scroll(): enabled", untouched.enabled, 0);
  expectNumber("Scroll(): width", untouched.width, 0);
  expectNumber("Scroll(): speed", untouched.speed, 0);
  expectNumber("Scroll(): pause", untouched.pauseMs, 1000);
  expectNumber("Scroll(): gap", untouched.gap, 24);
  expectNumber("Scroll(): mode", long(untouched.mode), long(ScrollMode::Loop));
  // Different values in every size field of one layer: none lands in another's place.
  if (!parseWithData(rectWith(200, 100, 37, 9), theme, error)) { fprintf(stderr, "FAIL neighbours: %s\n", error.c_str()); ++failures; }
  else {
    const Layer& l = theme.layers[0];
    expectNumber("rectangle: width", l.width, 200);
    expectNumber("rectangle: height", l.height, 100);
    expectNumber("rectangle: cornerRadius", l.cornerRadius, 37);
    expectNumber("rectangle: strokeWidth", l.strokeWidth, 9);
    expectNumber("rectangle: radius (not given)", l.radius, 0);
    expectNumber("rectangle: size (not given, the default)", l.size, 16);
  }
  if (!parseWithData("{\"id\":\"l\",\"type\":\"animation\",\"x\":-5,\"y\":300,\"width\":33,\"height\":44,\"source\":\"a/b\",\"frames\":7,\"fps\":9,\"loop\":false}", theme, error)) {
    fprintf(stderr, "FAIL animation neighbours: %s\n", error.c_str());
    ++failures;
  } else {
    const Layer& l = theme.layers[0];
    expectNumber("animation: x", l.x, -5);
    expectNumber("animation: y", l.y, 300);
    expectNumber("animation: width", l.width, 33);
    expectNumber("animation: height", l.height, 44);
    expectNumber("animation: frames", l.frames, 7);
    expectNumber("animation: fps", l.fps, 9);
    expectNumber("animation: pauseFrames", l.pauseFrames, 0);
    expectNumber("animation: group", l.group, 0);
  }
  // The layer's anchor, font and translation fields keep their own places.
  if (!parseWithData("{\"id\":\"l\",\"type\":\"text\",\"x\":0,\"y\":0,\"anchor\":\"bottom-right\",\"value\":{\"en\":\"a\",\"pt\":\"b\",\"it\":\"c\"},\"size\":16,\"color\":\"#ffffff\"}", theme, error)) {
    fprintf(stderr, "FAIL anchor: %s\n", error.c_str());
    ++failures;
  } else {
    expectNumber("anchorX of bottom-right", theme.layers[0].anchorX, 2);
    expectNumber("anchorY of bottom-right", theme.layers[0].anchorY, 2);
    expectNumber("translationCount", theme.layers[0].translationCount, 2);
    expectNumber("font (the built-in one)", theme.layers[0].font, 0);
  }
  // A theme never holds more translations than a byte counts: firstTranslation is a 16-bit field (it needs no more).
  expectNumber("at most 255 translations (MaxTranslationBytes / sizeof(LocalizedText))", long(MaxTranslationBytes / sizeof(LocalizedText)) <= 255, 1);
}
// ---- the size of the records, on the device layout ----
static void testSizes() {
  printf("sizeof(Scroll) %zu, sizeof(Layer) %zu\n", sizeof(Scroll), sizeof(Layer));
  expectNumber("sizeof(Scroll)", long(sizeof(Scroll)), 8);
  // 120 bytes before pull request 3, 96 after the rename (one string less), 84 with the narrow fields, and with the five flags in
  // one byte: 80, the 4-byte members first (the string, the vector, Scroll), then the 2-byte ones, then the bytes.
  expectNumber("sizeof(Layer)", long(sizeof(Layer)), 80);
}
// ---- T4: the five flags of a Layer, one bit each ----
//
// hasFill, hasStroke, loop (true by default), timeBound and frameBound share one byte. They are tested one at a time against the
// other four (a bit that lands on a neighbour's shows here), against the byte fields next to them, through a copy, and through the
// parser, which sets them.
struct Flag {
  const char* name;
  bool byDefault;
  bool (*get)(const Layer&);
  void (*set)(Layer&, bool);
};
static const Flag flags[] = {
  {"hasFill", false, [](const Layer& l) { return bool(l.hasFill); }, [](Layer& l, bool v) { l.hasFill = v; }},
  {"hasStroke", false, [](const Layer& l) { return bool(l.hasStroke); }, [](Layer& l, bool v) { l.hasStroke = v; }},
  {"loop", true, [](const Layer& l) { return bool(l.loop); }, [](Layer& l, bool v) { l.loop = v; }},
  {"timeBound", false, [](const Layer& l) { return bool(l.timeBound); }, [](Layer& l, bool v) { l.timeBound = v; }},
  {"frameBound", false, [](const Layer& l) { return bool(l.frameBound); }, [](Layer& l, bool v) { l.frameBound = v; }},
};
static const int flagCount = sizeof(flags) / sizeof(flags[0]);
static std::string flagsOf(const Layer& l) {
  std::string s;
  for (const Flag& f : flags) s += f.get(l) ? '1' : '0';
  return s;
}
static void testFlags() {
  // Every flag starts as it did: loop on, the other four off.
  {
    const Layer fresh;
    expectText("a new Layer: flags (hasFill hasStroke loop timeBound frameBound)", flagsOf(fresh), "00100");
    const Layer copy = fresh;
    expectText("a copy of a new Layer: flags", flagsOf(copy), "00100");
    std::vector<Layer> several(3);
    for (size_t i = 0; i < several.size(); ++i) expectText("a Layer in a vector: flags", flagsOf(several[i]), "00100");
    BlockList<Layer> blocks;
    blocks.reserve(3);
    blocks.emplace_back();
    blocks.push_back(fresh);
    expectText("a Layer made in a BlockList: flags", flagsOf(blocks[0]), "00100");
    expectText("a Layer pushed into a BlockList: flags", flagsOf(blocks[1]), "00100");
  }
  // One flag at a time: set it to the opposite of its default; the others do not move. Then back.
  for (int i = 0; i < flagCount; ++i) {
    Layer l;
    l.font = 3; l.group = 7; l.translationCount = 9;   // neighbours in the byte fields: a value each
    const std::string before = flagsOf(l);
    flags[i].set(l, !flags[i].byDefault);
    std::string want = before;
    want[i] = flags[i].byDefault ? '0' : '1';
    expectText((std::string(flags[i].name) + " set to the opposite of its default: flags").c_str(), flagsOf(l), want);
    expectNumber((std::string(flags[i].name) + " flipped: font").c_str(), l.font, 3);
    expectNumber((std::string(flags[i].name) + " flipped: group").c_str(), l.group, 7);
    expectNumber((std::string(flags[i].name) + " flipped: translationCount").c_str(), l.translationCount, 9);
    const Layer copy = l;
    expectText((std::string(flags[i].name) + " flipped: flags in a copy").c_str(), flagsOf(copy), want);
    Layer assigned;
    assigned = l;
    expectText((std::string(flags[i].name) + " flipped: flags in an assignment").c_str(), flagsOf(assigned), want);
    flags[i].set(l, flags[i].byDefault);
    expectText((std::string(flags[i].name) + " set back: flags").c_str(), flagsOf(l), before);
    // And the same flag set twice to the same value changes nothing.
    flags[i].set(l, flags[i].byDefault);
    expectText((std::string(flags[i].name) + " set back twice: flags").c_str(), flagsOf(l), before);
  }
  // All 32 combinations, set one flag after the other, read back whole, and copied.
  for (int pattern = 0; pattern < (1 << flagCount); ++pattern) {
    Layer l;
    l.font = 200; l.group = 255; l.translationCount = 1;
    std::string want;
    for (int i = 0; i < flagCount; ++i) {
      const bool on = pattern >> i & 1;
      flags[i].set(l, on);
      want += on ? '1' : '0';
    }
    expectText(("pattern " + std::to_string(pattern) + ": flags").c_str(), flagsOf(l), want);
    const Layer copy = l;
    expectText(("pattern " + std::to_string(pattern) + ": flags in a copy").c_str(), flagsOf(copy), want);
    expectNumber(("pattern " + std::to_string(pattern) + ": font").c_str(), copy.font, 200);
    expectNumber(("pattern " + std::to_string(pattern) + ": group").c_str(), copy.group, 255);
    expectNumber(("pattern " + std::to_string(pattern) + ": translationCount").c_str(), copy.translationCount, 1);
  }
  // What the parser sets.
  Theme theme;
  std::string error;
  const struct { const char* what; std::string layer; const char* flags; } parsed[] = {
    {"text layer", textLayer("\"t\""), "00100"},
    {"image layer", imageLayer("p/one"), "00100"},
    {"rectangle, fill only", "{\"id\":\"s\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":0,\"y\":0,\"width\":9,\"height\":9,\"fill\":\"#ff0000\"}", "10100"},
    {"rectangle, stroke only", "{\"id\":\"s\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":0,\"y\":0,\"width\":9,\"height\":9,\"stroke\":\"#ff0000\"}", "01100"},
    {"rectangle, fill and stroke", "{\"id\":\"s\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":0,\"y\":0,\"width\":9,\"height\":9,\"fill\":\"#ff0000\",\"stroke\":\"#00ff00\"}", "11100"},
    {"line", shapeWith("line", "\"x2\":5,\"y2\":5"), "01100"},
    {"animation, looping", animationWith(8, 8, 3, 5, 0), "00100"},
    {"animation, not looping", "{\"id\":\"a\",\"type\":\"animation\",\"x\":0,\"y\":0,\"width\":8,\"height\":8,\"source\":\"a/b\",\"frames\":3,\"fps\":5,\"loop\":false}", "00000"},
    {"animation, frame bound", "{\"id\":\"a\",\"type\":\"animation\",\"x\":0,\"y\":0,\"width\":8,\"height\":8,\"source\":\"a/b\",\"frames\":3,\"fps\":5,\"loop\":true,"
     "\"bind\":{\"frame\":{\"source\":\"d.a\",\"input\":[0,1],\"output\":[0,2]}}}", "00101"},
    {"animation, frame bound by the clock, not looping", "{\"id\":\"a\",\"type\":\"animation\",\"x\":0,\"y\":0,\"width\":8,\"height\":8,\"source\":\"a/b\",\"frames\":3,\"fps\":5,\"loop\":false,"
     "\"bind\":{\"frame\":{\"source\":\"time.second\",\"input\":[0,59],\"output\":[0,2]}}}", "00011"},
    {"rectangle bound to the clock", "{\"id\":\"s\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":0,\"y\":0,\"width\":9,\"height\":9,\"fill\":\"#ff0000\","
     "\"bind\":{\"width\":{\"source\":\"time.minute\",\"input\":[0,59],\"output\":[1,200]}}}", "10110"},
    {"rectangle bound to a data field", "{\"id\":\"s\",\"type\":\"shape\",\"shape\":\"rectangle\",\"x\":0,\"y\":0,\"width\":9,\"height\":9,\"fill\":\"#ff0000\","
     "\"bind\":{\"width\":{\"source\":\"d.a\",\"input\":[0,59],\"output\":[1,200]}}}", "10100"},
    {"text layer shown by the clock", "{\"id\":\"t\",\"type\":\"text\",\"x\":0,\"y\":0,\"value\":\"x\",\"size\":16,\"color\":\"#ffffff\",\"show\":[{\"source\":\"time.hour\",\"in\":[[0,6]]}]}", "00110"},
    {"text layer shown by a data field", "{\"id\":\"t\",\"type\":\"text\",\"x\":0,\"y\":0,\"value\":\"x\",\"size\":16,\"color\":\"#ffffff\",\"show\":[{\"source\":\"d.a\",\"in\":[[0,6]]}]}", "00100"},
  };
  for (const auto& c : parsed) {
    if (!parseWithData(c.layer, theme, error)) { fprintf(stderr, "FAIL parsed %s: %s\n", c.what, error.c_str()); ++failures; continue; }
    expectText((std::string(c.what) + ": flags (hasFill hasStroke loop timeBound frameBound)").c_str(), flagsOf(theme.layers[0]), c.flags);
  }
  // Two layers of one theme do not share a flag: the second one is not touched by the first.
  if (!parseWithData(shapes[0] + "," + "{\"id\":\"b\",\"type\":\"animation\",\"x\":0,\"y\":0,\"width\":8,\"height\":8,\"source\":\"a/b\",\"frames\":3,\"fps\":5,\"loop\":false,"
                     "\"bind\":{\"frame\":{\"source\":\"time.second\",\"input\":[0,59],\"output\":[0,2]}}}," + textLayer("\"c\"", "c"), theme, error)) {
    fprintf(stderr, "FAIL three layers: %s\n", error.c_str());
    ++failures;
  } else {
    expectText("three layers: the rectangle", flagsOf(theme.layers[0]), "10100");
    expectText("three layers: the animation", flagsOf(theme.layers[1]), "00011");
    expectText("three layers: the text", flagsOf(theme.layers[2]), "00100");
  }
}

// ---- rangeFits: a range of integers fits a type when its ends do ----
static void testRangeFits() {
  expectNumber("rangeFits<uint8_t>(0, 255)", rangeFits<uint8_t>(0, 255), 1);
  expectNumber("rangeFits<uint8_t>(1, 240)", rangeFits<uint8_t>(1, 240), 1);
  expectNumber("rangeFits<uint8_t>(0, 256)", rangeFits<uint8_t>(0, 256), 0);
  expectNumber("rangeFits<uint8_t>(-1, 10)", rangeFits<uint8_t>(-1, 10), 0);
  expectNumber("rangeFits<uint8_t>(255, 255)", rangeFits<uint8_t>(255, 255), 1);
  expectNumber("rangeFits<uint8_t>(256, 256)", rangeFits<uint8_t>(256, 256), 0);
  expectNumber("rangeFits<uint8_t>(0, 0)", rangeFits<uint8_t>(0, 0), 1);
  expectNumber("rangeFits<int8_t>(-128, 127)", rangeFits<int8_t>(-128, 127), 1);
  expectNumber("rangeFits<int8_t>(-129, 0)", rangeFits<int8_t>(-129, 0), 0);
  expectNumber("rangeFits<int8_t>(0, 128)", rangeFits<int8_t>(0, 128), 0);
  expectNumber("rangeFits<int16_t>(-32768, 32767)", rangeFits<int16_t>(-32768, 32767), 1);
  expectNumber("rangeFits<int16_t>(-240, 479)", rangeFits<int16_t>(-240, 479), 1);
  expectNumber("rangeFits<int16_t>(-32769, 0)", rangeFits<int16_t>(-32769, 0), 0);
  expectNumber("rangeFits<int16_t>(0, 32768)", rangeFits<int16_t>(0, 32768), 0);
  expectNumber("rangeFits<uint16_t>(0, 65535)", rangeFits<uint16_t>(0, 65535), 1);
  expectNumber("rangeFits<uint16_t>(0, 65536)", rangeFits<uint16_t>(0, 65536), 0);
  expectNumber("rangeFits<uint16_t>(-1, 0)", rangeFits<uint16_t>(-1, 0), 0);
  expectNumber("rangeFits<uint16_t>(0, 60000)", rangeFits<uint16_t>(0, 60000), 1);
  expectNumber("rangeFits<int>(-2147483647 - 1, 2147483647)", rangeFits<int>(-2147483647 - 1, 2147483647), 1);
  expectNumber("rangeFits<int>(0, 1000)", rangeFits<int>(0, 1000), 1);
  // It is a constant expression, so a template argument or a static_assert can use it.
  constexpr bool fitsAByte = rangeFits<uint8_t>(1, 240);
  constexpr bool tooWide = rangeFits<uint8_t>(1, 241 + 15);
  expectNumber("rangeFits<uint8_t>(1, 240), as a constant", fitsAByte, 1);
  expectNumber("rangeFits<uint8_t>(1, 256), as a constant", tooWide, 0);
}

// ---- the two places that write a layer's size from somewhere else (ThemePackage.cpp) ----
struct Memory : Source {
  std::string data;
  uint32_t size() const override { return data.size(); }
  bool read(uint32_t offset, void* dest, size_t count) override {
    if (offset > data.size() || count > data.size() - offset) return false;
    memcpy(dest, data.data(), 0);
    memcpy(dest, data.data() + offset, count);
    return true;
  }
};
static void u16(std::string& s, unsigned n) { s += char(n); s += char(n >> 8); }
static void u32(std::string& s, unsigned n) { u16(s, n); u16(s, n >> 16); }
static void entry(std::string& s, const std::string& path, const std::string& payload) { u16(s, path.size()); u32(s, payload.size()); s += path + payload; }
static std::string picture(int w, int h) {   // an opaque STI1 picture
  std::string s = "STI1";
  u16(s, w); u16(s, h);
  s += std::string(4, '\0');
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) u16(s, (x * 7 + y * 13) & 0xffff);
  return s;
}
static std::string packageOf(int spec, const std::string& layers, const std::vector<std::pair<std::string, std::string>>& files) {
  const std::string json = manifest(spec, layers);
  std::string s = "STH1";
  u16(s, files.size() + 1); u16(s, 0);
  entry(s, "theme.json", json);
  for (const auto& f : files) entry(s, f.first, f.second);
  return s;
}
static bool loadPackage(const std::string& bytes, Theme& theme, std::string& error) {
  Memory source;
  source.data = bytes;
  Package package(source);
  return package.load(theme, error);
}
static void testImageSizes() {
  // Package::checkAssets() writes an image layer's width and height from the picture's header (the load refuses a picture wider or
  // higher than 240): every size up to 240 x 240 is stored exactly, and none is swapped or halved.
  const struct { int w, h; } sizes[] = {{1, 1}, {30, 20}, {20, 30}, {240, 240}, {240, 1}, {1, 240}, {7, 200}, {200, 7}, {239, 238}};
  for (const auto& s : sizes) {
    Theme theme;
    std::string error;
    if (!loadPackage(packageOf(2, imageLayer("p/one"), {{"p/one.sti", picture(s.w, s.h)}}), theme, error)) {
      fprintf(stderr, "FAIL image %d x %d: %s\n", s.w, s.h, error.c_str());
      ++failures;
      continue;
    }
    expectNumber(("image " + std::to_string(s.w) + " x " + std::to_string(s.h) + ": width").c_str(), theme.layers[0].width, s.w);
    expectNumber(("image " + std::to_string(s.w) + " x " + std::to_string(s.h) + ": height").c_str(), theme.layers[0].height, s.h);
  }
  // 241 is refused, whichever side it is on, and a theme that was loaded before is not touched.
  const struct { int w, h; } toobig[] = {{241, 1}, {1, 241}, {241, 241}, {256, 20}, {20, 256}};
  for (const auto& s : toobig) {
    Theme theme;
    theme.id = "untouched";
    std::string error;
    const bool ok = loadPackage(packageOf(2, imageLayer("p/one"), {{"p/one.sti", picture(s.w, s.h)}}), theme, error);
    expectNumber(("image " + std::to_string(s.w) + " x " + std::to_string(s.h) + ": loaded").c_str(), ok, 0);
    expectText(("image " + std::to_string(s.w) + " x " + std::to_string(s.h) + ": theme").c_str(), theme.id, "untouched");
  }
  // An animation's frames must be the size of its layer, as before.
  {
    Theme theme;
    std::string error;
    const std::string layer = "{\"id\":\"a\",\"type\":\"animation\",\"x\":0,\"y\":0,\"width\":30,\"height\":20,\"source\":\"an\",\"frames\":2,\"fps\":1,\"loop\":true}";
    expectNumber("animation of the right size loads", loadPackage(packageOf(2, layer, {{"an/000.png.sti", picture(30, 20)}, {"an/001.png.sti", picture(30, 20)}}), theme, error), 1);
    expectNumber("animation: width", theme.layers[0].width, 30);
    expectNumber("animation: height", theme.layers[0].height, 20);
    expectText("animation of swapped frames", loadPackage(packageOf(2, layer, {{"an/000.png.sti", picture(20, 30)}, {"an/001.png.sti", picture(20, 30)}}), theme, error) ? "loaded" : error,
               "layers[0].source: frame dimensions do not match width/height: an/000.png.sti");
  }
}
// A package font's line height becomes the `size` of the text layers that use it: Package::loadFonts() writes it from a byte of the font file.
static void record(std::string& s, unsigned offset, unsigned advance, unsigned left, unsigned top, unsigned width, unsigned rows) {
  u16(s, offset); s += char(advance); s += char(left); s += char(top); s += char(width); s += char(rows); s += '\0';
}
static std::string fontOf(unsigned height) {   // 'A' to 'C', 'A' a 3 x 2 bitmap, 'B' without a glyph, 'C' a space
  std::string s = "STF1";
  s += char(height); s += char(height - 2 < 6 ? 5 : height - 2); s += 'A'; s += char(3); s += 'A'; s.append(3, '\0');
  record(s, 0, 4, 1, 2, 3, 2);
  record(s, 0, 0, 0, 0, 0, 0);
  record(s, 0, 2, 0, 0, 0, 0);
  s += char(0xf8); s += '\0'; s += char(0x3f); s += char(0xf0);
  return s;
}
static void testFontSizes() {
  const std::string layer = "{\"id\":\"t\",\"type\":\"text\",\"x\":10,\"y\":20,\"value\":\"ABC\",\"font\":\"f\",\"color\":\"#ffffff\"}";
  for (unsigned height : {6u, 8u, 24u, 33u, 95u, 96u}) {
    Theme theme;
    std::string error;
    if (!loadPackage(packageOf(2, layer, {{"fonts/f.stf", fontOf(height)}}), theme, error)) {
      fprintf(stderr, "FAIL font of height %u: %s\n", height, error.c_str());
      ++failures;
      continue;
    }
    expectNumber(("font of height " + std::to_string(height) + ": size").c_str(), theme.layers[0].size, height);
    expectNumber(("font of height " + std::to_string(height) + ": width stays 0").c_str(), theme.layers[0].width, 0);
    expectNumber(("font of height " + std::to_string(height) + ": font index").c_str(), theme.layers[0].font, 1);
  }
  // Two text layers with two fonts: each has its own height, and a layer without a font keeps its `size`.
  Theme theme;
  std::string error;
  const std::string second = "{\"id\":\"u\",\"type\":\"text\",\"x\":0,\"y\":0,\"value\":\"A\",\"font\":\"g\",\"color\":\"#ffffff\"}";
  const std::string plain = textLayer("\"plain\"", "v");
  if (!loadPackage(packageOf(2, layer + "," + second + "," + plain, {{"fonts/f.stf", fontOf(40)}, {"fonts/g.stf", fontOf(96)}}), theme, error)) {
    fprintf(stderr, "FAIL two fonts: %s\n", error.c_str());
    ++failures;
  } else {
    expectNumber("two fonts: first size", theme.layers[0].size, 40);
    expectNumber("two fonts: second size", theme.layers[1].size, 96);
    expectNumber("two fonts: plain layer size", theme.layers[2].size, 16);
    expectNumber("two fonts: first font", theme.layers[0].font, 1);
    expectNumber("two fonts: second font", theme.layers[1].font, 2);
  }
  // A font taller than 96 or shorter than 6 is refused at load, so `size` never needs more than a byte.
  for (unsigned height : {5u, 97u, 255u}) {
    Theme refused;
    expectNumber(("font of height " + std::to_string(height) + " loads").c_str(), loadPackage(packageOf(2, layer, {{"fonts/f.stf", fontOf(height)}}), refused, error), 0);
  }
}

int main() {
  testContent();
  testLocalizedContent();
  testContentShown();
  testBounded();
  testPauseFrames();
  testDefaultsAndNeighbours();
  testSizes();
  testFlags();
  testRangeFits();
  testImageSizes();
  testFontSizes();
  if (failures) {
    fprintf(stderr, "%d checks failed\n", failures);
    return 1;
  }
  std::cout << "layer record tests passed\n";
  return 0;
}
