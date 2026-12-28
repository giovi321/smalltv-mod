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
// What a test can see of the reads (header-only, so a test that does not use them still links):
// how many reads of each file the code made, and a hook that makes a read fail. The hook gets
// the path, the position the read starts at and its length; true: this read fails (it reads nothing).
inline std::map<std::string, int>& fsReadCount() { static std::map<std::string, int> counts; return counts; }
inline std::function<bool(const std::string&, uint32_t, size_t)>& fsReadFault() {
  static std::function<bool(const std::string&, uint32_t, size_t)> fault;
  return fault;
}
// The name of the directory that the last openNextFile() returned (see File::name()).
inline std::string& walkedDirName() { static std::string name; return name; }
struct FSInfo { size_t totalBytes = 0, usedBytes = 0, blockSize = 0, pageSize = 0, maxOpenFiles = 0, maxPathLength = 0; };
struct File {
  File() {}
  // `path` points at the key of the file in FSClass::files (a node that stays put): no copy of the name.
  File(std::string* data, bool writing, const std::string* path = nullptr) : data_(data), path_(path), open_(true), writing_(writing) {}
  // A directory: openNextFile() walks the files whose path starts with `prefix`.
  File(const std::map<std::string, std::string>* all, const std::string* prefix) : all_(all), prefix_(prefix), next_(all->lower_bound(*prefix)), open_(true) {}
  explicit operator bool() const { return open_; }
  void close() { open_ = false; }
  size_t size() const { return data_ ? data_->size() : 0; }
  int read() { return open_ && data_ && pos_ < data_->size() ? uint8_t((*data_)[pos_++]) : -1; }
  size_t read(uint8_t* b, size_t n) {
    if (path_) {
      NoHeapCount skip;
      ++fsReadCount()[*path_];
      if (fsReadFault() && fsReadFault()(*path_, uint32_t(pos_), n)) return 0;
    }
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
  // The next file of a directory (the theme list walks /themes), then an empty File. Not used by the install path.
  File openNextFile() {
    if (!all_ || next_ == all_->end() || next_->first.compare(0, prefix_->size(), *prefix_) != 0) return File();
    const auto at = next_++;
    File f(const_cast<std::string*>(&at->second), false, &at->first);
    // A key that ends in '/' stands for a directory below the one that is walked (a test puts one in `files`): it says it
    // is a directory, and its name is the key without the '/'.
    if (!at->first.empty() && at->first.back() == '/') {
      NoHeapCount skip;
      f.dir_ = true;
      walkedDirName() = at->first.substr(0, at->first.size() - 1);
    }
    return f;
  }
  bool isDirectory() const { return dir_; }
  // The name of a directory is kept outside the File: a longer File would change the frames that tests/theme/check_grant_stack.sh
  // measures on the host (a File is on the stack of the install, the delete and the list).
  const char* name() const { return dir_ ? walkedDirName().c_str() : path_ ? path_->c_str() : ""; }
 private:
  std::string* data_ = nullptr;   // a node of FSClass::files: stays put while other files change
  const std::string* path_ = nullptr;   // its key
  const std::map<std::string, std::string>* all_ = nullptr;   // a directory: the files, and where it is
  const std::string* prefix_ = nullptr;
  std::map<std::string, std::string>::const_iterator next_;
  size_t pos_ = 0;
  bool open_ = false, writing_ = false, dir_ = false;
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
    if (w) {
      auto it = files.emplace(path, std::string()).first;
      it->second.clear();
      return File(&it->second, true, &it->first);
    }
    if (!failOpenRead.empty() && failOpenRead == path) { failOpenRead.clear(); return File(); }
    auto it = files.find(path);
    if (it != files.end()) return File(&it->second, false, &it->first);
    // No such file: a directory when some file is below it.
    dirPrefix = std::string(path) + "/";
    auto below = files.lower_bound(dirPrefix);
    return below != files.end() && below->first.compare(0, dirPrefix.size(), dirPrefix) == 0 ? File(&files, &dirPrefix) : File();
  }
  std::string dirPrefix;   // of the directory last opened (a directory File points at it)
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
