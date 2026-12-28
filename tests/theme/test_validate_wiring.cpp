// Which code asks Package::validate() and which asks Package::load() (a check on the sources: the handlers need the
// device's web server and file system, so the host cannot run them; test_validate_heap.cpp runs the two catalog
// functions for real).
//   - install (validateStaged in ThemeWeb.cpp), select (selectVerdict), the theme list and delete
//     (inspectInstalledTheme, in ThemeCatalog.h) and the grant of the device location (grantVerdict, the same file)
//     only check a package, so they run validate() and hold no Theme;
//   - the loop's load (ThemeMode::service) is the one that keeps a theme: it runs load().
#include <cstdio>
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
static bool has(const std::string& s, const char* what) { return s.find(what) != std::string::npos; }

int main() {
  const std::string web = slurp("src/features/theme/ThemeWeb.cpp");
  const std::string catalog = slurp("src/features/theme/ThemeCatalog.h");
  const std::string mode = slurp("src/features/theme/ThemeMode.cpp");
  const std::string staged = body(web, "bool validateStaged(");
  const std::string select = body(catalog, "inline SelectVerdict selectVerdict(");
  const std::string inspect = body(catalog, "inline InstalledTheme inspectInstalledTheme(");
  const std::string grant = body(catalog, "inline GrantVerdict grantVerdict(");
  CHECK(!staged.empty() && !select.empty() && !inspect.empty() && !grant.empty() && !mode.empty(), "a function was not found");

  CHECK(has(staged, "package.validate("), "the install does not call validate()");
  CHECK(has(select, "package.validate("), "selectVerdict() does not call validate()");
  CHECK(has(inspect, "package.validate("), "inspectInstalledTheme() does not call validate()");
  // They keep a summary of the theme, not the theme: a Theme on their stack is 192 B of the loop's 4 KB.
  CHECK(has(staged, "smalltv::ThemeSummary theme;") && !has(staged, "smalltv::Theme theme;"), "validateStaged() holds a theme");
  CHECK(has(select, "ThemeSummary theme;") && !has(select, " Theme theme;"), "selectVerdict() holds a theme");
  CHECK(has(inspect, "ThemeSummary theme;") && !has(inspect, " Theme theme;"), "inspectInstalledTheme() holds a theme");
  CHECK(!has(staged, ".load(") && !has(select, ".load(") && !has(inspect, ".load("), "a check still loads the package");
  // The grant (POST /api/themes/location with "allow": true) is a check too: it needs the hosts and the identity of the
  // package, which validate() gives (ThemeSummary::hosts), so it holds a summary and not a Theme (a load keeps every layer
  // on the heap: the bundled theme took 528 B more heap than the select, the test of the heap says so). Its summary is
  // taken from the heap with the nothrow new, not on the 4 KB loop stack (tests/theme/check_grant_stack.sh).
  CHECK(has(grant, "package.validate("), "grantVerdict() does not call validate()");
  CHECK(!has(grant, ".load("), "grantVerdict() loads the package");
  CHECK(has(grant, "ThemeSummary") && !has(grant, "<Theme>") && !has(grant, "Theme theme"), "grantVerdict() holds a theme, not a summary");
  CHECK(has(grant, "new (std::nothrow) ThemeSummary"), "grantVerdict() does not take its summary from the heap with the nothrow new");
  // The list's check (the one function the list calls for a package its index does not cover) is a check too, and it is the
  // deepest route on the 4 KB loop stack unless it keeps nothing but what it needs on it: no Theme, no entry of
  // inspectInstalledTheme() (five strings and more), and its summary and its error text on the heap with the nothrow
  // new, as the grant's (tests/theme/check_grant_stack.sh holds the result to the select's depth).
  const std::string listed = body(catalog, "inline bool inspectListed(");
  CHECK(!listed.empty(), "inspectListed() not found");
  CHECK(has(listed, "package.validate("), "inspectListed() does not call validate()");
  CHECK(!has(listed, ".load(") && !has(listed, "inspectInstalledTheme(") && !has(listed, "InstalledTheme "), "inspectListed() loads the package or holds an InstalledTheme");
  CHECK(!has(listed, "<Theme>") && !has(listed, "Theme theme") && !has(listed, "ThemeSummary theme"), "inspectListed() holds a theme");
  CHECK(has(listed, "new (std::nothrow) ListedCheck"), "inspectListed() does not take its summary from the heap with the nothrow new");
  CHECK(!has(listed, "ThemeSummary summary") && !has(listed, "ThemeSummary info"), "inspectListed() holds a summary in its frame");
  const std::string into = body(web, "__attribute__((noinline)) bool inspectInto(");
  CHECK(has(into, "smalltv::inspectListed("), "inspectInto() does not call inspectListed()");
  // Only the loop keeps a theme.
  CHECK(has(mode, "package_->load("), "ThemeMode::service() does not load the package");
  CHECK(!has(mode, "package_->validate(") && !has(mode, ".validate("), "ThemeMode runs validate()");
  CHECK(!has(web, ".load("), "ThemeWeb.cpp loads a package");

  if (failures) return 1;
  puts("validate wiring tests passed");
  return 0;
}
