#pragma once
#include <stdint.h>
#include <stddef.h>

namespace miner {
// HTTPClient::getStream exposes raw HTTP/1.1 frames. Only the decoded
// bytes reach ArduinoJson. No allocation depends on the chunk length.
template<class Source>
class Body {
 public:
  static constexpr int limit = 6144;
  Body(Source& source, int length, bool chunked)
      : source_(source), left_(chunked ? 0 : length), chunked_(chunked) {
    if (!chunked && length > limit) failed_ = true;
  }
  int read() {
    if (failed_ || done_) return -1;
    if (!left_) {
      if (!chunked_) { done_ = true; return -1; }
      if (used_ && !crlf()) return fail();
      int c = source_.get();
      bool digit = false;
      while (c != '\r' && c != ';') {
        int v;
        if (c >= '0' && c <= '9') v = c-'0';
        else if ((c|32) >= 'a' && (c|32) <= 'f') v = (c|32)-'a'+10;
        else return fail();
        left_ = left_*16 + v;
        if (left_ > limit-used_) return fail();
        digit = true;
        c = source_.get();
      }
      if (!digit) return fail();
      if (c == ';') {
        do c = source_.get(); while (c >= 32);
      }
      if (c != '\r' || source_.get() != '\n') return fail();
      if (!left_) {
        if (!crlf()) return fail();
        done_ = true;
        return -1;
      }
    }
    int c = source_.get();
    if (c < 0 && left_ < 0 && source_.closed()) { done_ = true; return -1; }
    if (c < 0 || used_ >= limit) return fail();
    if (left_ > 0) --left_;
    ++used_;
    return c;
  }
  size_t readBytes(char* dst, size_t n) {
    size_t i = 0;
    while (i < n) {
      int c = read();
      if (c < 0) break;
      dst[i++] = char(c);
    }
    return i;
  }
  bool finish() {
    // ArduinoJson stops at the closing brace. Check framing and length too.
    int c;
    while ((c = read()) >= 0)
      if (c != ' ' && c != '\r' && c != '\n' && c != '\t') return false;
    return done_ && !failed_;
  }
  unsigned bytes() const { return used_; }

 private:
  bool crlf() { return source_.get() == '\r' && source_.get() == '\n'; }
  int fail() { failed_ = true; return -1; }
  Source& source_;
  int left_, used_ = 0;
  bool chunked_, done_ = false, failed_ = false;
};
} // namespace miner
