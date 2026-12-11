// What the theme list and the theme delete do when the heap is short.
//
// The heap is capped the way the ESP8266 charges it: every allocation takes
// whole 8-byte blocks plus a 4-byte header, and one that would take the live
// total over the cap fails. A failed malloc returns null (ArduinoJson then
// reports NoMemory); a failed operator new aborts, as the ESP8266 core does.
// Every capped case runs in its own child process, so an abort can be told
// from a clean answer. Build with -m32 and the two flags in run.sh (T56: a
// double still aligns differently from the device, a few hundred bytes for
// themes with doubles).
//
// Item UP26. On the device, deleting the running 32x65 and 26x128 packages
// (8,912 / 7,208 B free) answered 200 and cleared the stored id; 32x12 (15,784
// B free) answered 409. The cause: the second load ran out of memory, the load
// returned false, and the delete read "false" as "invalid package".
//
//   test_load_oom                          the checks (run.sh); the packages are
//                                          made by tools/make_oom_theme.py into
//                                          OOM_DIR (default /tmp, smalltv-oom-<L>x<C>.stheme)
//   test_load_oom table                    the numbers of the item, for reading
//   test_load_oom verdict <pkg|-> <running 0/1> <cap>   one deleteVerdict() case (child)
//   test_load_oom select <pkg|-|trunc:pkg> <id> <cap>   one selectVerdict() case (child)
//
// Issue #212: POST /api/themes/select answered 400 "Invalid installed theme" for
// a load that only ran out of memory. selectVerdict() tells the three failures
// apart (MemoryError, LoadError, IdMismatch); the sweeps below run it, with the
// real Package::load(), under the same cap as deleteVerdict().
#include "ThemeCatalog.h"
#include "ThemePackage.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <malloc.h>
#include <new>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>
using namespace smalltv;

static size_t live = 0, cap = 0, failedMalloc = 0;
static bool counting = false;
static size_t charge(void* p) { return p ? (malloc_usable_size(p) + 4 + 7) / 8 * 8 : 0; }
extern "C" {
void* __real_malloc(size_t);
void __real_free(void*);
void* __real_realloc(void*, size_t);
void* __wrap_malloc(size_t n) {
  if (!counting) return __real_malloc(n);
  void* p = __real_malloc(n);
  if (p && live + charge(p) > cap) {
    __real_free(p);
    ++failedMalloc;
    return nullptr;
  }
  live += charge(p);
  return p;
}
void __wrap_free(void* p) {
  if (counting && p) live -= charge(p);
  __real_free(p);
}
void* __wrap_realloc(void* p, size_t n) {
  if (!counting) {
    void* q = __real_malloc(n);
    if (q && p) {
      size_t keep = malloc_usable_size(p) < n ? malloc_usable_size(p) : n;
      memcpy(q, p, keep);
      __real_free(p);
    }
    return q;
  }
  if (!p) return __wrap_malloc(n);
  // A shrink (a size that fits the old block) never fails: it goes to the real realloc, which does it in place, as a real
  // allocator does. ArduinoJson 7.4.3 relies on that (StringBuilder::save(): "realloc to smaller can't fail") and writes
  // through a null pointer when it does fail (StringPool::add(); ArduinoJson issue #2236). With the shrink as a second
  // block under the cap, 90 of 565 children were killed by a signal (SIGSEGV).
  if (n <= malloc_usable_size(p)) {
    const size_t before = charge(p);
    void* q = __real_realloc(p, n);
    if (q) live = live - before + charge(q);
    return q;
  }
  // The device's realloc may grow in place; this one always allocates the new
  // block while the old one is still held, which is the stricter reading (for a grow).
  void* q = __real_malloc(n);
  if (q && live + charge(q) > cap) {
    __real_free(q);
    ++failedMalloc;
    return nullptr;   // the old block stays valid, as with a real realloc
  }
  if (!q) return nullptr;
  size_t keep = malloc_usable_size(p) < n ? malloc_usable_size(p) : n;
  memcpy(q, p, keep);
  live = live - charge(p) + charge(q);
  __real_free(p);
  return q;
}
}
// ESP8266 core: a failed new aborts. Exit code 77 tells the parent.
void* operator new(size_t n) {
  void* p = malloc(n);
  if (!p) {
    fprintf(stderr, "ABORT: new(%zu) failed with %zu B live of %zu\n", n, live, cap);
    _exit(77);
  }
  return p;
}
void operator delete(void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }

struct FileSource : Source {
  std::string bytes;
  explicit FileSource(const char* path) {
    std::ifstream in(path, std::ios::binary);
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  uint32_t size() const override { return bytes.size(); }
  bool read(uint32_t offset, void* out, size_t count) override {
    if (offset > bytes.size() || count > bytes.size() - offset) return false;
    memcpy(out, bytes.data() + offset, count);
    return true;
  }
};

// Exit codes of a child: the verdict, or one of these.
enum { Aborted = 77, Unreadable = 99 };
static const char* verdictName(int code) {
  switch (code) {
    case 0: return "Keep (409)";
    case 1: return "Remove (200, clears the id)";
    case 2: return "CouldNotCheck";
    case Aborted: return "ABORT";
    default: return "other";
  }
}
static_assert(static_cast<int>(DeleteVerdict::Keep) == 0 && static_cast<int>(DeleteVerdict::Remove) == 1 &&
                  static_cast<int>(DeleteVerdict::CouldNotCheck) == 2, "exit codes");

// One deleteVerdict() call on a package that is selected and on screen, with
// the heap capped as the call starts. "-" is a package that really is invalid.
static int verdictCase(const char* path, bool running, size_t limit) {
  FileSource source(!strcmp(path, "-") ? "/nonexistent" : path);
  if (!strcmp(path, "-")) source.bytes = "STH1 not a package at all";
  else if (source.bytes.empty()) { fprintf(stderr, "cannot read %s\n", path); return Unreadable; }
  // The id is the file's name, as installed; the test packages are all "oom-test".
  std::string id = "oom-test";
  const std::string name = path;
  if (name.find("smalltv-oom-") == std::string::npos && name != "-") {
    const size_t slash = name.rfind('/');
    id = name.substr(slash == std::string::npos ? 0 : slash + 1);
    id = id.substr(0, id.rfind(".stheme"));
  }
  live = 0;
  cap = limit;
  failedMalloc = 0;
  counting = true;
  DeleteVerdict v = deleteVerdict(running, source, id);
  counting = false;
  printf("verdict=%d failedMalloc=%zu\n", static_cast<int>(v), failedMalloc);
  if (v == DeleteVerdict::Remove && !running) {   // say why, for the reader of a failure
    live = 0;
    counting = true;
    InstalledTheme again = inspectInstalledTheme(source, id);
    counting = false;
    printf("error='%s'\n", again.error.c_str());
  }
  return static_cast<int>(v);
}

static_assert(static_cast<int>(SelectVerdict::Ok) == 0 && static_cast<int>(SelectVerdict::MemoryError) == 1 &&
                  static_cast<int>(SelectVerdict::LoadError) == 2 && static_cast<int>(SelectVerdict::IdMismatch) == 3, "exit codes");

// One selectVerdict() call, the heap capped as the call starts. `path` is a
// package file, "-" (a file that is not a package), or "trunc:<file>" (the
// first half of a package). Prints the verdict and the error text; then, with
// all the heap, the text the loader gives for the same bytes; then what
// deleteVerdict() says under the same cap. Each line is flushed, so one that
// aborts later does not take the earlier lines with it.
static int selectCase(const char* path, const char* id, size_t limit) {
  FileSource source("/nonexistent");
  if (!strcmp(path, "-")) {
    source.bytes = "STH1 not a package at all";
  } else {
    const bool half = !strncmp(path, "trunc:", 6);
    FileSource file(half ? path + 6 : path);
    if (file.bytes.empty()) { fprintf(stderr, "cannot read %s\n", path); return Unreadable; }
    source.bytes = file.bytes;
    if (half) source.bytes.resize(source.bytes.size() / 2);
  }
  live = 0;
  cap = limit;
  failedMalloc = 0;
  counting = true;
  std::string error;
  SelectVerdict v = selectVerdict(source, id, error);
  counting = false;
  printf("verdict=%d failedMalloc=%zu\nerror='%s'\n", static_cast<int>(v), failedMalloc, error.c_str());
  fflush(stdout);
  {
    Package own(source);
    Theme theme;
    std::string text;
    own.load(theme, text);
    printf("loader='%s'\n", text.c_str());
    fflush(stdout);
  }
  live = 0;
  counting = true;
  DeleteVerdict d = deleteVerdict(false, source, id);
  counting = false;
  printf("delete=%d\n", static_cast<int>(d));
  fflush(stdout);
  return static_cast<int>(v);
}

// A segfault in a child is reported with its stack, so it can be told from a
// plain "other".
#include <csignal>
#include <execinfo.h>
static void onSegv(int) {
  void* frames[24];
  int n = backtrace(frames, 24);
  backtrace_symbols_fd(frames, n, 2);
  _exit(139);
}

// The children that were started, and how many of them were killed by a signal (the handler above gives 139 for a SIGSEGV).
// The first few are printed with the stack the child wrote.
static size_t children = 0, deaths = 0;
static int noteChild(int code, const char* what, const char* path, size_t limit, const std::string& out) {
  ++children;
  if (code > 128) {
    ++deaths;
    if (deaths <= 3) printf("child killed by signal %d: %s, %s, cap %zu B:\n%s\n", code - 128, what, path, limit, out.c_str());
  }
  return code;
}

static int runChild(const char* self, const char* path, bool running, size_t limit, std::string& out) {
  char capText[32];
  snprintf(capText, sizeof capText, "%zu", limit);
  int pipefd[2];
  if (pipe(pipefd)) return -1;
  pid_t pid = fork();
  if (pid == 0) {
    dup2(pipefd[1], 1);
    dup2(pipefd[1], 2);
    close(pipefd[0]);
    execl(self, self, "verdict", path, running ? "1" : "0", capText, (char*)nullptr);
    _exit(Unreadable);
  }
  close(pipefd[1]);
  char buf[512];
  ssize_t n;
  out.clear();
  while ((n = read(pipefd[0], buf, sizeof buf)) > 0) out.append(buf, n);
  close(pipefd[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  return noteChild(WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status), "verdict", path, limit, out);
}

// One selectCase() in a child. The answer is in `out`; the exit code is the
// verdict, or Aborted / Unreadable / a signal.
static int runSelect(const char* self, const char* path, const char* id, size_t limit, std::string& out) {
  char capText[32];
  snprintf(capText, sizeof capText, "%zu", limit);
  int pipefd[2];
  if (pipe(pipefd)) return -1;
  pid_t pid = fork();
  if (pid == 0) {
    dup2(pipefd[1], 1);
    dup2(pipefd[1], 2);
    close(pipefd[0]);
    execl(self, self, "select", path, id, capText, (char*)nullptr);
    _exit(Unreadable);
  }
  close(pipefd[1]);
  char buf[512];
  ssize_t n;
  out.clear();
  while ((n = read(pipefd[0], buf, sizeof buf)) > 0) out.append(buf, n);
  close(pipefd[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  return noteChild(WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status), "select", path, limit, out);
}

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

static std::string package(const char* name) {
  const char* dir = getenv("OOM_DIR") ? getenv("OOM_DIR") : "/tmp";
  return std::string(dir) + "/smalltv-oom-" + name + ".stheme";
}

// The numbers the item asks for: the smallest cap at which a package loads.
// (A host figure: see the notes in reports/agents/tl50.md.)
static size_t loadsFrom(const char* self, const std::string& path) {
  std::string out;
  size_t lo = 0, hi = 1u << 24;
  while (hi - lo > 8) {
    size_t mid = (lo + hi) / 2;
    if (runChild(self, path.c_str(), false, mid, out) == 0) hi = mid; else lo = mid;
  }
  return hi;
}

static void testDelete(const char* self) {
  struct Row { const char* pkg; size_t cap; };
  // The device's free heap with the theme running, from the item.
  const Row rows[] = {{"32x65", 8912}, {"26x128", 7208}, {"32x12", 15784}};
  for (const Row& r : rows) {
    const std::string path = package(r.pkg);
    std::string out;
    // Not running, all the heap there is: every one of them is valid.
    int whole = runChild(self, path.c_str(), false, 1u << 24, out);
    CHECK(whole == 0, "%s with all the heap: %s %s", r.pkg, verdictName(whole), out.c_str());
    // Running: the answer is 409, and the call must not parse at all. A cap of
    // 1 byte lets no allocation through, so any parse would fail or abort.
    int running = runChild(self, path.c_str(), true, 1, out);
    CHECK(running == 0, "%s running, 1 B of heap: %s %s", r.pkg, verdictName(running), out.c_str());
    CHECK(out.find("failedMalloc=0") != std::string::npos, "%s running: the call allocated: %s", r.pkg, out.c_str());
    // Running, at the device's own free heap.
    int atDevice = runChild(self, path.c_str(), true, r.cap, out);
    CHECK(atDevice == 0, "%s running at %zu B: %s %s", r.pkg, r.cap, verdictName(atDevice), out.c_str());
  }
}

// A package that is valid must never be removed because the heap was short.
// It is not running here, so it is read; the heap is cut a little at a time
// from "enough" down to "far too little".
static void testCouldNotCheck(const char* self) {
  // The bundled spec 2 theme goes through the translation-counting pass too.
  for (const char* pkg : {"32x65", "26x128", "32x12", "bundled"}) {
    const std::string path = !strcmp(pkg, "bundled") ? "examples/themes/bebas-clock.stheme" : package(pkg);
    std::string out;
    const size_t needs = loadsFrom(self, path);
    CHECK(needs > 2048 && needs < 16384, "%s: the load needs %zu B, not a sensible number", pkg, needs);
    if (needs <= 2048 || needs >= 16384) continue;   // no sweep over a package that never loads
    size_t clean = 0, removed = 0;
    // From 512 B: even a heap far below what a device has must not turn a
    // valid package into a removable one. (Aborts and crashes inside
    // ArduinoJson itself, seen below about 2 KB, are not a verdict.)
    for (size_t c = 512; c < needs; c += 64) {
      int v = runChild(self, path.c_str(), false, c, out);
      if (v == 2) ++clean;
      if (v == 1) {
        ++removed;
        CHECK(false, "%s at %zu B: a valid package would be removed: %s", pkg, c, out.c_str());
      }
    }
    // The sweep must reach the clean "false" case at least once, or it proves nothing.
    CHECK(clean > 0, "%s: no cap gave CouldNotCheck", pkg);
    (void)removed;
    // At the cap that fits, it is kept, not "could not check".
    int fits = runChild(self, path.c_str(), false, needs, out);
    CHECK(fits == 0, "%s at %zu B: %s %s", pkg, needs, verdictName(fits), out.c_str());
  }
  // The device's own cases: not running, heap short, never Remove. The caps are the heap the check had in the item (32x65: 8,000 B,
  // 26x128: 7,208 B). A smaller Layer (issue #183) moves two things. A package that needs less than its cap is kept, the better
  // answer: the case then expects Keep. And a cap just under the need can end in an allocation that has no check (the sweep above
  // lets such an abort pass), so a case that does not answer cleanly takes the nearest cap below it, in 64 B steps, that does.
  std::string out;
  const struct { const char* pkg; size_t cap; } deviceCases[] = {{"32x65", 8000}, {"26x128", 7208}};
  for (const auto& c : deviceCases) {
    const std::string path = package(c.pkg);
    const size_t needs = loadsFrom(self, path);
    size_t at = c.cap;
    int v = runChild(self, path.c_str(), false, at, out);
    while (v != 0 && v != 2 && at > c.cap - 1024) v = runChild(self, path.c_str(), false, at -= 64, out);
    printf("device case %s: the item's cap %zu B, the load needs %zu B, answered at %zu B: %s\n", c.pkg, c.cap, needs, at, verdictName(v));
    CHECK(v == (at >= needs ? 0 : 2), "%s at %zu B (the load needs %zu B): %s %s", c.pkg, at, needs, verdictName(v), out.c_str());
  }
  int v;
  // A package that really is invalid, with all the heap, is still removable.
  v = runChild(self, "-", false, 1u << 24, out);
  CHECK(v == 1, "an invalid package: %s %s", verdictName(v), out.c_str());
}

// The text after `key` on its line of a child's output, up to the end of the line
// (the quotes of error='..' and loader='..' are cut off); "\x01" if there is no such line.
static std::string field(const std::string& out, const char* key) {
  const size_t at = out.find(std::string("\n") + key);
  const size_t start = at != std::string::npos ? at + 1 : out.compare(0, strlen(key), key) == 0 ? 0 : std::string::npos;
  if (start == std::string::npos) return "\x01";
  size_t from = start + strlen(key), end = out.find('\n', from);
  std::string text = out.substr(from, end == std::string::npos ? std::string::npos : end - from);
  if (text.size() >= 2 && text[0] == '\'' && text.back() == '\'') text = text.substr(1, text.size() - 2);
  return text;
}
// The verdict a child printed (its exit code can be an abort that came later).
static int printedVerdict(const std::string& out) {
  const std::string v = field(out, "verdict=");
  return v == "\x01" ? -1 : atoi(v.c_str());
}

// Issue #212. What selectVerdict() says, with the real loader.
static void testSelect(const char* self) {
  const char* bundled = "examples/themes/pixel-room.stheme";
  std::string out;
  // All the heap there is.
  int ok = runSelect(self, bundled, "pixel-room", 1u << 24, out);
  CHECK(ok == static_cast<int>(SelectVerdict::Ok), "a valid package: %d %s", ok, out.c_str());
  CHECK(field(out, "error=") == "", "a valid package has an error text: %s", out.c_str());
  // The ID is not the file name: its own verdict, and the loader's error is empty.
  int mismatch = runSelect(self, bundled, "other-name", 1u << 24, out);
  CHECK(mismatch == static_cast<int>(SelectVerdict::IdMismatch), "a mismatched ID: %d %s", mismatch, out.c_str());
  CHECK(field(out, "error=") == "", "the loader's text is not empty for a mismatch: %s", out.c_str());
  // A package that fails validation: the loader's own text comes back, and it is
  // not a memory text. A file that is not a package, and the first half of one.
  for (const char* pkg : {"-", "trunc:examples/themes/pixel-room.stheme"}) {
    int load = runSelect(self, pkg, "pixel-room", 1u << 24, out);
    CHECK(load == static_cast<int>(SelectVerdict::LoadError), "%s: a package that fails to load: %d %s", pkg, load, out.c_str());
    const std::string text = field(out, "error=");
    CHECK(text != "\x01" && !text.empty(), "%s: no error text: %s", pkg, out.c_str());
    CHECK(text == field(out, "loader="), "%s: not the loader's own text: %s", pkg, out.c_str());
    CHECK(!isMemoryError(text), "%s: a load error reads as a memory error: %s", pkg, text.c_str());
  }
  // The invalid package stays a load error when the heap is short, too: nothing
  // here needs more than a few hundred bytes. (An abort inside ArduinoJson itself
  // is no verdict, as in the delete sweep.)
  {
    int v = runSelect(self, "-", "pixel-room", 8192, out);
    if (v != Aborted) CHECK(v == static_cast<int>(SelectVerdict::LoadError), "an invalid package, 8 KB of heap: %d %s", v, out.c_str());
  }
  // A valid package, the heap cut a little at a time from "enough" down to "far
  // too little": every cut that gives an answer is MemoryError, never a load
  // error and never an ID mismatch, and the text passes isMemoryError() (the test
  // delete uses); select and delete agree on every cap. At the cap that fits: Ok.
  for (const char* pkg : {"32x65", "26x128", "32x12", "bundled"}) {
    const bool isBundled = !strcmp(pkg, "bundled");
    const std::string path = isBundled ? "examples/themes/bebas-clock.stheme" : package(pkg);
    const char* id = isBundled ? "bebas-clock" : "oom-test";
    const size_t needs = loadsFrom(self, path);
    CHECK(needs > 2048 && needs < 16384, "%s: the load needs %zu B, not a sensible number", pkg, needs);
    if (needs <= 2048 || needs >= 16384) continue;
    size_t memory = 0, compared = 0, agreed = 0;
    for (size_t c = 512; c < needs; c += 64) {
      runSelect(self, path.c_str(), id, c, out);
      const int v = printedVerdict(out);
      if (v < 0) continue;   // aborted before the verdict (inside ArduinoJson)
      CHECK(v == static_cast<int>(SelectVerdict::MemoryError), "%s at %zu B: verdict %d, not MemoryError: %s", pkg, c, v, out.c_str());
      if (v == static_cast<int>(SelectVerdict::MemoryError)) {
        ++memory;
        CHECK(isMemoryError(field(out, "error=")), "%s at %zu B: the text is not a memory error: %s", pkg, c, out.c_str());
      }
      const std::string del = field(out, "delete=");
      if (del == "\x01") continue;   // delete aborted at this cap
      ++compared;
      const bool couldNotCheck = atoi(del.c_str()) == static_cast<int>(DeleteVerdict::CouldNotCheck);
      if ((v == static_cast<int>(SelectVerdict::MemoryError)) == couldNotCheck) ++agreed;
      else CHECK(false, "%s at %zu B: select says %d, delete says %s: %s", pkg, c, v, del.c_str(), out.c_str());
    }
    CHECK(memory > 0, "%s: no cap gave MemoryError", pkg);
    CHECK(compared > 0 && agreed == compared, "%s: select and delete agree on %zu of %zu caps", pkg, agreed, compared);
    printf("select %s: the load needs %zu B; MemoryError at %zu caps, select and delete agree on %zu of %zu\n", pkg, needs, memory, agreed, compared);
    const int fits = runSelect(self, path.c_str(), id, needs, out);
    CHECK(fits == static_cast<int>(SelectVerdict::Ok), "%s at %zu B: %d %s", pkg, needs, fits, out.c_str());
  }
  // The device's own case: the 32 x 65 package with 8,000 B free (see the delete
  // cases). The nearest cap below that answers cleanly is MemoryError.
  {
    const std::string path = package("32x65");
    const size_t needs = loadsFrom(self, path);
    size_t at = 8000;
    int v = runSelect(self, path.c_str(), "oom-test", at, out);
    while (printedVerdict(out) < 0 && at > 7000) v = runSelect(self, path.c_str(), "oom-test", at -= 64, out);
    printf("select device case 32x65: the load needs %zu B, answered at %zu B: verdict %d\n", needs, at, printedVerdict(out));
    (void)v;
    CHECK(printedVerdict(out) == (at >= needs ? 0 : 1), "32x65 at %zu B (the load needs %zu B): %s", at, needs, out.c_str());
  }
}

// The device code that the host cannot run: what the two handlers do about the
// running theme before they read a package.
static void testWiring() {
  const std::string web = slurp("src/features/theme/ThemeWeb.cpp");
  const std::string del = body(web, "void deleteTheme()");
  CHECK(!del.empty(), "deleteTheme() not found");
  // The decision is the shared one, not an inspect of its own.
  CHECK(del.find("smalltv::deleteVerdict(") != std::string::npos, "delete does not call deleteVerdict()");
  CHECK(del.find("inspectInstalledTheme(") == std::string::npos, "delete still inspects by itself");
  // The running theme is asked first; only a theme that is not running is
  // freed (with no floor: the whole heap) and read.
  CHECK(del.find("g_themeMode.runs(id.c_str())") != std::string::npos, "delete does not ask if the theme runs");
  CHECK(del.find("g_themeMode.release(UINT32_MAX)") != std::string::npos, "delete does not release everything");
  CHECK(del.find("g_themeMode.release();") == std::string::npos, "delete still releases at the default floor");
  CHECK(before(del, "g_themeMode.runs(", "g_themeMode.release(UINT32_MAX)"), "release comes before the question");
  CHECK(before(del, "g_themeMode.release(UINT32_MAX)", "smalltv::deleteVerdict("), "release comes after the verdict");
  // A package that could not be checked is not removed, and the answer says why.
  CHECK(before(del, "verdict == smalltv::DeleteVerdict::Keep", "reply(409,"), "409 is not tied to Keep");
  CHECK(before(del, "reply(409,", "DeleteVerdict::CouldNotCheck"), "the 409 comes after");
  CHECK(before(del, "DeleteVerdict::CouldNotCheck", "reply(503,"), "delete has no 503 for CouldNotCheck");
  CHECK(before(del, "reply(503,", "settings->themeId = \"\";"), "the 503 comes after the id is cleared");
  const std::string list = body(web, "void listThemes()");
  CHECK(!list.empty(), "listThemes() not found");
  // Once, before the first package the index does not cover.
  CHECK(list.find("g_themeMode.release(UINT32_MAX)") != std::string::npos, "list does not release everything");
  CHECK(list.find("g_themeMode.release();") == std::string::npos, "list still releases at the default floor");
  CHECK(before(list, "g_themeMode.release(UINT32_MAX)", "inspectInto(list[i])"), "list reads a package before it releases");
  const std::string head = slurp("src/features/theme/ThemeMode.h");
  CHECK(head.find("bool runs(const char* id) const") != std::string::npos, "ThemeMode has no runs()");
}

int main(int argc, char** argv) {
  signal(SIGSEGV, onSegv);
  if (argc == 5 && !strcmp(argv[1], "verdict")) return verdictCase(argv[2], argv[3][0] == '1', strtoul(argv[4], nullptr, 10));
  if (argc == 5 && !strcmp(argv[1], "select")) return selectCase(argv[2], argv[3], strtoul(argv[4], nullptr, 10));
  if (argc == 2 && !strcmp(argv[1], "table")) {
    for (const char* p : {"32x65", "26x128", "32x12"}) {
      std::string path = package(p), out;
      printf("%s: loads from a cap of %zu B\n", p, loadsFrom(argv[0], path));
      printf("%s sweep, cap 512.. step 128 (K keep, R remove, N could not check, A abort, ? other): ", p);
      for (size_t c = 512; c <= 10240; c += 128) {
        int k = runChild(argv[0], path.c_str(), false, c, out);
        putchar(k == 0 ? 'K' : k == 1 ? 'R' : k == 2 ? 'N' : k == Aborted ? 'A' : '?');
      }
      putchar('\n');
    }
    return 0;
  }
  testDelete(argv[0]);
  testCouldNotCheck(argv[0]);
  testSelect(argv[0]);
  testWiring();
  // No child, at any cap, ends in a signal (the sweeps above let an abort, exit code 77, pass: that is the device's restart).
  printf("children: %zu, killed by a signal: %zu\n", children, deaths);
  CHECK(deaths == 0, "%zu of %zu children were killed by a signal", deaths, children);
  if (failures) { printf("test_load_oom: %d FAILED\n", failures); return 1; }
  printf("test_load_oom: all checks passed\n");
  return 0;
}
