#pragma once
#include <stdint.h>
#include <string.h>

// One in-memory file. Count live handles independently of the heap tracker.
struct TestFS {
  uint8_t bytes[128] = {};
  size_t len = 0;
  unsigned opened = 0, closed = 0;
  bool failOpen = false, failRead = false;
  struct Handle {
    TestFS* fs = nullptr;
    size_t pos = 0;
    Handle() = default;
    explicit Handle(TestFS* f) : fs(f) {}
    Handle(Handle&& h) : fs(h.fs) { h.fs = nullptr; }
    Handle& operator=(Handle&& h) {
      if (fs) ++fs->closed;
      fs = h.fs;
      h.fs = nullptr;
      pos = 0;
      return *this;
    }
    ~Handle() { if (fs) ++fs->closed; }
    explicit operator bool() const { return fs != nullptr; }
    size_t size() const { return fs->len; }
    bool seek(size_t at) { pos = at; return at <= size(); }
    size_t read(uint8_t* out, size_t n) {
      if (fs->failRead || pos + n > size()) return 0;
      memcpy(out, fs->bytes + pos, n);
      pos += n;
      return n;
    }
  };
  Handle open(const char*, const char*) {
    if (failOpen) return Handle();
    ++opened;
    return Handle(this);
  }
};
using File = TestFS::Handle;
extern TestFS LittleFS;
