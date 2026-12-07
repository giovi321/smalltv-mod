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
#include "ThemeEngine.h"
#include <cassert>
#include <cstdio>
#include <iostream>
#include <string>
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

int main() {
  testContent();
  testLocalizedContent();
  testContentShown();
  if (failures) {
    fprintf(stderr, "%d checks failed\n", failures);
    return 1;
  }
  std::cout << "layer record tests passed\n";
  return 0;
}
