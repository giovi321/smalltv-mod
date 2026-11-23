// Reference MD5, SHA-256 and HMAC-SHA256 for the host tests of src/DigestAuth.h.
// Plain textbook versions, written for clarity, not speed: the device uses the
// core's MD5Builder and BearSSL instead. The constants are computed from their
// definition (sines, cube roots and square roots of primes) so none is typed
// in by hand; test_digest.cpp checks the three against published test vectors
// before anything else relies on them.
#pragma once
#include "DigestAuth.h"
#include <cmath>
#include <string>
#include <vector>

namespace refcrypto {

static inline uint32_t rol(uint32_t x, int c) { return (x << c) | (x >> (32 - c)); }
static inline uint32_t ror(uint32_t x, int c) { return (x >> c) | (x << (32 - c)); }

static inline void md5(const std::string& message, uint8_t out[16]) {
  static const int shifts[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                                 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                                 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                                 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
  uint32_t k[64];
  for (int i = 0; i < 64; i++) k[i] = (uint32_t)std::floor(std::fabs(std::sin(i + 1.0)) * 4294967296.0);
  uint32_t a0 = 0x67452301, b0 = 0xefcdab89, c0 = 0x98badcfe, d0 = 0x10325476;
  std::string m = message;
  m.push_back((char)0x80);
  while (m.size() % 64 != 56) m.push_back(0);
  uint64_t bits = (uint64_t)message.size() * 8;
  for (int i = 0; i < 8; i++) m.push_back((char)((bits >> (8 * i)) & 0xff));
  for (size_t chunk = 0; chunk < m.size(); chunk += 64) {
    uint32_t w[16];
    for (int i = 0; i < 16; i++) {
      const unsigned char* q = (const unsigned char*)m.data() + chunk + 4 * i;
      w[i] = (uint32_t)q[0] | ((uint32_t)q[1] << 8) | ((uint32_t)q[2] << 16) | ((uint32_t)q[3] << 24);
    }
    uint32_t a = a0, b = b0, c = c0, d = d0;
    for (int i = 0; i < 64; i++) {
      uint32_t f;
      int g;
      if (i < 16) { f = (b & c) | (~b & d); g = i; }
      else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) % 16; }
      else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) % 16; }
      else { f = c ^ (b | ~d); g = (7 * i) % 16; }
      f = f + a + k[i] + w[g];
      a = d; d = c; c = b;
      b = b + rol(f, shifts[i]);
    }
    a0 += a; b0 += b; c0 += c; d0 += d;
  }
  uint32_t words[4] = {a0, b0, c0, d0};
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++) out[4 * i + j] = (uint8_t)(words[i] >> (8 * j));
}

static inline void sha256(const std::string& message, uint8_t out[32]) {
  static uint32_t k[64], h0[8];
  static bool ready = false;
  if (!ready) {
    int primes[64], found = 0;
    for (int n = 2; found < 64; n++) {
      bool prime = true;
      for (int d = 2; d * d <= n; d++) if (n % d == 0) { prime = false; break; }
      if (prime) primes[found++] = n;
    }
    for (int i = 0; i < 64; i++) {
      double r = std::cbrt((double)primes[i]);
      k[i] = (uint32_t)std::floor((r - std::floor(r)) * 4294967296.0);
    }
    for (int i = 0; i < 8; i++) {
      double r = std::sqrt((double)primes[i]);
      h0[i] = (uint32_t)std::floor((r - std::floor(r)) * 4294967296.0);
    }
    ready = true;
  }
  uint32_t h[8];
  for (int i = 0; i < 8; i++) h[i] = h0[i];
  std::string m = message;
  m.push_back((char)0x80);
  while (m.size() % 64 != 56) m.push_back(0);
  uint64_t bits = (uint64_t)message.size() * 8;
  for (int i = 7; i >= 0; i--) m.push_back((char)((bits >> (8 * i)) & 0xff));
  for (size_t chunk = 0; chunk < m.size(); chunk += 64) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
      const unsigned char* q = (const unsigned char*)m.data() + chunk + 4 * i;
      w[i] = ((uint32_t)q[0] << 24) | ((uint32_t)q[1] << 16) | ((uint32_t)q[2] << 8) | (uint32_t)q[3];
    }
    for (int i = 16; i < 64; i++) {
      uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
      uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
      uint32_t s1 = ror(e, 6) ^ ror(e, 11) ^ ror(e, 25);
      uint32_t ch = (e & f) ^ (~e & g);
      uint32_t t1 = hh + s1 + ch + k[i] + w[i];
      uint32_t s0 = ror(a, 2) ^ ror(a, 13) ^ ror(a, 22);
      uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      uint32_t t2 = s0 + maj;
      hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  }
  for (int i = 0; i < 8; i++)
    for (int j = 0; j < 4; j++) out[4 * i + j] = (uint8_t)(h[i] >> (24 - 8 * j));
}

// HMAC-SHA256 for a key up to 64 bytes.
static inline void hmacSha256(const uint8_t* key, size_t keyLen, const std::string& message, uint8_t out[32]) {
  std::string ipad(64, 0x36), opad(64, 0x5c);
  for (size_t i = 0; i < keyLen && i < 64; i++) {
    ipad[i] = (char)(ipad[i] ^ key[i]);
    opad[i] = (char)(opad[i] ^ key[i]);
  }
  uint8_t inner[32];
  sha256(ipad + message, inner);
  sha256(opad + std::string((const char*)inner, 32), out);
}

static inline void md5HexOf(const digestauth::Piece* parts, size_t count, char out[33]) {
  std::string all;
  for (size_t i = 0; i < count; i++) all.append(parts[i].p, parts[i].n);
  uint8_t sum[16];
  md5(all, sum);
  digestauth::toHex(sum, 16, out);
  out[32] = 0;
}

static inline void hmac16Of(const uint8_t key[digestauth::kKeyLen], const uint8_t* msg, size_t len, uint8_t out[16]) {
  uint8_t full[32];
  hmacSha256(key, digestauth::kKeyLen, std::string((const char*)msg, len), full);
  memcpy(out, full, 16);
}

// The crypto policy the header's functions are templated on (the device has its
// own, WebPortal.cpp). This one uses the textbook HMAC above, so a nonce made
// here does not depend on digestauth::hmac16Sha256 being right.
struct Crypto {
  void md5Hex(const digestauth::Piece* parts, size_t count, char out[33]) const { md5HexOf(parts, count, out); }
  void hmac16(const uint8_t key[digestauth::kKeyLen], const uint8_t* msg, size_t len, uint8_t out[16]) const {
    hmac16Of(key, msg, len, out);
  }
};
static const Crypto kCrypto;

// A streaming SHA-256 policy (begin / add / finish) over the textbook hash. It
// remembers what was added, so a test can see how many bytes each hash read.
struct RefSha {
  static std::vector<size_t>& log() { static std::vector<size_t> v; return v; }   // length of every add(); 0 marks begin()
  std::string data;
  void begin() { data.clear(); log().push_back(0); }
  void add(const void* p, size_t n) { data.append((const char*)p, n); log().push_back(n); }
  void finish(uint8_t out[32]) { sha256(data, out); }
};

// The same policy again, but the HMAC comes from digestauth::hmac16Sha256 (the
// code the device runs, on the textbook hash).
struct ComposedCrypto {
  void md5Hex(const digestauth::Piece* parts, size_t count, char out[33]) const { md5HexOf(parts, count, out); }
  void hmac16(const uint8_t key[digestauth::kKeyLen], const uint8_t* msg, size_t len, uint8_t out[16]) const {
    RefSha sha;
    digestauth::hmac16Sha256(sha, key, msg, len, out);
  }
};
static const ComposedCrypto kComposedCrypto;

}  // namespace refcrypto
