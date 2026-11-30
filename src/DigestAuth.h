// DigestAuth.h — HTTP Digest login (RFC 2617, qop=auth, MD5) with a nonce that
// needs no memory on the device.
//
// Why: the ESP8266 web server library keeps ONE nonce for the whole server and
// replaces it on every 401, so a second client (another browser, a phone, curl)
// logs the first one out (esp8266/Arduino#9349, smalltv-mod#128). Here the nonce
// is signed instead of stored:
//
//   nonce = <8 hex: millis() when it was made> <32 hex: HMAC-SHA256 of those 4
//           bytes, first 16 bytes>
//
// The HMAC key is 32 random bytes drawn at boot (never saved) and drawn again
// whenever millis() wraps, every 2^32 ms (49.7 days; see WrapWatch). Without the
// second draw the 32-bit time stamp would come round again with the same key,
// and a request header sniffed on the LAN would open the device again 49.7 days
// later. Any number of clients can hold a nonce at the same time, and a new 401
// changes nothing for the others. A nonce is refused when its tag is wrong (made
// before the last reboot or the last wrap, or edited) or when it is older than
// kNonceLifeMs. In that case, if the password in the request is right, the
// answer is "stale": the caller sends a new 401 with stale=true and the browser
// retries without asking again. A wrong password never gets stale=true.
//
// Pure functions on C strings and plain numbers: no Arduino types, no heap, no
// clock, no random source. The caller passes the key, the time and a crypto
// policy (a class with md5Hex() and hmac16(), see below), so
// tests/auth/test_digest.cpp builds this on the host and can set any key and
// any time. WebPortal.cpp is the only caller.
//
// The policy is a template parameter, not a table of function pointers, on
// purpose: the ESP8266's loop stack is small, and a stack check that adds up
// the frames of one call chain (from -fstack-usage and the call graph of the
// linked image) follows direct calls only. A call through a pointer would hide
// the deepest frames.
//
// The stack: the big work is split into sibling functions that are marked
// noinline (checkResponse, checkNonce), and check() calls them one after the
// other. So the MD5 side and the HMAC side never stack on each other.
//
// RAM: on the ESP8266 a string literal and a static table sit in RAM, which is
// tight (about 48 KB used of 80). So the header's field names, the scheme, the
// 401's text and the method names live in flash (PROGMEM), see "text in flash"
// below. Flash text has its own type, PStr, that cannot be read as a plain
// string: a wrong read does not compile, and on the host it reads the wrong bytes.
//
// What this does not do: it does not count "nc", so a captured request can be
// replayed until its nonce runs out (5 minutes). Digest over plain HTTP keeps
// the password off the wire, not the session. A header cannot be replayed after
// that: not at the same time stamp 49.7 days later either (the key changes at
// the wrap), and not after a reboot (a new key).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#if defined(ARDUINO_ARCH_ESP8266)
#include <pgmspace.h>
#endif

namespace digestauth {

constexpr size_t   kKeyLen      = 32;                 // HMAC key, random per boot and per millis() wrap
// hmac16Sha256() builds each 64-byte pad block from 32 key bytes and 32 pad bytes. Another length
// would give a wrong HMAC without any error, so it must not compile.
static_assert(kKeyLen == 32, "kKeyLen must be 32: hmac16Sha256 reads and pads exactly 32 key bytes");
constexpr size_t   kNonceLen    = 40;                // 8 hex time stamp + 32 hex tag
constexpr uint32_t kNonceLifeMs = 5UL * 60UL * 1000UL;
constexpr size_t   kMaxHeader   = 768;                // longer Authorization values are refused unread
constexpr size_t   kMaxUri      = 256;

// A piece of text to hash, without copying it.
struct Piece {
  const char* p;
  size_t      n;
};
static inline Piece piece(const char* s) { return Piece{s, strlen(s)}; }

#if defined(__GNUC__)
#define DIGESTAUTH_NOINLINE __attribute__((noinline))
#else
#define DIGESTAUTH_NOINLINE
#endif

// The crypto policy: any class with these two const member functions (the
// device's is in WebPortal.cpp, the host tests' in tests/auth/ref_crypto.h).
//   // MD5 of the pieces joined together, as 32 lower-case hex characters + NUL.
//   void md5Hex(const Piece* parts, size_t count, char out[33]) const;
//   // HMAC-SHA256 of msg with the key, cut to 16 bytes.
//   void hmac16(const uint8_t key[kKeyLen], const uint8_t* msg, size_t len, uint8_t out[16]) const;
//
// hmac16Sha256() below builds the second one from a streaming SHA-256.

// The result of checking one request.
enum Result {
  Bad = 0,    // no login, a wrong one, or a header that does not parse: send a plain 401
  Ok = 1,     // right login, valid nonce: let the request through
  Stale = 2,  // right login, but the nonce is expired or not ours: send a 401 with stale=true
};

// ---- small helpers ----------------------------------------------------------

// Equal over n bytes, with no early exit: the time does not depend on where the
// first difference is.
static inline bool ctEqual(const char* a, const char* b, size_t n) {
  unsigned char diff = 0;
  for (size_t i = 0; i < n; i++) diff |= (unsigned char)(a[i] ^ b[i]);
  return diff == 0;
}

static inline char lowerChar(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

// ---- text in flash --------------------------------------------------------------
//
// DIGESTAUTH_P("text") is text that stays in flash. Its type, PStr, has no
// conversion to const char*, so the C string functions (length, compare, copy)
// or a plain pointer do not compile with it (tests/auth/test_pgm_misuse.sh holds that). Everything
// reads it through one function, pByte(); the rest below is built on it, so the
// host tests run the very code the device runs.
//
//   ESP8266: PSTR (flash) and pgm_read_byte, which loads the aligned word.
//   host:    the literal's address is hidden in the PStr (xor a tag), and only
//            pByte() undoes it. A plain read of the stored value reads a wrong
//            address: the tests (and the fuzz run) then fail instead of passing
//            by luck, which a plain read of flash on the device would do.
// The ESP32 build compiles the host version (it never calls these functions; its
// PROGMEM is plain memory anyway).
#if defined(ARDUINO_ARCH_ESP8266)
struct PStr {
  const char* p;
};
#define DIGESTAUTH_P(s) (::digestauth::PStr{PSTR(s)})
static inline uint8_t pByte(PStr s, size_t i) { return pgm_read_byte(s.p + i); }
#else
struct PStr {
  uintptr_t bits;   // the address, xor kTag: not usable as an address
};
namespace hostdetail {
constexpr uintptr_t kTag = static_cast<uintptr_t>(0x5a5a5a5a5a5a5a5aULL);
static inline PStr make(const char* literal) { return PStr{reinterpret_cast<uintptr_t>(literal) ^ kTag}; }
static inline const char* decode(PStr s) { return reinterpret_cast<const char*>(s.bits ^ kTag); }
}  // namespace hostdetail
#define DIGESTAUTH_P(s) (::digestauth::hostdetail::make("" s))   // "" s: only a literal is accepted
static inline uint8_t pByte(PStr s, size_t i) { return static_cast<uint8_t>(hostdetail::decode(s)[i]); }
#endif

static inline size_t pLen(PStr s) {
  size_t n = 0;
  while (pByte(s, n)) n++;
  return n;
}

// a[0..alen) equals the flash text, ignoring ASCII case. A NUL inside a, or a
// length that differs, is not equal.
static inline bool equalsNoCaseP(const char* a, size_t alen, PStr b) {
  if (pLen(b) != alen) return false;
  for (size_t i = 0; i < alen; i++) if (lowerChar(a[i]) != lowerChar(static_cast<char>(pByte(b, i)))) return false;
  return true;
}

// Copies the flash text to dst, cut to fit cap bytes (the NUL included).
static inline void copyP(char* dst, size_t cap, PStr s) {
  if (!cap) return;
  size_t i = 0;
  for (; i + 1 < cap; i++) {
    char c = static_cast<char>(pByte(s, i));
    if (!c) break;
    dst[i] = c;
  }
  dst[i] = 0;
}

static inline bool isLowerHex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

// One lower-case hex digit, by arithmetic: a table would sit in RAM on the ESP8266.
static inline char hexDigit(unsigned v) { return (char)(v < 10 ? '0' + v : 'a' + v - 10); }

static inline void toHex(const uint8_t* in, size_t n, char* out) {
  for (size_t i = 0; i < n; i++) {
    out[2 * i] = hexDigit(in[i] >> 4);
    out[2 * i + 1] = hexDigit(in[i] & 15u);
  }
}

// Exactly 8 lower-case hex digits.
static inline bool parseHex32(const char* s, size_t n, uint32_t* out) {
  if (n != 8) return false;
  uint32_t v = 0;
  for (size_t i = 0; i < 8; i++) {
    char c = s[i];
    if (!isLowerHex(c)) return false;
    v = (v << 4) | (uint32_t)(c <= '9' ? c - '0' : c - 'a' + 10);
  }
  *out = v;
  return true;
}

// ---- the nonce ----------------------------------------------------------------

// HMAC-SHA256 of msg with a kKeyLen-byte key (shorter than the 64-byte block,
// so the key is used as it is, zero-filled), cut to 16 bytes. Built by hand on a
// streaming SHA-256 policy `Sha`: begin(), add(const void*, size_t), finish(uint8_t[32]).
// The caller owns the hash state (on the ESP8266 a br_sha256_context), so
// nothing is allocated here and the whole thing needs only two 32-byte buffers.
//   HMAC(K, m) = H((K ^ opad) || H((K ^ ipad) || m)),  ipad = 0x36.., opad = 0x5c..
// Each pad block goes in as two halves: the key half, and 32 bytes of the pad byte.
template <class Sha>
static inline void hmac16Sha256(Sha& sha, const uint8_t key[kKeyLen], const uint8_t* msg, size_t len, uint8_t out[16]) {
  uint8_t half[32], inner[32];
  for (int round = 0; round < 2; round++) {
    const uint8_t pad = round == 0 ? 0x36 : 0x5c;
    sha.begin();
    for (size_t i = 0; i < 32; i++) half[i] = (uint8_t)(key[i] ^ pad);
    sha.add(half, 32);
    memset(half, pad, 32);
    sha.add(half, 32);
    if (round == 0) {
      sha.add(msg, len);
    } else {
      sha.add(inner, 32);
    }
    sha.finish(inner);
  }
  memcpy(out, inner, 16);
}

// out holds kNonceLen characters + NUL.
template <class C>
static inline void makeNonce(const C& crypto, const uint8_t* key, uint32_t nowMs, char* out) {
  uint8_t stamp[4] = {(uint8_t)(nowMs >> 24), (uint8_t)(nowMs >> 16), (uint8_t)(nowMs >> 8), (uint8_t)nowMs};
  uint8_t tag[16];
  crypto.hmac16(key, stamp, sizeof stamp, tag);
  toHex(stamp, sizeof stamp, out);
  toHex(tag, sizeof tag, out + 8);
  out[kNonceLen] = 0;
}

// Tells when millis() has wrapped (it counts 2^32 ms, 49.7 days, and starts again
// at 0). The caller then draws a NEW key: the time stamp in a nonce repeats after
// a wrap, and with the old key a header captured earlier would be valid again.
// Ask it often, at least once per 49 days: the device's main loop asks on every
// pass. A header from before the wrap then gets stale=true (right password) and
// the browser retries by itself.
struct WrapWatch {
  uint32_t last = 0;
  bool wrapped(uint32_t nowMs) {
    bool w = nowMs < last;
    last = nowMs;
    return w;
  }
};

// True when the nonce is ours (right tag for the current key) and younger than
// kNonceLifeMs. The age is a difference of unsigned millis(), so it is right
// near a wrap (the key changes there, so such a nonce is refused as stale
// anyway), and a time stamp from the future counts as expired.
template <class C>
DIGESTAUTH_NOINLINE static bool nonceValid(const C& crypto, const uint8_t* key, uint32_t nowMs, const char* nonce, size_t n) {
  if (n != kNonceLen) return false;
  uint32_t stamp;
  if (!parseHex32(nonce, 8, &stamp)) return false;
  char expect[kNonceLen + 1];
  makeNonce(crypto, key, stamp, expect);
  bool tagOk = ctEqual(expect, nonce, kNonceLen);
  uint32_t age = nowMs - stamp;
  return tagOk && age < kNonceLifeMs;
}

// ---- the Authorization header -------------------------------------------------

struct Fields {
  Piece username, realm, nonce, uri, response, cnonce, nc, qop;   // p == nullptr: not present
};

static inline bool isValueChar(char c) { return c > ' ' && c < 0x7f && c != ',' && c != '"'; }

// True when the value starts with the Digest scheme. The caller uses it to
// decide whether this module or the library's Basic check looks at the request.
static inline bool isDigestScheme(const char* h, size_t n) {
  return n >= 7 && equalsNoCaseP(h, 6, DIGESTAUTH_P("Digest")) && (h[6] == ' ' || h[6] == '\t');
}

// Which field is named `key` (n characters, any case)? Returns its slot and sets
// the length cap of its value, or nullptr for a key that is not one of ours
// (algorithm, opaque, ...). An if-chain on flash text, not a table: a table of
// names and caps would sit in RAM (96 bytes).
static inline Piece* fieldFor(Fields* f, const char* key, size_t n, size_t* cap) {
  if (equalsNoCaseP(key, n, DIGESTAUTH_P("username"))) { *cap = 64;        return &f->username; }
  if (equalsNoCaseP(key, n, DIGESTAUTH_P("realm")))    { *cap = 32;        return &f->realm; }
  if (equalsNoCaseP(key, n, DIGESTAUTH_P("nonce")))    { *cap = kNonceLen; return &f->nonce; }
  if (equalsNoCaseP(key, n, DIGESTAUTH_P("uri")))      { *cap = kMaxUri;   return &f->uri; }
  if (equalsNoCaseP(key, n, DIGESTAUTH_P("response"))) { *cap = 32;        return &f->response; }
  if (equalsNoCaseP(key, n, DIGESTAUTH_P("cnonce")))   { *cap = 64;        return &f->cnonce; }
  if (equalsNoCaseP(key, n, DIGESTAUTH_P("nc")))       { *cap = 8;         return &f->nc; }
  if (equalsNoCaseP(key, n, DIGESTAUTH_P("qop")))      { *cap = 4;         return &f->qop; }
  return nullptr;
}

// Reads `Digest key=value, key="value", ...` into views of the header text.
// Strict on purpose: a quoted value may not hold a backslash or a control
// character (so a user name with a backslash cannot log in: Firefox escapes it
// as \\ in the header), a known key may not repeat, and every known value has a
// length cap, so a hostile header is refused instead of read around. Unknown keys
// (algorithm, opaque, ...) are skipped.
static inline bool parseHeader(const char* h, size_t n, Fields* f) {
  memset(f, 0, sizeof *f);
  if (n > kMaxHeader || !isDigestScheme(h, n)) return false;
  size_t i = 7;
  for (;;) {
    while (i < n && (h[i] == ' ' || h[i] == '\t' || h[i] == ',')) i++;
    if (i >= n) break;
    size_t keyStart = i;
    while (i < n && h[i] != '=' && h[i] != ' ' && h[i] != ',' && h[i] != '"') i++;
    size_t keyLen = i - keyStart;
    if (keyLen == 0 || keyLen > 16 || i >= n || h[i] != '=') return false;
    const char* key = h + keyStart;
    i++;   // '='
    Piece value;
    if (i < n && h[i] == '"') {
      i++;
      size_t start = i;
      while (i < n && h[i] != '"') {
        if (h[i] == '\\' || (unsigned char)h[i] < 0x20 || (unsigned char)h[i] == 0x7f) return false;
        i++;
      }
      if (i >= n) return false;   // no closing quote
      value = Piece{h + start, i - start};
      i++;   // closing quote
    } else {
      size_t start = i;
      while (i < n && isValueChar(h[i])) i++;
      value = Piece{h + start, i - start};
    }
    if (i < n && h[i] != ',' && h[i] != ' ' && h[i] != '\t') return false;   // junk after a value
    size_t cap = 0;
    Piece* dest = fieldFor(f, key, keyLen, &cap);
    if (dest) {
      if (dest->p || value.n > cap) return false;   // repeated, or too long
      *dest = value;
    }
  }
  return f->username.p && f->realm.p && f->nonce.p && f->uri.p && f->response.p && f->cnonce.p && f->nc.p && f->qop.p;
}

static inline bool pieceEquals(const Piece& a, const char* b) {
  size_t n = strlen(b);
  return a.n == n && ctEqual(a.p, b, n);
}

// The expected response for a request, as 32 lower-case hex + NUL (RFC 2617
// 3.2.2.1 with qop=auth). Public so the tests can compare it with the RFC's
// own example.
template <class C>
static inline void response(const C& crypto, const char* user, const char* realm, const char* pass,
                            const char* method, const Piece& uri, const Piece& nonce, const Piece& nc,
                            const Piece& cnonce, char out[33]) {
  // The two separators are built in the frame from characters: a static Piece
  // (and its text) would sit in RAM for good.
  const char colonText[2] = {':', 0};
  const char colonAuthText[7] = {':', 'a', 'u', 't', 'h', ':', 0};
  const Piece colon = {colonText, 1};
  const Piece colonAuth = {colonAuthText, 6};
  char h1[33], h2[33];
  Piece a[5] = {piece(user), colon, piece(realm), colon, piece(pass)};
  crypto.md5Hex(a, 5, h1);
  Piece b[3] = {piece(method), colon, uri};
  crypto.md5Hex(b, 3, h2);
  Piece c[9] = {Piece{h1, 32}, colon, nonce, colon, nc, colon, cnonce, colonAuth, Piece{h2, 32}};
  crypto.md5Hex(c, 9, out);
}

// Checks one request. `header` is the Authorization value (not NUL-terminated
// necessarily: length given), `method` is "GET", "POST", ..., `path` is the
// request path without the query, `user`/`pass`/`realm` are what the device
// expects. The password must not be empty (the caller tests that first).
//
// The "uri" in the header must be the request path, with or without a "?query":
// the hash covers that uri, so a response is only good for the page it was made
// for. That covers the path only: the query is not compared with the request's
// own (the hash covers whatever query the client sent). A reverse proxy that
// rewrites the path (/smalltv/api/status outside, /api/status on the device) is
// refused, because the client's uri then differs from the path the device sees.
//
// Two siblings do the work, one after the other (TRAPS T13): checkResponse()
// (reads the header, the header rules and the MD5 response, no HMAC below it)
// and nonceValid() (the HMAC, no MD5 and no parsed fields above it). check()
// itself holds only the nonce's position in the header (8 bytes).
//
// checkResponse() returns Ok when the response is right and gives the nonce's
// place in the header; check() then asks about the nonce.
template <class C>
DIGESTAUTH_NOINLINE static Result checkResponse(const C& crypto, const char* header, size_t headerLen, const char* method,
                                                const char* path, const char* user, const char* pass, const char* realm,
                                                Piece* nonceOut) {
  Fields f;
  if (!parseHeader(header, headerLen, &f)) return Bad;
  *nonceOut = f.nonce;
  if (!equalsNoCaseP(f.qop.p, f.qop.n, DIGESTAUTH_P("auth"))) return Bad;
  if (!pieceEquals(f.username, user) || !pieceEquals(f.realm, realm)) return Bad;
  if (f.nc.n != 8 || f.response.n != 32) return Bad;
  for (size_t i = 0; i < 8; i++) if (!isLowerHex(lowerChar(f.nc.p[i]))) return Bad;
  size_t pathLen = strlen(path);
  if (f.uri.n < pathLen || memcmp(f.uri.p, path, pathLen) != 0) return Bad;
  if (f.uri.n > pathLen && f.uri.p[pathLen] != '?') return Bad;

  char expect[33];
  response(crypto, user, realm, pass, method, f.uri, f.nonce, f.nc, f.cnonce, expect);
  char got[32];
  for (size_t i = 0; i < 32; i++) got[i] = lowerChar(f.response.p[i]);
  if (!ctEqual(expect, got, 32)) return Bad;
  return Ok;
}

template <class C>
static inline Result check(const C& crypto, const uint8_t* key, uint32_t nowMs, const char* header, size_t headerLen,
                           const char* method, const char* path, const char* user, const char* pass,
                           const char* realm) {
  Piece nonce = {nullptr, 0};
  Result r = checkResponse(crypto, header, headerLen, method, path, user, pass, realm, &nonce);
  if (r != Ok) return r;
  return nonceValid(crypto, key, nowMs, nonce.p, nonce.n) ? Ok : Stale;
}

// The WWW-Authenticate value for a 401:
//   Digest realm="<realm>", qop="auth", nonce="<nonce>"[, stale=true]
// Returns its length, or 0 when it does not fit in cap. No opaque: nothing here
// uses it. Built with memcpy, not snprintf: the printf family has a large stack
// frame of its own, and the stack tools do not follow it. The fixed parts are
// flash text (DIGESTAUTH_P).
static inline bool append(char* out, size_t cap, size_t* n, const char* s) {
  size_t len = strlen(s);
  if (*n + len >= cap) return false;
  memcpy(out + *n, s, len);
  *n += len;
  return true;
}

static inline bool appendP(char* out, size_t cap, size_t* n, PStr s) {
  size_t len = pLen(s);
  if (*n + len >= cap) return false;
  for (size_t i = 0; i < len; i++) out[*n + i] = static_cast<char>(pByte(s, i));
  *n += len;
  return true;
}

static inline size_t challenge(char* out, size_t cap, const char* realm, const char* nonce, bool stale) {
  size_t n = 0;
  if (!appendP(out, cap, &n, DIGESTAUTH_P("Digest realm=\"")) || !append(out, cap, &n, realm) ||
      !appendP(out, cap, &n, DIGESTAUTH_P("\", qop=\"auth\", nonce=\"")) || !append(out, cap, &n, nonce) ||
      !(stale ? appendP(out, cap, &n, DIGESTAUTH_P("\", stale=true")) : appendP(out, cap, &n, DIGESTAUTH_P("\""))))
    return 0;
  out[n] = 0;
  return n;
}

}  // namespace digestauth
