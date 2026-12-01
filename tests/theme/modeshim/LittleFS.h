// A file system in memory for tests/theme/test_mode_flow.cpp: LittleFS.open()
// returns a reader over the bytes the test stored under the path.
#pragma once
#include "Arduino.h"
#include <map>
#include <string>
struct File {
  File() {}
  static File reader(const uint8_t* data, size_t len) { File f; f.rd_ = data; f.len_ = len; f.open_ = true; return f; }
  explicit operator bool() const { return open_; }
  void close() { open_ = false; }
  size_t size() const { return len_; }
  int read() { return open_ && rd_ && pos_ < len_ ? rd_[pos_++] : -1; }
  size_t read(uint8_t* b, size_t n) {
    size_t i = 0;
    for (; i < n; ++i) { int c = read(); if (c < 0) break; b[i] = uint8_t(c); }
    return i;
  }
  bool seek(uint32_t p) { pos_ = p; return open_; }   // past the end: reads then fail
  size_t position() const { return pos_; }
 private:
  const uint8_t* rd_ = nullptr;
  size_t len_ = 0, pos_ = 0;
  bool open_ = false;
};
struct FSClass {
  std::map<std::string, std::string> files;
  File open(const char* path, const char*) {
    auto it = files.find(path);
    if (it == files.end()) return File();
    return File::reader(reinterpret_cast<const uint8_t*>(it->second.data()), it->second.size());
  }
  bool mkdir(const char*) { return true; }
  bool remove(const char* path) { return files.erase(path) > 0; }
};
extern FSClass LittleFS;
