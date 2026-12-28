// What Package::load() answers for a set of good and bad packages: the verdict and the error text (or the
// theme's ID when it loads). The answers below were recorded from the loader before its per-layer checks were
// moved into functions of their own, so a change that alters a verdict or a text fails here, with the package's
// name. Packages: the made-up ones of package_cases.h, and the files named on the command line as
// <path>=<id> (the bundled themes and the series of tools/make_oom_theme.py: each must load, with that ID).
#include "package_cases.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
using namespace smalltv;
struct Row {
  const char* name;
  bool ok;
  const char* text;   // the theme's ID when `ok`, else the error text; a text that starts with '^' is only the start of it
};                      // (the rest of that one counts bytes of this machine's std::string and LocalizedText)
static bool sameText(const std::string& got, const char* pinned) {
  return pinned[0] == '^' ? got.compare(0, strlen(pinned) - 1, pinned + 1) == 0 : got == pinned;
}
static const Row pinned[] = {
    {"40 rectangles", true, "par"},
    {"41 rectangles (over the limit)", false, "layers: expected an array of at most 40 layers"},
    {"spec 1, one rectangle", true, "par"},
    {"empty layers", true, "par"},
    {"image with its asset", true, "par"},
    {"image without its asset (layer 2)", false, "layers[2].source: missing asset: p.png.sti"},
    {"text with a missing font (layer 3)", false, "layers[3].font: missing font: fonts/nofont.stf"},
    {"animation, frames missing", false, "layers[0].source: missing asset: anim/000.png.sti"},
    {"animation, wrong frame size", false, "layers[0].source: frame dimensions do not match width/height: anim/000.png.sti"},
    {"duplicate layer ID (layer 4)", false, "layers[4].id: duplicate layer ID"},
    {"bad layer type (layer 1)", false, "layers[1].type: expected text, image, animation or shape"},
    {"show rule with an unknown source (layer 5)", false, "layers[5].show[0].source: expected a declared data field or a time.* source"},
    {"show rule on a time source (layer 2)", true, "par"},
    {"no theme.json", false, "Invalid or truncated .stheme package"},
    {"no theme.json, one picture", false, "Missing theme.json"},
    {"not a package", false, "Invalid or truncated .stheme package"},
    {"40 texts of 128 characters", true, "par"},
    {"41 texts", false, "layers: expected an array of at most 40 layers"},
    {"spec 1, text, image, animation, shape", true, "par"},
    {"spec 2, circle, line, arc, hand, ticks", true, "par"},
    {"spec 1 with an arc", false, "layers[0].shape: arc, hand and ticks need \"spec\": 2"},
    {"36 show rules in 9 layers", true, "par"},
    {"37 show rules in 10 layers", false, "layers[9].show: expected at most 36 rules in a theme"},
    {"show rules on spec 1", false, "layers[0].show: needs \"spec\": 2"},
    {"5 show rules on one layer", false, "layers[0].show: expected 1 to 4 rules"},
    {"duplicate layer ID (layer 1)", false, "layers[1].id: duplicate layer ID"},
    {"duplicate layer ID (layer 39)", false, "layers[39].id: duplicate layer ID"},
    {"bad layer ID", false, "layers[0].id: use ASCII letters, digits, '-' or '_'"},
    {"bad theme ID", false, "theme.id: use ASCII letters, digits, '-' or '_'"},
    {"missing picture, one layer", false, "layers[0].source: missing asset: no.png.sti"},
    {"missing picture, second of two", false, "layers[1].source: missing asset: no.png.sti"},
    {"picture of 240 x 240", true, "par"},
    {"picture too wide", false, "Invalid or truncated .stheme package"},
    {"picture cut short", false, "Invalid or truncated .stheme package"},
    {"STI2 picture on spec 2", true, "par"},
    {"STI2 picture on spec 1", false, "p.png.sti: STI2 image needs \"spec\": 2"},
    {"STI2 file that no layer uses, spec 1", false, "unused.sti: STI2 image needs \"spec\": 2"},
    {"animation of 3 frames", true, "par"},
    {"animation, last frame missing", false, "layers[0].source: missing asset: anim/002.png.sti"},
    {"animation, wrong size in the second frame", false, "layers[0].source: frame dimensions do not match width/height: anim/001.png.sti"},
    {"animation, frames out of order", true, "par"},
    {"asset error in layer 1, bad type in layer 3", false, "layers[3].type: expected text, image, animation or shape"},
    {"asset error in layer 1, duplicate ID in layer 3", false, "layers[3].id: duplicate layer ID"},
    {"asset error before a font error", false, "layers[1].source: missing asset: no.png.sti"},
    {"font error before an asset error", false, "layers[1].source: missing asset: no.png.sti"},
    {"text with a font", true, "par"},
    {"two text layers, one font", true, "par"},
    {"a font on spec 1", false, "layers[0].font: needs \"spec\": 2"},
    {"font file that no layer uses, spec 1", false, "fonts/test.stf: font needs \"spec\": 2"},
    {"font file that no layer uses, spec 2", true, "par"},
    {"font named by a layer, file missing", false, "layers[0].font: missing font: fonts/test.stf"},
    {"font with a size as well", false, "layers[0].size: not allowed with a font, which sets the size"},
    {"missing font in layer 0, bad type in layer 2", false, "layers[2].type: expected text, image, animation or shape"},
    {"missing fonts in layers 1 and 3", false, "layers[1].font: missing font: fonts/nofont.stf"},
    {"missing pictures in layers 0 and 1", false, "layers[0].source: missing asset: no.png.sti"},
    {"STI2 on spec 1, picture missing in layer 1", false, "unused.sti: STI2 image needs \"spec\": 2"},
    {"font file on spec 1, picture missing in layer 1", false, "fonts/test.stf: font needs \"spec\": 2"},
    {"font of the same name as an image", false, "layers[0].font: missing font: fonts/test.stf"},
    {"4 fonts", true, "par"},
    {"5 font files", false, "fonts/f4.stf: more than 4 fonts in the package, the most a theme can use"},
    {"5 fonts named by layers", false, "fonts/f4.stf: more than 4 fonts in the package, the most a theme can use"},
    {"font cut short by 1 byte", false, "Invalid or truncated .stheme package"},
    {"font cut short to its header", false, "Invalid or truncated .stheme package"},
    {"font cut short to 11 bytes", false, "Invalid or truncated .stheme package"},
    {"font with 3 bytes too many", false, "Invalid or truncated .stheme package"},
    {"font line height 5", false, "fonts/test.stf: font baseline must be 1 to the line height"},
    {"font baseline 0", false, "fonts/test.stf: font baseline must be 1 to the line height"},
    {"font baseline over the line height", false, "fonts/test.stf: font baseline must be 1 to the line height"},
    {"font first code point 31", false, "Invalid or truncated .stheme package"},
    {"font with no glyphs", false, "Invalid or truncated .stheme package"},
    {"font fallback outside the range", false, "Invalid or truncated .stheme package"},
    {"font reserved byte set", false, "Invalid or truncated .stheme package"},
    {"glyph A with an advance of 0", false, "Invalid or truncated .stheme package"},
    {"glyph A with an advance of 121", false, "Invalid or truncated .stheme package"},
    {"glyph A with a wrong bitmap offset", false, "Invalid or truncated .stheme package"},
    {"glyph A left + width over its advance", false, "Invalid or truncated .stheme package"},
    {"glyph A top + rows over the line height", false, "Invalid or truncated .stheme package"},
    {"glyph A with its last record byte set", false, "Invalid or truncated .stheme package"},
    {"glyph A with a padding nibble set", false, "Invalid or truncated .stheme package"},
    {"glyph B with an advance and no ink (a space)", true, "par"},
    {"glyph C (a space) with an advance of 121", false, "Invalid or truncated .stheme package"},
    {"font whose fallback has no glyph", false, "Invalid or truncated .stheme package"},
    {"font with a wrong magic", false, "Invalid or truncated .stheme package"},
    {"manifest, good", true, "par"},
    {"manifest cut at 0", false, "Invalid or truncated .stheme package"},
    {"manifest cut at 1", false, "theme.json: IncompleteInput at byte 1"},
    {"manifest cut at 8", false, "theme.json: IncompleteInput at byte 8"},
    {"manifest cut at 20", false, "theme.json: IncompleteInput at byte 20"},
    {"manifest cut at 60", false, "theme.json: IncompleteInput at byte 60"},
    {"manifest cut at 167", false, "theme.json: IncompleteInput at byte 167"},
    {"manifest cut at 331", false, "theme.json: IncompleteInput at byte 331"},
    {"manifest cut at 333", false, "theme.json: IncompleteInput at byte 333"},
    {"manifest with a # at 1", false, "theme.json: InvalidInput at byte 2"},
    {"manifest with a # at 10", false, "theme.json: InvalidInput at byte 11"},
    {"manifest with a # at 70", false, "theme.json: InvalidInput at byte 71"},
    {"manifest with a # at 167", false, "layers[0].shape: expected a string"},
    {"manifest with a # at 332", false, "theme.json: InvalidInput at byte 333"},
    {"manifest with trailing text", false, "theme.json: trailing content after manifest"},
    {"manifest with trailing white space", true, "par"},
    {"manifest, empty", false, "Invalid or truncated .stheme package"},
    {"manifest, an array", false, "theme.json: expected standard JSON object syntax"},
    {"manifest, unknown root key", false, "extra: unknown field"},
    {"manifest, no layers key", false, "layers: expected an array of at most 40 layers"},
    {"manifest, layers is an object", false, "layers: expected an array of at most 40 layers"},
    {"manifest, layer is not an object", false, "layers[0]: expected an object"},
    {"manifest, spec 3", false, "spec: expected an integer from 1 to 2"},
    {"manifest, spec 0", false, "spec: expected an integer from 1 to 2"},
    {"manifest, width 241", false, "display.width: expected an integer from 240 to 240"},
    {"manifest, a layer in the 40th place is bad", false, "layers[39].width: expected an integer from 1 to 240"},
    {"manifest, nesting too deep in a layer", false, "theme.json: TooDeep at byte 269"},
    {"manifest of 16,384 bytes", true, "par"},
    {"manifest of 16,385 bytes", false, "Invalid or truncated .stheme package"},
    {"manifest of 70,000 bytes", false, "Invalid or truncated .stheme package"},
    {"a data source and a text that shows it", true, "par"},
    {"a text that names an undeclared source", false, "layers[0].value: use printable ASCII and declared clock/data variables only"},
    {"a data source with an https URL and no opt-in", false, "data[0].insecureTls: set true to acknowledge that HTTPS certificate validation is unavailable"},
    {"a show rule on a declared field", true, "par"},
    {"a binding on a declared field", true, "par"},
    {"a binding on an undeclared field", false, "layers[0].bind.width.source: expected a declared data field"},
    {"a text in two languages", true, "par"},
    {"a text in a language that is unknown", false, "layers[0].value: unknown language xx, expected en, pt, es, fr, de, it or ru"},
    {"a text in two languages on spec 1", false, "layers[0].value: a text per language needs spec 2"},
    {"a text in two languages without en", false, "layers[0].value: the en text is required"},
    {"20 layers of 3 languages (translation budget)", false, "^layers[5].value: the translations of a theme share 1024 bytes of RAM, "},
    {"2 layers of 3 languages", true, "par"},
    {"translations, then a missing picture", false, "layers[2].source: missing asset: no.png.sti"},
    {"two data sources, none sends the location", true, "par"},
    {"one location source", true, "par"},
    {"a plain source, then a location source", true, "par"},
    {"two location sources, two hosts", true, "par"},
    {"a host that comes again", true, "par"},
    {"four location sources, four hosts", true, "par"},
    {"a location host of 96 bytes", true, "par"},
    {"a location host of 97 bytes", false, "data[0].url: the host of a \"location\" source is at most 96 bytes"},
};
static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++failures; printf("FAIL %s:%d: %s -- ", __FILE__, __LINE__, #cond); printf(__VA_ARGS__); printf("\n"); } } while (0)
int main(int argc, char** argv) {
  std::map<std::string, const Row*> rows;
  for (const Row& r : pinned) rows[r.name] = &r;
  CHECK(rows.size() == sizeof(pinned) / sizeof(pinned[0]), "two rows have the same name");
  const std::vector<cases::Case> all = cases::madeUp();
  size_t ok = 0, refused = 0;
  for (const cases::Case& c : all) {
    auto row = rows.find(c.name);
    CHECK(row != rows.end(), "no pinned answer for \"%s\"", c.name.c_str());
    if (row == rows.end()) continue;
    cases::MemSource source;
    source.bytes = c.bytes;
    Package package(source);
    Theme theme;
    theme.id = "kept";
    std::string error = "stale";
    const bool loaded = package.load(theme, error);
    CHECK(loaded == row->second->ok, "\"%s\": load answered %s, pinned %s (text '%s')", c.name.c_str(), loaded ? "ok" : "refused",
          row->second->ok ? "ok" : "refused", loaded ? theme.id.c_str() : error.c_str());
    if (loaded != row->second->ok) continue;
    if (loaded) {
      ++ok;
      CHECK(theme.id == row->second->text, "\"%s\": ID '%s', pinned '%s'", c.name.c_str(), theme.id.c_str(), row->second->text);
      CHECK(error.empty(), "\"%s\": a loaded package left the text '%s'", c.name.c_str(), error.c_str());
    } else {
      ++refused;
      CHECK(sameText(error, row->second->text), "\"%s\": text '%s', pinned '%s'", c.name.c_str(), error.c_str(), row->second->text);
      CHECK(theme.id == "kept", "\"%s\": a refused package changed the caller's theme", c.name.c_str());
    }
  }
  CHECK(rows.size() == all.size(), "%zu pinned answers for %zu packages", rows.size(), all.size());
  size_t files = 0;
  for (int i = 1; i < argc; ++i) {
    const char* eq = strrchr(argv[i], '=');
    if (!eq) { CHECK(false, "argument '%s' is not <path>=<id>", argv[i]); continue; }
    const std::string path(argv[i], eq - argv[i]);
    std::ifstream in(path, std::ios::binary);
    cases::MemSource source;
    source.bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    CHECK(!source.bytes.empty(), "cannot read %s", path.c_str());
    Package package(source);
    Theme theme;
    std::string error;
    const bool loaded = package.load(theme, error);
    CHECK(loaded && theme.id == eq + 1, "%s: %s '%s', expected the ID '%s'", path.c_str(), loaded ? "loaded with ID" : "refused:", loaded ? theme.id.c_str() : error.c_str(), eq + 1);
    ++files;
  }
  printf("package verdicts: %zu made-up packages (%zu load, %zu refused), %zu files, %d failures\n", all.size(), ok, refused, files, failures);
  if (failures) return 1;
  puts("package verdict tests passed");
  return 0;
}
