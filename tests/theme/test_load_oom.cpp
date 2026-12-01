// What Package::load (through inspectInstalledTheme(), the call the theme
// list and the theme delete make) does when the heap is short.
//
// The heap is capped the way the ESP8266 charges it: every allocation takes
// whole 8-byte blocks plus a 4-byte header, and one that would take the live
// total over the cap fails. A failed malloc returns null (ArduinoJson then
// reports NoMemory); a failed operator new aborts, as the ESP8266 core does.
// Every case runs in its own child process, so an abort can be told from a
// clean "false". Build with -m32 (T56: a double still aligns differently from
// the device, a few hundred bytes for themes with doubles).
//
//   test_load_oom <package> <id> <cap>   one case, prints the outcome
//   test_load_oom                        the table of the item UP26 (needs the packages
//                                        named by OOM_DIR, default reports/agents/mg45-pkg)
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
#include <sys/wait.h>
#include <unistd.h>
using namespace smalltv;

static size_t live = 0, cap = 0, failedMalloc = 0, failedNew = 0;
static bool counting = false;
static size_t charge(void* p) { return p ? (malloc_usable_size(p) + 4 + 7) / 8 * 8 : 0; }
extern "C" {
void* __real_malloc(size_t);
void* __real_realloc(void*, size_t);
void __real_free(void*);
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
  if (!counting) return __real_realloc(p, n);
  if (!p) return __wrap_malloc(n);
  // The device's realloc may grow in place; this one always allocates the new
  // block while the old one is still held, which is the stricter reading.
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
    ++failedNew;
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

// Exit codes of a case.
enum { Valid = 0, Invalid = 1, Aborted = 77 };

// The call deleteTheme() and the list make for one package.
static int oneCase(const char* path, const char* id, size_t limit) {
  FileSource source(path);
  if (source.bytes.empty()) { fprintf(stderr, "cannot read %s\n", path); return 2; }
  std::string name = id;   // before counting starts
  live = 0;
  cap = limit;
  counting = true;
  InstalledTheme info = inspectInstalledTheme(source, name);
  counting = false;
  printf("valid=%d error='%s' failedMalloc=%zu\n", info.valid, info.error.c_str(), failedMalloc);
  return info.valid ? Valid : Invalid;
}

static int runChild(const char* self, const char* path, const char* id, size_t limit, std::string& out) {
  char capText[32];
  snprintf(capText, sizeof capText, "%zu", limit);
  int pipefd[2];
  if (pipe(pipefd)) return -1;
  pid_t pid = fork();
  if (pid == 0) {
    dup2(pipefd[1], 1);
    dup2(pipefd[1], 2);
    close(pipefd[0]);
    execl(self, self, path, id, capText, (char*)nullptr);
    _exit(99);
  }
  close(pipefd[1]);
  char buf[512];
  ssize_t n;
  out.clear();
  while ((n = read(pipefd[0], buf, sizeof buf)) > 0) out.append(buf, n);
  close(pipefd[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

// The answer deleteTheme() gives today for a package that is selected and on
// screen (ThemeWeb.cpp:531-551 on 35cdc95), written out by hand because the
// real function needs the Arduino web server: it answers 409 only when
// inspectInstalledTheme() says valid, otherwise it clears the stored id and
// removes the file (answer 200). Phase 2 replaces this copy with the real
// decision, moved out of ThemeWeb.cpp into a function the host can call.
static int deleteAnswerToday(const InstalledTheme& info) { return info.valid ? 409 : 200; }

// "wrong-delete <package> <id> <cap>": the package IS valid (the uncapped
// call says so) and is selected, so the right answer is 409. Exit 0 = right
// answer, 1 = it would answer 200 and clear the id.
static int wrongDelete(const char* path, const char* id, size_t limit) {
  FileSource source(path);
  std::string name = id;
  InstalledTheme whole = inspectInstalledTheme(source, name);
  if (!whole.valid) { printf("package is not valid even with all the heap\n"); return 2; }
  live = 0;
  cap = limit;
  counting = true;
  InstalledTheme info = inspectInstalledTheme(source, name);
  counting = false;
  int answer = deleteAnswerToday(info);
  printf("cap %zu: inspect valid=%d error='%s' -> delete answers %d (want 409)\n", limit, info.valid,
         info.error.c_str(), answer);
  return answer == 409 ? 0 : 1;
}

int main(int argc, char** argv) {
  if (argc == 5 && !strcmp(argv[1], "wrong-delete")) return wrongDelete(argv[2], argv[3], strtoul(argv[4], nullptr, 10));
  if (argc == 4) return oneCase(argv[1], argv[2], strtoul(argv[3], nullptr, 10));
  const char* dir = getenv("OOM_DIR") ? getenv("OOM_DIR") : "reports/agents/mg45-pkg";
  struct Row { const char* file; size_t cap; const char* label; };
  // Free heap read on the device with the running theme loaded (item UP26).
  const Row rows[] = {
      {"oom-32x65", 8912, "32x65 at the device's 8,912 B free"},
      {"oom-26x128", 7208, "26x128 at 7,208 B free"},
      {"oom-32x12", 15784, "32x12 at 15,784 B free (control)"},
  };
  int bad = 0;
  for (const Row& r : rows) {
    std::string path = std::string(dir) + "/" + r.file + ".stheme";
    // No cap: the package must be valid, or the table means nothing.
    std::string out;
    int free_ = runChild(argv[0], path.c_str(), "oom-test", 1u << 24, out);
    printf("%-40s uncapped: exit %d %s", r.label, free_, out.c_str());
    if (free_ != Valid) ++bad;
    // Smallest cap at which the package loads, by bisection on the cap.
    size_t lo = 0, hi = 1u << 24;
    while (hi - lo > 8) {
      size_t mid = (lo + hi) / 2;
      if (runChild(argv[0], path.c_str(), "oom-test", mid, out) == Valid) hi = mid; else lo = mid;
    }
    printf("%-40s loads from a cap of %zu B\n", "", hi);
    // Every cap from 512 B up in steps of 128 B: V valid, I invalid (clean
    // false), A abort of new, ? anything else.
    printf("%-40s sweep 512..%zu step 128: ", "", hi + 256);
    for (size_t c = 512; c <= hi + 256; c += 128) {
      int k = runChild(argv[0], path.c_str(), "oom-test", c, out);
      putchar(k == Valid ? 'V' : k == Invalid ? 'I' : k == Aborted ? 'A' : '?');
    }
    putchar('\n');
    int code = runChild(argv[0], path.c_str(), "oom-test", r.cap, out);
    printf("%-40s cap %5zu: exit %d (%s) %s", r.label, r.cap, code,
           code == Valid ? "valid" : code == Invalid ? "INVALID" : code == Aborted ? "ABORT" : "other", out.c_str());
  }
  if (bad) { printf("FAIL: an uncapped load was not valid\n"); return 1; }
  printf("table done\n");
  return 0;
}
