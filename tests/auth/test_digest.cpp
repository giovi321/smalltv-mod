// Host tests for src/DigestAuth.h: the stateless Digest login of the ESP8266
// build (smalltv-mod#128). The header is pure, so every case here sets its own
// key and its own clock. All names, passwords and nonces are made up.
//
// What matters, in order:
//   1. the crypto stand-ins agree with published test vectors, and the response
//      matches RFC 2617's own example (so the other tests stand on something);
//   2. right login, fresh nonce: Ok. Wrong password: Bad, always, even with a
//      stale nonce (stale=true must not tell anyone that a guess was right);
//   3. a nonce from another boot, an expired one, a future one, an edited one:
//      Stale, and only with the right password;
//   4. two clients, and a third that only gets a 401, never disturb each other;
//   5. a malformed or hostile header is Bad, never a crash.
#include "ref_crypto.h"
#include <stdio.h>
#include <string>
#include <utility>
#include <vector>

using namespace digestauth;
using refcrypto::kCrypto;

static int g_failed = 0, g_checks = 0;
#define CHECK(cond, ...)                                                   \
  do {                                                                     \
    g_checks++;                                                            \
    if (!(cond)) {                                                         \
      g_failed++;                                                          \
      printf("FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond);               \
      printf(__VA_ARGS__);                                                 \
      printf("\n");                                                        \
    }                                                                      \
  } while (0)

static const char* kUser = "admin";
static const char* kPass = "test-pass-01";
static const char* kRealm = "SmallTV";

static uint8_t keyA[kKeyLen], keyB[kKeyLen];   // two "boots"

static std::string hexOf(const uint8_t* p, size_t n) {
  std::string s(2 * n, '0');
  toHex(p, n, &s[0]);
  return s;
}

static std::string nonceAt(const uint8_t* key, uint32_t t) {
  char n[kNonceLen + 1];
  makeNonce(kCrypto, key, t, n);
  return n;
}

using Pairs = std::vector<std::pair<std::string, std::string>>;

static std::string join(const Pairs& pairs) {
  std::string s = "Digest ";
  for (size_t i = 0; i < pairs.size(); i++) s += (i ? ", " : "") + pairs[i].first + "=" + pairs[i].second;
  return s;
}

// The fields a browser or curl sends, built with the real response function.
static Pairs fields(const std::string& nonce, const char* method, const std::string& uri, const char* pass,
                    const char* user = kUser, const char* cnonce = "0a4f113b", const char* nc = "00000001") {
  char resp[33];
  std::string n = nonce, u = uri, c = cnonce;
  response(kCrypto, user, kRealm, pass, method, Piece{u.data(), u.size()}, Piece{n.data(), n.size()},
           piece(nc), Piece{c.data(), c.size()}, resp);
  return Pairs{{"username", std::string("\"") + user + "\""}, {"realm", std::string("\"") + kRealm + "\""},
               {"nonce", "\"" + nonce + "\""},                 {"uri", "\"" + uri + "\""},
               {"algorithm", "MD5"},                           {"response", std::string("\"") + resp + "\""},
               {"qop", "auth"},                                {"nc", nc},
               {"cnonce", "\"" + std::string(cnonce) + "\""}};
}

static Result run(const std::string& header, uint32_t now, const uint8_t* key = keyA, const char* method = "GET",
                  const char* path = "/api/status", const char* pass = kPass) {
  return check(kCrypto, key, now, header.data(), header.size(), method, path, kUser, pass, kRealm);
}

static Result runPairs(const Pairs& p, uint32_t now) { return run(join(p), now); }

static void setField(Pairs& p, const char* name, const std::string& value) {
  for (auto& kv : p) if (kv.first == name) { kv.second = value; return; }
  p.push_back({name, value});
}
static void dropField(Pairs& p, const char* name) {
  for (size_t i = 0; i < p.size(); i++) if (p[i].first == name) { p.erase(p.begin() + i); return; }
}

static void testCryptoVectors() {
  uint8_t sum[16];
  refcrypto::md5("", sum);
  CHECK(hexOf(sum, 16) == "d41d8cd98f00b204e9800998ecf8427e", "md5 empty");
  refcrypto::md5("abc", sum);
  CHECK(hexOf(sum, 16) == "900150983cd24fb0d6963f7d28e17f72", "md5 abc");
  refcrypto::md5("12345678901234567890123456789012345678901234567890123456789012345678901234567890", sum);
  CHECK(hexOf(sum, 16) == "57edf4a22be3c955ac49da2e2107b67a", "md5 80 digits (two blocks)");

  uint8_t h[32];
  refcrypto::sha256("abc", h);
  CHECK(hexOf(h, 32) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 abc");
  // RFC 4231 test case 2
  refcrypto::hmacSha256((const uint8_t*)"Jefe", 4, "what do ya want for nothing?", h);
  CHECK(hexOf(h, 32) == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843", "hmac-sha256 rfc4231 #2");

  // RFC 2617 section 3.5: the response the RFC prints for this request.
  char resp[33];
  std::string nonce = "dcd98b7102dd2f0e8b11d0f600bfb0c093", uri = "/dir/index.html";
  response(kCrypto, "Mufasa", "testrealm@host.com", "Circle Of Life", "GET", Piece{uri.data(), uri.size()},
           Piece{nonce.data(), nonce.size()}, piece("00000001"), piece("0a4f113b"), resp);
  CHECK(std::string(resp) == "6629fae49393a05397450978507c4ef1", "rfc2617 example: %s", resp);
}

// The HMAC the device runs (digestauth::hmac16Sha256) is built by hand from a
// streaming SHA-256, so it is held to the RFC 4231 vectors and to the textbook
// HMAC. The keys here are shorter than 32 bytes in the RFC cases: a key is
// zero-filled up to the block, so a short key is the same key with zeros after it.
static std::string hmacOf(const uint8_t* key32, const std::string& msg) {
  uint8_t out[16];
  refcrypto::RefSha sha;
  hmac16Sha256(sha, key32, (const uint8_t*)msg.data(), msg.size(), out);
  return hexOf(out, 16);
}

static void testHmacComposition() {
  uint8_t key[kKeyLen];
  memset(key, 0, sizeof key);
  memset(key, 0x0b, 20);   // RFC 4231 case 1
  CHECK(hmacOf(key, "Hi There") == "b0344c61d8db38535ca8afceaf0bf12b", "rfc4231 #1: %s", hmacOf(key, "Hi There").c_str());
  memset(key, 0, sizeof key);
  memcpy(key, "Jefe", 4);   // case 2
  CHECK(hmacOf(key, "what do ya want for nothing?") == "5bdcc146bf60754e6a042426089575c7", "rfc4231 #2");
  memset(key, 0, sizeof key);
  memset(key, 0xaa, 20);   // case 3
  CHECK(hmacOf(key, std::string(50, (char)0xdd)) == "773ea91e36800e46854db8ebd09181a7", "rfc4231 #3");

  // Against the textbook HMAC: many keys, message lengths 0..130 (0, 1 block, 2 blocks).
  uint32_t seed = 12345;
  auto rnd = [&seed]() { seed = seed * 1664525u + 1013904223u; return (uint8_t)(seed >> 24); };
  int mismatches = 0;
  for (int round = 0; round < 60; round++) {
    uint8_t k[kKeyLen];
    for (auto& b : k) b = rnd();
    for (size_t len = 0; len <= 130; len += (len < 8 ? 1 : 13)) {
      std::string m(len, 0);
      for (auto& c : m) c = (char)rnd();
      uint8_t full[32];
      refcrypto::hmacSha256(k, kKeyLen, m, full);
      if (hmacOf(k, m) != hexOf(full, 16)) mismatches++;
    }
  }
  CHECK(mismatches == 0, "%d of the random cases differ from the textbook HMAC", mismatches);

  // What each hash reads: 64 bytes of pad + the message, then 64 + 32. Nothing
  // from beyond the message (the core's helper read 1,024 bytes of a 4-byte stamp).
  refcrypto::RefSha::log().clear();
  uint8_t out[16];
  uint8_t stamp[4] = {1, 2, 3, 4};
  refcrypto::RefSha sha;
  hmac16Sha256(sha, keyA, stamp, sizeof stamp, out);
  size_t begins = 0, inner = 0, outer = 0;
  for (size_t n : refcrypto::RefSha::log()) {
    if (n == 0) begins++;
    else (begins == 1 ? inner : outer) += n;
  }
  CHECK(begins == 2, "two hashes (inner, outer): %zu", begins);
  CHECK(inner == 64 + sizeof stamp, "inner hash read %zu bytes", inner);
  CHECK(outer == 64 + 32, "outer hash read %zu bytes", outer);
  // The output is cut to 16 bytes and nothing past them is written.
  uint8_t guard[20];
  memset(guard, 0xee, sizeof guard);
  hmac16Sha256(sha, keyA, stamp, sizeof stamp, guard);
  bool tail = true;
  for (size_t i = 16; i < 20; i++) tail = tail && guard[i] == 0xee;
  CHECK(tail, "writes exactly 16 bytes");
  // And the nonce made with it is the nonce the textbook HMAC makes.
  char a[kNonceLen + 1], b[kNonceLen + 1];
  makeNonce(refcrypto::kCrypto, keyA, 0x0a0b0c0d, a);
  makeNonce(refcrypto::kComposedCrypto, keyA, 0x0a0b0c0d, b);
  CHECK(strcmp(a, b) == 0, "nonce with the hand-built HMAC: %s vs %s", a, b);
  std::string hdr = join(fields(nonceAt(keyA, 5000), "GET", "/api/status", kPass));
  CHECK(check(refcrypto::kComposedCrypto, keyA, 5000, hdr.data(), hdr.size(), "GET", "/api/status", kUser, kPass, kRealm) == Ok,
        "a login whose nonce was checked with the hand-built HMAC");
  CHECK(check(refcrypto::kComposedCrypto, keyB, 5000, hdr.data(), hdr.size(), "GET", "/api/status", kUser, kPass, kRealm) == Stale,
        "...and a nonce of another boot is stale with it too");
}

static void testNonce() {
  std::string n = nonceAt(keyA, 0x01020304);
  CHECK(n.size() == kNonceLen, "length %zu", n.size());
  CHECK(n.substr(0, 8) == "01020304", "the first 8 characters are the time stamp: %s", n.c_str());
  bool hex = true;
  for (char c : n) hex = hex && isLowerHex(c);
  CHECK(hex, "lower-case hex only");
  CHECK(n == nonceAt(keyA, 0x01020304), "same key and time, same nonce");
  CHECK(n != nonceAt(keyA, 0x01020305), "another time, another nonce");
  CHECK(n.substr(8) != nonceAt(keyA, 0x01020305).substr(8), "the tag depends on the time");
  CHECK(n.substr(8) != nonceAt(keyB, 0x01020304).substr(8), "the tag depends on the key");
  // The tag is the first 16 bytes of HMAC-SHA256 over the 4 big-endian time bytes.
  uint8_t stamp[4] = {1, 2, 3, 4}, full[32];
  refcrypto::hmacSha256(keyA, kKeyLen, std::string((const char*)stamp, 4), full);
  CHECK(n.substr(8) == hexOf(full, 16), "tag is HMAC-SHA256(key, stamp) cut to 16 bytes");
  CHECK(nonceValid(kCrypto, keyA, 0x01020304, n.data(), n.size()), "valid at the moment it was made");
}

static void testLogin() {
  std::string nonce = nonceAt(keyA, 1000);
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass), 1000) == Ok, "right password, fresh nonce");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass), 1000 + 60000) == Ok, "still fine a minute later");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", "test-pass-02"), 1000) == Bad, "wrong password");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", "test-pass-0"), 1000) == Bad, "password one short");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", "test-pass-011"), 1000) == Bad, "password one long");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass, "root"), 1000) == Bad, "wrong user name");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", "test-pass-02", "root"), 1000) == Bad, "both wrong");
  CHECK(run(join(fields(nonce, "GET", "/api/status", kPass)), 1000, keyA, "GET", "/api/status", "other-pass") == Bad,
        "the device's password differs from the one the client used");
  // The header form the three common clients use differs only in order and quoting.
  Pairs p = fields(nonce, "GET", "/api/status", kPass);
  Pairs chrome = {p[0], p[1], p[2], p[3], p[4], p[5], {"qop", "auth"}, {"nc", "00000001"}, p[8]};   // curl-like
  CHECK(runPairs(chrome, 1000) == Ok, "curl-like order");
  Pairs firefox = {p[8], p[7], p[6], p[5], p[4], p[3], p[2], p[1], p[0]};   // reversed
  CHECK(runPairs(firefox, 1000) == Ok, "reversed order");
  Pairs quoted = p;
  setField(quoted, "qop", "\"auth\"");
  setField(quoted, "nc", "00000001");
  setField(quoted, "algorithm", "\"MD5\"");
  CHECK(runPairs(quoted, 1000) == Ok, "quoted qop and algorithm");
  Pairs upper = p;
  for (auto& kv : upper) for (auto& c : kv.first) c = (char)((c >= 'a' && c <= 'z') ? c - 32 : c);
  CHECK(runPairs(upper, 1000) == Ok, "parameter names are not case sensitive");
  std::string lowerScheme = join(p).replace(0, 6, "digest");
  CHECK(run(lowerScheme, 1000) == Ok, "scheme name is not case sensitive");
  Pairs shout = p;
  std::string r = std::string(p[5].second);
  for (auto& c : r) c = (char)((c >= 'a' && c <= 'f') ? c - 32 : c);
  setField(shout, "response", r);
  CHECK(runPairs(shout, 1000) == Ok, "an upper-case response is the same number");
}

static void testHeadersAreBoundToTheRequest() {
  std::string nonce = nonceAt(keyA, 1000);
  CHECK(run(join(fields(nonce, "POST", "/api/config", kPass)), 1000, keyA, "POST", "/api/config") == Ok, "POST ok");
  CHECK(run(join(fields(nonce, "GET", "/api/config", kPass)), 1000, keyA, "POST", "/api/config") == Bad,
        "a GET response does not open a POST");
  CHECK(run(join(fields(nonce, "HEAD", "/api/status", kPass)), 1000, keyA, "HEAD", "/api/status") == Ok, "HEAD ok");
  CHECK(run(join(fields(nonce, "GET", "/api/status", kPass)), 1000, keyA, "GET", "/api/export") == Bad,
        "a response for /api/status does not open /api/export");
  CHECK(run(join(fields(nonce, "GET", "/api/export", kPass)), 1000, keyA, "GET", "/api/export") == Ok, "export with its own response");
  CHECK(run(join(fields(nonce, "GET", "/api/status?x=1", kPass)), 1000, keyA, "GET", "/api/status") == Ok,
        "a query after the path is fine");
  CHECK(run(join(fields(nonce, "GET", "/api/status?a=1,2&b=username=x", kPass)), 1000, keyA, "GET", "/api/status") == Ok,
        "commas and = inside a quoted uri are not parameters");
  CHECK(run(join(fields(nonce, "GET", "/api/statusx", kPass)), 1000, keyA, "GET", "/api/status") == Bad, "longer path");
  CHECK(run(join(fields(nonce, "GET", "/api/stat", kPass)), 1000, keyA, "GET", "/api/status") == Bad, "shorter path");
  CHECK(run(join(fields(nonce, "GET", "/api/status/", kPass)), 1000, keyA, "GET", "/api/status") == Bad, "trailing slash");
  CHECK(run(join(fields(nonce, "GET", "/", kPass)), 1000, keyA, "GET", "/") == Ok, "root");
  // "nonce=" text inside another value must not be read as the nonce.
  Pairs p = fields(nonce, "GET", "/api/status", kPass, kUser, "nonce=00000000");
  CHECK(runPairs(p, 1000) == Ok, "cnonce that looks like a parameter");
  Pairs q = fields(nonce, "GET", "/api/status?username=evil", kPass);
  CHECK(runPairs(q, 1000) == Ok, "uri that looks like a parameter");
}

static void testStaleAndExpiry() {
  std::string nonce = nonceAt(keyA, 1000);
  const uint32_t life = kNonceLifeMs;
  CHECK(life >= 120000 && life <= 600000, "a few minutes: %u ms", (unsigned)life);
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass), 1000 + life - 1) == Ok, "one ms before it runs out");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass), 1000 + life) == Stale, "at the limit");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass), 1000 + life + 1) == Stale, "after the limit");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass), 1000 + 3 * life) == Stale, "much later");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", "test-pass-02"), 1000 + life) == Bad,
        "expired nonce and wrong password: no stale (a guess is not told it was right)");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass, "root"), 1000 + life) == Bad, "expired, wrong user");

  // From another boot: right password, our key differs.
  std::string old = nonceAt(keyB, 1000);
  CHECK(runPairs(fields(old, "GET", "/api/status", kPass), 1000) == Stale, "nonce from another boot");
  CHECK(runPairs(fields(old, "GET", "/api/status", "test-pass-02"), 1000) == Bad, "other boot, wrong password");

  // From the future (the clock restarted, or someone made it up).
  std::string later = nonceAt(keyA, 5000);
  CHECK(runPairs(fields(later, "GET", "/api/status", kPass), 4000) == Stale, "time stamp ahead of the clock");

  // millis() wraps after 49 days: the age is a difference of unsigned numbers.
  std::string w = nonceAt(keyA, 0xFFFFFF00u);
  CHECK(runPairs(fields(w, "GET", "/api/status", kPass), 100) == Ok, "across the wrap, young");
  CHECK(runPairs(fields(w, "GET", "/api/status", kPass), 0xFFFFFF00u + life) == Stale, "across the wrap, old");

  // Edited nonces: the tag no longer fits, so the right password only earns stale=true.
  std::string edited = nonce;
  edited[kNonceLen - 1] = (edited[kNonceLen - 1] == '0') ? '1' : '0';
  CHECK(runPairs(fields(edited, "GET", "/api/status", kPass), 1000) == Stale, "last tag digit changed");
  edited = nonce;
  edited[8] = (edited[8] == '0') ? '1' : '0';
  CHECK(runPairs(fields(edited, "GET", "/api/status", kPass), 1000) == Stale, "first tag digit changed");
  // An expired nonce with its time stamp moved forward to look fresh.
  std::string expired = nonceAt(keyA, 0);
  std::string forged = nonceAt(keyA, 400000);
  std::string moved = forged.substr(0, 8) + expired.substr(8);
  CHECK(runPairs(fields(moved, "GET", "/api/status", kPass), 400000) == Stale, "time stamp moved, old tag");
  // A made-up nonce of the right shape.
  CHECK(runPairs(fields("00000000" + std::string(32, 'a'), "GET", "/api/status", kPass), 1000) == Stale, "made-up tag");
  CHECK(runPairs(fields("00000000" + std::string(32, 'A'), "GET", "/api/status", kPass), 1000) == Stale, "upper-case tag");
  CHECK(runPairs(fields("zzzzzzzz" + std::string(32, 'a'), "GET", "/api/status", kPass), 1000) == Stale, "time stamp not hex");
  CHECK(runPairs(fields("abc", "GET", "/api/status", kPass), 1000) == Stale, "short nonce, right password");
  CHECK(runPairs(fields(std::string(41, 'a'), "GET", "/api/status", kPass), 1000) == Bad, "nonce over the length cap");
}

static void testTwoClients() {
  // Client A gets a 401 at t=1000 and client B at t=1500; a third client only
  // asks for a 401 at t=2000. Nothing is kept on the device, so all three
  // nonces stay valid, in any order, for the same 5 minutes.
  std::string a = nonceAt(keyA, 1000), b = nonceAt(keyA, 1500), c = nonceAt(keyA, 2000);
  CHECK(a != b && b != c && a != c, "three different nonces");
  int ok = 0;
  for (int i = 0; i < 60; i++) {
    uint32_t now = 3000 + (uint32_t)i * 4000;   // up to ~4 minutes
    const char* path = (i % 3 == 0) ? "/api/status" : (i % 3 == 1) ? "/api/config" : "/api/themes";
    ok += run(join(fields(a, "GET", path, kPass, kUser, "aaaaaaaa")), now, keyA, "GET", path) == Ok;
    ok += run(join(fields(b, "GET", path, kPass, kUser, "bbbbbbbb")), now, keyA, "GET", path) == Ok;
    ok += run(join(fields(c, "GET", path, kPass, kUser, "cccccccc")), now, keyA, "GET", path) == Ok;
  }
  CHECK(ok == 180, "180 requests from 3 clients, %d passed", ok);
  // A runs out first, B after it, and the others do not follow A.
  CHECK(runPairs(fields(a, "GET", "/api/status", kPass), 1000 + kNonceLifeMs) == Stale, "A expired");
  CHECK(runPairs(fields(b, "GET", "/api/status", kPass), 1000 + kNonceLifeMs) == Ok, "B still fine");
  CHECK(runPairs(fields(b, "GET", "/api/status", kPass), 1500 + kNonceLifeMs) == Stale, "B expired");
  // The retry after stale=true: a fresh nonce works at once.
  std::string fresh = nonceAt(keyA, 1000 + kNonceLifeMs + 5);
  CHECK(runPairs(fields(fresh, "GET", "/api/status", kPass), 1000 + kNonceLifeMs + 5) == Ok, "retry with a new nonce");
}

static void testMalformed() {
  std::string nonce = nonceAt(keyA, 1000);
  Pairs good = fields(nonce, "GET", "/api/status", kPass);
  CHECK(runPairs(good, 1000) == Ok, "the baseline passes");

  static const char* const required[] = {"username", "realm", "nonce", "uri", "response", "qop", "nc", "cnonce"};
  for (const char* name : required) {
    Pairs p = good;
    dropField(p, name);
    CHECK(runPairs(p, 1000) == Bad, "missing %s", name);
    Pairs d = good;
    d.push_back({name, d[0].first == name ? d[0].second : "\"x\""});
    CHECK(runPairs(d, 1000) == Bad, "%s twice", name);
  }
  Pairs p = good;
  setField(p, "qop", "auth-int");
  CHECK(runPairs(p, 1000) == Bad, "qop=auth-int");
  p = good;
  setField(p, "qop", "authx");
  CHECK(runPairs(p, 1000) == Bad, "qop longer than auth");
  // Four characters pass the field's length cap, so only the qop rule itself refuses this one
  // (the hash does not contain qop: the response is the right one).
  p = good;
  setField(p, "qop", "abcd");
  CHECK(runPairs(p, 1000) == Bad, "qop of the right length but not auth");
  p = good;
  setField(p, "qop", "AUTH");
  CHECK(runPairs(p, 1000) == Ok, "qop in upper case");
  // A 7-digit nc as the LAST field, with a hex digit right after the header's end: the length
  // rule must refuse it before anything reads an eighth character.
  {
    Pairs q = fields(nonce, "GET", "/api/status", kPass, kUser, "0a4f113b", "0000001");
    Pairs last;
    for (auto& kv : q) if (kv.first != "nc") last.push_back(kv);
    last.push_back({"nc", "0000001"});
    std::string h = join(last);
    std::string block = h + "a";   // the byte after the end is a hex digit
    CHECK(check(kCrypto, keyA, 1000, block.data(), h.size(), "GET", "/api/status", kUser, kPass, kRealm) == Bad,
          "nc of seven digits at the end of the header");
  }
  // nc goes into the hash, so these carry the right response for their nc:
  // only the length and hex rules can refuse them.
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass, kUser, "0a4f113b", "0000000g"), 1000) == Bad, "nc not hex");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass, kUser, "0a4f113b", "000000001"), 1000) == Bad, "nc nine digits");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass, kUser, "0a4f113b", "0000001"), 1000) == Bad, "nc seven digits");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass, kUser, "0a4f113b", "0000000A"), 1000) == Ok, "nc in upper-case hex");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass, kUser, "0a4f113b", "000000ff"), 1000) == Ok, "nc counts up");
  std::string resp = good[5].second;   // "\"....\""
  p = good;
  setField(p, "response", resp.substr(0, resp.size() - 2) + "\"");
  CHECK(runPairs(p, 1000) == Bad, "response one digit short");
  p = good;
  setField(p, "response", resp.substr(0, resp.size() - 1) + "0\"");
  CHECK(runPairs(p, 1000) == Bad, "response one digit long");
  p = good;
  setField(p, "realm", "\"SmallTv\"");
  CHECK(runPairs(p, 1000) == Bad, "realm differs in case");
  p = good;
  setField(p, "realm", "\"\"");
  CHECK(runPairs(p, 1000) == Bad, "empty realm");
  p = good;
  setField(p, "username", "\"\"");
  CHECK(runPairs(p, 1000) == Bad, "empty user");

  // Length caps: one over each.
  p = good; setField(p, "username", "\"" + std::string(65, 'u') + "\""); CHECK(runPairs(p, 1000) == Bad, "username 65");
  p = good; setField(p, "realm", "\"" + std::string(33, 'r') + "\""); CHECK(runPairs(p, 1000) == Bad, "realm 33");
  p = good; setField(p, "uri", "\"/" + std::string(256, 'p') + "\""); CHECK(runPairs(p, 1000) == Bad, "uri 257");
  p = good; setField(p, "cnonce", "\"" + std::string(65, 'c') + "\""); CHECK(runPairs(p, 1000) == Bad, "cnonce 65");
  p = good; setField(p, "algorithm", std::string(2000, 'a')); CHECK(runPairs(p, 1000) == Bad, "header over the total cap");

  // Whole-header shapes.
  CHECK(run("", 1000) == Bad, "empty");
  CHECK(run("Digest", 1000) == Bad, "scheme only");
  CHECK(run("Digest ", 1000) == Bad, "scheme and space");
  CHECK(run("Digest ,,, ,", 1000) == Bad, "only separators");
  CHECK(run("Basic YWRtaW46dGVzdC1wYXNzLTAx", 1000) == Bad, "Basic is not this module's");
  CHECK(!isDigestScheme("Basic YWRtaW46dGVzdA==", 22), "Basic is not Digest");
  CHECK(!isDigestScheme("Digestx a=b", 11), "Digestx is not Digest");
  CHECK(isDigestScheme("Digest a=b", 10), "Digest is Digest");
  CHECK(run("Bearer abc", 1000) == Bad, "another scheme");
  CHECK(run(join(good).substr(7), 1000) == Bad, "no scheme");
  CHECK(run(join(good) + ", username=\"admin", 1000) == Bad, "unterminated quote at the end");
  CHECK(run(join(good).substr(0, join(good).size() - 1), 1000) == Bad, "cut inside the last quote");
  for (size_t cut = 0; cut < join(good).size(); cut += 7) {
    Result r = run(join(good).substr(0, cut), 1000);
    CHECK(r != Ok || cut == join(good).size(), "a cut at %zu must not pass", cut);
  }
  // These carry the RIGHT response for the odd value, so only the parser's own
  // rule can refuse them.
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass, kUser, "ab\\cd"), 1000) == Bad, "backslash in a quoted value");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass, kUser, "a\tb"), 1000) == Bad, "control character in a quoted value");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass, kUser, "a\x7f" "b"), 1000) == Bad, "DEL in a quoted value");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass, kUser, "ab cd,ef=gh"), 1000) == Ok, "space, comma and = in a quoted value are fine");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass, kUser, std::string(64, 'c').c_str()), 1000) == Ok, "cnonce of 64 is fine");
  CHECK(runPairs(fields(nonce, "GET", "/api/status", kPass, kUser, std::string(65, 'c').c_str()), 1000) == Bad, "cnonce of 65 with its right response");
  CHECK(run(join(good) + "x", 1000) == Bad, "junk after the last value");
  CHECK(run("Digest username=\"admin\"realm=\"SmallTV\"", 1000) == Bad, "no separator between pairs");
  CHECK(run("Digest username = \"admin\"", 1000) == Bad, "spaces around =");
  CHECK(run("Digest =abc", 1000) == Bad, "empty key");
  CHECK(run("Digest " + std::string(17, 'k') + "=1", 1000) == Bad, "key over 16 characters");
  CHECK(run("Digest username", 1000) == Bad, "key without =");

  // Huge headers: refused without being read, and without trouble.
  std::string big = "Digest username=\"" + std::string(200000, 'a') + "\"";
  CHECK(run(big, 1000) == Bad, "200 KB header");
  std::string many = "Digest ";
  for (int i = 0; i < 5000; i++) many += "k=v,";
  CHECK(run(many, 1000) == Bad, "5000 unknown pairs");
  std::string exactly = join(good);
  while (exactly.size() < kMaxHeader) exactly += " ";
  CHECK(run(exactly, 1000) == Ok, "a header of exactly %zu bytes is read", (size_t)kMaxHeader);
  CHECK(run(exactly + " ", 1000) == Bad, "one byte over the total cap");
  // Not NUL-terminated and with an embedded NUL: the length decides.
  std::string withNul = join(good);
  withNul[10] = '\0';
  CHECK(run(withNul, 1000) == Bad, "NUL inside the header");
  std::string buf = join(good) + "garbage-after-the-length";
  CHECK(check(kCrypto, keyA, 1000, buf.data(), join(good).size(), "GET", "/api/status", kUser, kPass, kRealm) == Ok,
        "only the given length is read");
}

static void testChallenge() {
  std::string n = nonceAt(keyA, 42);
  char out[200];
  size_t len = challenge(out, sizeof out, kRealm, n.c_str(), false);
  CHECK(std::string(out) == "Digest realm=\"SmallTV\", qop=\"auth\", nonce=\"" + n + "\"" && len == strlen(out), "fresh: %s", out);
  len = challenge(out, sizeof out, kRealm, n.c_str(), true);
  CHECK(std::string(out) == "Digest realm=\"SmallTV\", qop=\"auth\", nonce=\"" + n + "\", stale=true" && len == strlen(out), "stale: %s", out);
  CHECK(strstr(out, "opaque") == nullptr, "no opaque");
  char small[200];
  size_t need = challenge(small, sizeof small, kRealm, n.c_str(), true);
  CHECK(challenge(small, need + 1, kRealm, n.c_str(), true) == need, "exact fit");
  CHECK(challenge(small, need, kRealm, n.c_str(), true) == 0, "one byte short");
  CHECK(challenge(small, 0, kRealm, n.c_str(), true) == 0, "no room");
  // The plain-text appender keeps room for the NUL itself. In challenge() a part
  // always follows realm and nonce, so only a direct call sees a part that fills
  // the buffer to the last byte.
  char piece[4];
  size_t used = 0;
  CHECK(!append(piece, 3, &used, "abc") && used == 0, "a part that fills the buffer leaves no room for the NUL");
  CHECK(append(piece, 4, &used, "abc") && used == 3, "a part with room for the NUL fits");
  CHECK(need < 128, "the 401 header stays small: %zu", need);
  // The nonce in the challenge is accepted when the client answers it.
  std::string h = join(fields(n, "GET", "/api/status", kPass));
  CHECK(run(h, 42 + 1000) == Ok, "round trip");
}

// Text in flash (the ESP8266's RAM is small: the parser's names and the 401's
// text are PROGMEM there). On the host the shim hides the real address in the
// PStr, so only the read functions can get at the text. A plain read of the
// stored value is then a wrong address: the text is not there (or the run
// dies). tests/auth/test_pgm_misuse.sh holds the other half: the plain uses
// that must not even compile.
static void testFlashText() {
  PStr abc = DIGESTAUTH_P("abc");
  CHECK(pLen(abc) == 3, "length of the flash text: %zu", pLen(abc));
  CHECK(pLen(DIGESTAUTH_P("")) == 0, "empty flash text");
  const char* real = hostdetail::decode(abc);
  CHECK(strcmp(real, "abc") == 0, "the shim decodes to the text");
  CHECK(abc.bits != (uintptr_t)real, "the stored value is not the text's address (a plain read would miss)");
  CHECK(DIGESTAUTH_P("abc").bits != DIGESTAUTH_P("abd").bits, "different texts, different values");

  CHECK(equalsNoCaseP("abc", 3, abc), "same");
  CHECK(equalsNoCaseP("AbC", 3, abc), "case does not matter");
  CHECK(equalsNoCaseP("ABC", 3, abc), "upper case");
  CHECK(!equalsNoCaseP("abd", 3, abc), "last character differs");
  CHECK(!equalsNoCaseP("bbc", 3, abc), "first character differs");
  CHECK(!equalsNoCaseP("ab", 2, abc), "a prefix is not equal");
  CHECK(!equalsNoCaseP("abcd", 4, abc), "a longer text is not equal");
  CHECK(!equalsNoCaseP("abcd", 3, DIGESTAUTH_P("abcd")), "the length given counts, not the text's end");
  CHECK(!equalsNoCaseP("a\0c", 3, abc), "a NUL inside the text");
  CHECK(!equalsNoCaseP("\xc1" "bc", 3, abc), "a byte over 0x7f is not a letter");
  CHECK(!equalsNoCaseP("@bc", 3, abc), "'@' is not 'a' with a case bit");
  CHECK(!equalsNoCaseP("`bc", 3, DIGESTAUTH_P("@bc")), "'`' is not '@'");
  CHECK(equalsNoCaseP("", 0, DIGESTAUTH_P("")), "both empty");
  CHECK(!equalsNoCaseP("", 0, abc), "empty against text");

  char buf[8];
  memset(buf, 'x', sizeof buf);
  copyP(buf, sizeof buf, abc);
  CHECK(strcmp(buf, "abc") == 0 && buf[4] == 'x', "copy with room: %s", buf);
  memset(buf, 'x', sizeof buf);
  copyP(buf, 3, abc);
  CHECK(strcmp(buf, "ab") == 0 && buf[3] == 'x', "copy cut to the room, with its NUL: %s", buf);
  memset(buf, 'x', sizeof buf);
  copyP(buf, 1, abc);
  CHECK(buf[0] == 0 && buf[1] == 'x', "room for only the NUL");
  copyP(buf, 0, abc);
  CHECK(buf[0] == 0 && buf[1] == 'x', "no room: nothing written");
  memset(buf, 'x', sizeof buf);
  copyP(buf, sizeof buf, DIGESTAUTH_P("OPTIONS"));
  CHECK(strcmp(buf, "OPTIONS") == 0, "the longest method name fits 8 bytes: %s", buf);

  // The parts of the 401 text and the parser's names come from flash: each name
  // is accepted in any case, and a name one letter off is not one of them.
  const char* const names[] = {"username", "realm", "nonce", "uri", "response", "cnonce", "nc", "qop"};
  std::string nonce = nonceAt(keyA, 1000);
  Pairs good = fields(nonce, "GET", "/api/status", kPass);
  for (const char* name : names) {
    std::string wrong = name;
    wrong[wrong.size() - 1] = (char)(wrong[wrong.size() - 1] ^ 1);
    Pairs p = good;
    for (auto& kv : p) if (kv.first == name) kv.first = wrong;
    CHECK(runPairs(p, 1000) == Bad, "field name %s with its last letter changed is not that field", name);
    Pairs q = good;
    for (auto& kv : q) if (kv.first == name) kv.first = std::string(name) + "x";
    CHECK(runPairs(q, 1000) == Bad, "field name %sx is not that field", name);
  }
  CHECK(isDigestScheme("DIGEST a=b", 10) && isDigestScheme("dIgEsT\ta=b", 10), "the scheme in any case, tab or space after it");
  CHECK(!isDigestScheme("Digesx a=b", 10) && !isDigestScheme("Digest", 6), "the scheme must be whole and followed by a blank");
}

// ---- the 49.7-day replay (review of smalltv-mod#166) ------------------------
//
// The nonce carries millis() as 32 bits, so its stamp comes round again after
// 2^32 ms. With one key for the whole boot, a header sniffed at time t would
// open the device again at t + 2^32 ms. The fix: the key is drawn again when
// millis() wraps (WrapWatch tells when). This is a small model of the device: a
// clock in 64 bits, the 32 low bits are what millis() shows, and a "loop" that
// asks the watch every 30 s and draws a new key when it says "wrapped".

static void testWrapWatch() {
  WrapWatch w;
  CHECK(!w.wrapped(0), "the first look at 0 is no wrap");
  CHECK(!w.wrapped(5), "time moving on is no wrap");
  CHECK(!w.wrapped(5), "time standing still is no wrap");
  CHECK(!w.wrapped(0xFFFFFFFFu), "the top of the range is no wrap");
  CHECK(w.wrapped(3), "after the top, a smaller number is a wrap");
  CHECK(!w.wrapped(4), "and only once");
  WrapWatch v;
  CHECK(!v.wrapped(0x80000000u), "a late first look");
  CHECK(v.wrapped(0x7FFFFFFFu), "a smaller number is a wrap, whatever it is");
}

struct Device {
  uint8_t key[kKeyLen];
  WrapWatch watch;
  uint64_t clock = 0;   // ms since boot, 64 bits: the model's own truth
  int draws = 0;
  void drawKey() {      // a new random key: here, one that no earlier one equals
    draws++;
    for (size_t i = 0; i < kKeyLen; i++) key[i] = (uint8_t)(draws * 37 + i * 11 + 5);
  }
  Device() { drawKey(); }   // the draw at boot
  uint32_t now() const { return (uint32_t)clock; }
  // The main loop: time passes, and the watch is asked every 30 s.
  void advanceTo(uint64_t to) {
    while (clock < to) {
      clock = (to - clock > 30000) ? clock + 30000 : to;
      if (watch.wrapped(now())) drawKey();
    }
  }
};

static void testReplayAfterTheClockWraps() {
  Device d;
  d.advanceTo(600000);   // 10 minutes after boot
  std::string nonce = nonceAt(d.key, d.now());
  std::string captured = join(fields(nonce, "GET", "/api/status", kPass));   // what a sniffer sees
  CHECK(run(captured, d.now(), d.key) == Ok, "the header opens the device at once");
  CHECK(run(captured, d.now() + 60000, d.key) == Ok, "and a minute later (replay inside the 5 minutes: known, in the PR text)");

  // Control: the problem is real. The same key 2^32 ms later has the same stamp.
  uint8_t sameKey[kKeyLen];
  memcpy(sameKey, d.key, kKeyLen);
  CHECK(run(captured, (uint32_t)(d.clock + 4294967296ULL), sameKey) == Ok,
        "control: with the boot's key kept, the old header opens the device again 2^32 ms later");

  // The model: the key is drawn again at the wrap, so the same moment refuses it.
  d.advanceTo(d.clock + 4294967296ULL);
  CHECK(d.now() == 600000u, "the model's clock shows the same 32 bits again: %u", (unsigned)d.now());
  CHECK(d.draws == 2, "one new key after one wrap, %d draws", d.draws);
  CHECK(run(captured, d.now(), d.key) == Stale, "the old header is refused 2^32 ms later (right password: stale, not Ok)");
  CHECK(run(captured, d.now() + 1, d.key) == Stale, "and one ms later");
  CHECK(run(join(fields(nonce, "GET", "/api/status", "test-pass-02")), d.now(), d.key) == Bad, "a wrong password is still Bad");
  // The client's retry after stale=true works at once, on the new key.
  std::string fresh = nonceAt(d.key, d.now());
  CHECK(run(join(fields(fresh, "GET", "/api/status", kPass)), d.now(), d.key) == Ok, "a fresh nonce works after the wrap");

  // Two wraps later (99 days after boot): the first header is still refused.
  d.advanceTo(d.clock + 4294967296ULL);
  CHECK(d.draws == 3, "a second wrap, a third key: %d", d.draws);
  CHECK(d.now() == 600000u, "same 32 bits again");
  CHECK(run(captured, d.now(), d.key) == Stale, "refused after two wraps");
  CHECK(run(join(fields(fresh, "GET", "/api/status", kPass)), d.now(), d.key) == Stale, "a header of the second epoch is refused too");
}

static void testNormalLifeAcrossTheWrap() {
  Device d;
  d.advanceTo(4294967296ULL - 100000);   // 100 s before millis() wraps
  CHECK(d.draws == 1, "no wrap yet");
  std::string before = nonceAt(d.key, d.now());
  CHECK(run(join(fields(before, "GET", "/api/status", kPass)), d.now(), d.key) == Ok, "a client logged in just before the wrap");
  d.advanceTo(4294967296ULL - 1);
  CHECK(d.draws == 1, "the last ms before the wrap draws nothing");
  CHECK(run(join(fields(before, "GET", "/api/status", kPass)), d.now(), d.key) == Ok, "still fine at the last ms");
  d.advanceTo(4294967296ULL + 50000);
  CHECK(d.draws == 2, "the wrap draws one new key");
  // That client's nonce is from the old key: stale=true, the browser retries by itself, no password box.
  CHECK(run(join(fields(before, "GET", "/api/status", kPass)), d.now(), d.key) == Stale, "its nonce is stale after the wrap");
  CHECK(run(join(fields(before, "GET", "/api/status", "test-pass-02")), d.now(), d.key) == Bad, "and a wrong password is still Bad");
  std::string retry = nonceAt(d.key, d.now());
  CHECK(run(join(fields(retry, "GET", "/api/status", kPass)), d.now(), d.key) == Ok, "the retry with the 401's new nonce");
  // The new nonce lives its full 5 minutes across no further wrap, and expires on time.
  CHECK(run(join(fields(retry, "GET", "/api/status", kPass)), d.now() + kNonceLifeMs - 1, d.key) == Ok, "fresh nonce, last ms of its life");
  CHECK(run(join(fields(retry, "GET", "/api/status", kPass)), d.now() + kNonceLifeMs, d.key) == Stale, "and then it is stale");
  // A nonce made right after the wrap and used a little later (small stamps) is fine.
  CHECK(d.draws == 2, "still one wrap");
}

static void testCompare() {
  CHECK(ctEqual("abcdef", "abcdef", 6), "equal");
  CHECK(!ctEqual("abcdef", "abcdeg", 6), "last differs");
  CHECK(!ctEqual("abcdef", "bbcdef", 6), "first differs");
  CHECK(ctEqual("abc", "xyz", 0), "zero length");
}

int main() {
  for (size_t i = 0; i < kKeyLen; i++) {
    keyA[i] = (uint8_t)(i * 7 + 1);
    keyB[i] = (uint8_t)(i * 5 + 3);
  }
  testCryptoVectors();
  testHmacComposition();
  testNonce();
  testLogin();
  testHeadersAreBoundToTheRequest();
  testStaleAndExpiry();
  testTwoClients();
  testMalformed();
  testChallenge();
  testCompare();
  testFlashText();
  testWrapWatch();
  testReplayAfterTheClockWraps();
  testNormalLifeAcrossTheWrap();
  printf("digest tests: %d checks, %d failed\n", g_checks, g_failed);
  if (g_failed) return 1;
  printf("digest tests: all passed\n");
  return 0;
}
