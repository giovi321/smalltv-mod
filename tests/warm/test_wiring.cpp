// Where the warm tint is switched, read from the source text: src/main.cpp and
// src/Gfx.cpp cannot run on this machine. Comments and all white space are
// removed first, as in tests/backlight/test_wiring.cpp.
//   - every panel init (gfxBegin) switches the tint off after the panel's own init
//   - the loop's restart switches it off first: the loader and other firmware
//     never write the panel's digital gamma, and a restart does not reset it
//   - the loop sets it after the night-mode state machine, and after the
//     safe-mode return, so safe mode never turns it on
// c++ -std=c++11 -Wall -Wextra -Werror -g tests/warm/test_wiring.cpp -o /tmp/smalltv-warm-wiring
// Run it from the repository root.
#include <cstdio>
#include <fstream>
#include <string>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static const size_t npos = std::string::npos;

// The source without `//` comments and without any white space.
static std::string squeezed(const std::string& path) {
  std::ifstream f(path.c_str());
  std::string line, out;
  while (std::getline(f, line)) {
    const size_t comment = line.find("//");
    if (comment != npos) line.erase(comment);
    for (size_t i = 0; i < line.size(); ++i)
      if (line[i] != ' ' && line[i] != '\t' && line[i] != '\r') out += line[i];
  }
  return out;
}
static int count(const std::string& hay, const std::string& needle) {
  int n = 0;
  for (size_t p = hay.find(needle); p != npos; p = hay.find(needle, p + needle.size())) ++n;
  return n;
}
// The body of the function whose signature is `sig`: from its `{` to the matching `}`.
static std::string body(const std::string& src, const std::string& sig) {
  const size_t at = src.find(sig);
  if (at == npos) return "";
  const size_t open = src.find('{', at);
  if (open == npos) return "";
  int depth = 0;
  for (size_t i = open; i < src.size(); ++i) {
    if (src[i] == '{') ++depth;
    else if (src[i] == '}' && --depth == 0) return src.substr(open, i - open + 1);
  }
  return "";
}

int main() {
  const std::string gfx = squeezed("src/Gfx.cpp");
  const std::string main = squeezed("src/main.cpp");
  CHECK(!gfx.empty() && !main.empty());

  // gfxBegin: the panel's init, then the tint forgotten and switched off.
  const std::string begin = body(gfx, "voidgfxBegin(constSettings&s)");
  const size_t init = begin.find("gfx->begin();");
  const size_t off = begin.find("warmForget();gfxSetWarm(false);");
  CHECK(init != npos && off != npos && init < off);

  // loop: one restart, with the tint switched off before it.
  const std::string loop = body(main, "voidloop()");
  CHECK(count(main, "ESP.restart(") == 1);
  const size_t due = loop.find("if(webPortalRebootDue()){");
  const size_t warmOff = loop.find("gfxSetWarm(false);", due);
  const size_t restart = loop.find("ESP.restart();", due);
  CHECK(due != npos && warmOff != npos && restart != npos && warmOff < restart);

  // loop: the tint follows night mode, after the state machine and after the
  // safe-mode return. It is set in one place only.
  const std::string set = "gfxSetWarm(smalltv::warmWanted(g_settings.clock.nightWarm,clockNightActive()));";
  const size_t safe = loop.find("if(g_safeMode){");
  const size_t service = loop.find("clockService(g_settings);");
  const size_t follow = loop.find(set);
  CHECK(safe != npos && service != npos && follow != npos);
  CHECK(safe < service && service < follow);
  CHECK(count(main, "gfxSetWarm(") == 2);

  if (failures) { std::printf("%d warm wiring checks failed\n", failures); return 1; }
  std::printf("warm wiring tests passed\n");
  return 0;
}
