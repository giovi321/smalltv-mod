// A file system in memory for tests/theme/test_install_scope.cpp: what the
// install path of ThemeWeb.cpp uses (open for reading and writing, exists,
// remove, rename, a directory walk, info). Every call is passed to `onCall`,
// if the test set one, before it is done: that is where the test reads the heap.
//
// The file contents are this stand-in's, not the firmware's: whatever it
// allocates for them is kept out of the heap count (g_heapPause, set by the
// test; the count skips an allocation made while it is above 0).
#pragma once
#include "Arduino.h"
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>
extern int g_heapPause;
struct NoHeapCount {
  NoHeapCount() { ++g_heapPause; }
  ~NoHeapCount() { --g_heapPause; }
};
struct FSInfo { size_t totalBytes = 0, usedBytes = 0, blockSize = 0, pageSize = 0, maxOpenFiles = 0, maxPathLength = 0; };
struct File {
  File() {}
  File(std::string* data, bool writing) : data_(data), open_(true), writing_(writing) {}
  explicit operator bool() const { return open_; }
  void close() { open_ = false; }
  size_t size() const { return data_ ? data_->size() : 0; }
  int read() { return open_ && data_ && pos_ < data_->size() ? uint8_t((*data_)[pos_++]) : -1; }
  size_t read(uint8_t* b, size_t n) {
    size_t i = 0;
    for (; i < n; ++i) { int c = read(); if (c < 0) break; b[i] = uint8_t(c); }
    return i;
  }
  bool seek(uint32_t p) { pos_ = p; return open_; }   // past the end: reads then fail
  size_t write(const uint8_t* b, size_t n) {
    if (!open_ || !writing_) return 0;
    NoHeapCount skip;
    data_->append(reinterpret_cast<const char*>(b), n);
    return n;
  }
  // Not used by the install path; the listing and the old sidecar walk are not driven here.
  File openNextFile() { return File(); }
  bool isDirectory() const { return false; }
  const char* name() const { return ""; }
 private:
  std::string* data_ = nullptr;   // a node of FSClass::files: stays put while other files change
  size_t pos_ = 0;
  bool open_ = false, writing_ = false;
};
struct Dir {
  std::vector<std::string> names;
  size_t at = 0;
  bool started = false;
  bool next() { if (started) ++at; started = true; return at < names.size(); }
  String fileName() const { return String(names[at].c_str()); }
  bool isFile() const { return true; }
};
struct FSClass {
  std::map<std::string, std::string> files;
  // Called with the operation ("open-w", "rename", ...) and its first path.
  std::function<void(const char*, const std::string&)> onCall;
  size_t total = 1000000;
  // A path whose next open for reading fails once (the file is there, the open
  // answers "no file"); cleared when it has failed. Empty: every open works.
  std::string failOpenRead;
  // A path that cannot be opened for writing (the open answers "no file"), every time, until the test clears
  // it. Empty: every open for writing works.
  std::string failOpenWrite;
  void note(const char* op, const char* path) {
    if (!onCall) return;
    std::string p;
    { NoHeapCount skip; p = path; }
    onCall(op, p);
  }
  File open(const char* path, const char* mode) {
    const bool w = mode[0] == 'w';
    note(w ? "open-w" : "open-r", path);
    NoHeapCount skip;
    if (w && !failOpenWrite.empty() && failOpenWrite == path) return File();
    if (w) { std::string& s = files[path]; s.clear(); return File(&s, true); }
    if (!failOpenRead.empty() && failOpenRead == path) { failOpenRead.clear(); return File(); }
    auto it = files.find(path);
    return it == files.end() ? File() : File(&it->second, false);
  }
  bool exists(const char* path) { NoHeapCount skip; return files.count(path) > 0; }
  bool remove(const char* path) { note("remove", path); NoHeapCount skip; return files.erase(path) > 0; }
  bool rename(const char* from, const char* to) {
    note("rename", from);
    NoHeapCount skip;
    auto it = files.find(from);
    if (it == files.end() || files.count(to)) return false;
    std::string data = std::move(it->second);
    files.erase(it);
    files[to] = std::move(data);
    return true;
  }
  bool info(FSInfo& i) {
    NoHeapCount skip;
    size_t used = 0;
    for (const auto& f : files) used += f.second.size();
    i.totalBytes = total;
    i.usedBytes = used;
    return true;
  }
  Dir openDir(const char* path) {
    NoHeapCount skip;
    Dir d;
    const std::string prefix = std::string(path) + "/";
    for (const auto& f : files) if (f.first.compare(0, prefix.size(), prefix) == 0) d.names.push_back(f.first.substr(prefix.size()));
    return d;
  }
  bool begin() { return true; }
  bool mkdir(const char*) { return true; }
};
extern FSClass LittleFS;
