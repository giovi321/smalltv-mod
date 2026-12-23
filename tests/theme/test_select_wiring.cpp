// POST /api/themes/select (issue #212): what the handler answers for a load
// that fails, and that select and delete decide "out of memory" the same way.
//
// selectTheme() needs the device's web server and file system, so the host
// cannot run it. This test reads the sources: the decision itself is
// selectVerdict() in ThemeCatalog.h, run for real in test_load_oom.cpp.
//
// The answers:
//   out of memory         503  "Not enough memory to load this theme now; nothing was changed. Try again, or restart the device first."
//   a real load error     400  the loader's own text
//   ID not the file name  400  "the package's ID does not match its file name"
// and in all three the selection and the saved settings stay as they are.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++failures; printf("FAIL %s:%d: %s -- ", __FILE__, __LINE__, #cond); printf(__VA_ARGS__); printf("\n"); } } while (0)

static std::string slurp(const char* path) {
  std::ifstream f(path);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}
// The text of the function that starts with `head`, up to its closing brace in column 0.
static std::string body(const std::string& src, const std::string& head) {
  const size_t at = src.find(head);
  if (at == std::string::npos) return "";
  const size_t end = src.find("\n}", at);
  return src.substr(at, end == std::string::npos ? std::string::npos : end - at);
}
static bool before(const std::string& s, const std::string& a, const std::string& b) {
  const size_t pa = s.find(a), pb = s.find(b);
  return pa != std::string::npos && pb != std::string::npos && pa < pb;
}
static size_t count(const std::string& s, const std::string& what) {
  size_t n = 0;
  for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + what.size())) ++n;
  return n;
}

int main() {
  const std::string web = slurp("src/features/theme/ThemeWeb.cpp");
  const std::string catalog = slurp("src/features/theme/ThemeCatalog.h");
  const std::string select = body(web, "void selectTheme()");
  CHECK(!select.empty(), "selectTheme() not found");
  CHECK(!catalog.empty(), "ThemeCatalog.h not found");

  // The decision is the shared pure function, not a load of the handler's own.
  CHECK(select.find("smalltv::selectVerdict(") != std::string::npos, "selectTheme() does not call selectVerdict()");
  CHECK(select.find(".load(") == std::string::npos, "selectTheme() still loads the package by itself");
  CHECK(select.find("Invalid installed theme") == std::string::npos, "the one answer for every failure is still there");

  // Memory: 503 with the exact text, for the MemoryError verdict.
  // The two long texts are flash strings, F("..."): on the ESP8266 a plain literal is kept in RAM
  // (CONTRIBUTING: "long strings go in flash"); the first version of this change cost 132 B of RAM.
  const std::string memoryText =
      "reply(503, F(\"Not enough memory to load this theme now; nothing was changed. Try again, or restart the device first.\"));";
  CHECK(count(select, memoryText) == 1, "the 503 and its text are not there exactly once");
  CHECK(before(select, "SelectVerdict::MemoryError", memoryText), "the 503 is not tied to MemoryError");
  // A real load error: 400 with the load's own text.
  const std::string loadText = "reply(400, error.c_str());";
  CHECK(count(select, loadText) == 1, "the 400 with the loader's text is not there exactly once");
  CHECK(before(select, "SelectVerdict::LoadError", loadText), "the loader's text is not tied to LoadError");
  // The ID mismatch has a text of its own.
  const std::string idText = "reply(400, F(\"the package's ID does not match its file name\"));";
  CHECK(count(select, idText) == 1, "the 400 for the ID mismatch is not there exactly once");
  CHECK(before(select, "SelectVerdict::IdMismatch", idText), "the ID mismatch text is not tied to IdMismatch");
  CHECK(select.find("reply(404, F(\"Theme not installed\"));") != std::string::npos, "the 404 for a missing file is gone");

  // Nothing changes before the three answers: the selection, the settings, the
  // pending save and the redraw all come after them.
  for (const char* change : {"g_themeMode.rememberPrevious(", "settings->themeId = id;", "settings->mode = MODE_THEME;",
                             "g_themeMode.saveAfterLoad(id);", "clockReapply(", "g_themeMode.clearRefusal(", "appInvalidate();",
                             "reply(200, id);"}) {
    CHECK(before(select, memoryText, change), "the 503 comes after %s", change);
    CHECK(before(select, loadText, change), "the load error comes after %s", change);
    CHECK(before(select, idText, change), "the ID mismatch comes after %s", change);
  }
  CHECK(select.find("saveSettings(") == std::string::npos, "selectTheme() saves the settings");
  // Each of the three failure answers returns at once.
  for (const std::string* text : {&memoryText, &loadText, &idText}) {
    const size_t at = select.find(*text);
    size_t next = at == std::string::npos ? at : at + text->size();
    while (next != std::string::npos && next < select.size() && strchr(" \n\t", select[next])) ++next;
    CHECK(at != std::string::npos && select.compare(next, 7, "return;") == 0, "no return right after: %s", text->c_str());
  }

  // Select and delete decide "out of memory" with the same function.
  const std::string verdict = body(catalog, "inline SelectVerdict selectVerdict(");
  CHECK(!verdict.empty(), "selectVerdict() not found in ThemeCatalog.h");
  CHECK(verdict.find("isMemoryError(") != std::string::npos, "selectVerdict() does not call isMemoryError()");
  const std::string inspect = body(catalog, "inline InstalledTheme inspectInstalledTheme(");
  CHECK(!inspect.empty(), "inspectInstalledTheme() not found");
  CHECK(inspect.find("isMemoryError(") != std::string::npos, "inspectInstalledTheme() does not call isMemoryError()");
  const std::string del = body(catalog, "inline DeleteVerdict deleteVerdict(");
  CHECK(!del.empty(), "deleteVerdict() not found");
  CHECK(del.find("inspectInstalledTheme(") != std::string::npos, "deleteVerdict() does not go through inspectInstalledTheme()");
  CHECK(del.find("NoMemory") == std::string::npos && verdict.find("NoMemory") == std::string::npos, "a verdict tests the text by itself");
  // One place spells the test: isMemoryError() itself.
  CHECK(count(catalog, "find(\"NoMemory\")") == 1, "the NoMemory test is written %zu times in ThemeCatalog.h", count(catalog, "find(\"NoMemory\")"));
  CHECK(web.find("\"NoMemory\"") == std::string::npos, "ThemeWeb.cpp tests NoMemory by itself");

  // The web UI shows the reply text; no fixed text for the select answer.
  const std::string ui = slurp("src/webui.html");
  CHECK(!ui.empty(), "webui.html not found");
  CHECK(ui.find("Invalid installed theme") == std::string::npos, "webui.html has a fixed text for the select 400");
  const size_t at = ui.find("function themeRequest(");
  const std::string request = at == std::string::npos ? "" : ui.substr(at, ui.find('\n', at) - at);   // one line
  CHECK(request.find("throw new Error(d.error||") != std::string::npos, "themeRequest() does not show the reply's error text");

  if (failures) {
    printf("test_select_wiring: %d FAILED\n", failures);
    return 1;
  }
  printf("test_select_wiring: all checks passed\n");
  return 0;
}
