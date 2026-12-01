// Deterministic mutation fuzzer for the map file check of the radars
// (src/features/rain/RainMapPack.h): the file is uploaded to the device
// (POST /api/rain/map), so every byte of it is untrusted. RainMap.cpp reads
// ring and point records by the offsets this check lets through.
//
// Built by tests/fuzz/run.sh like fuzz_rain.cpp: -m32 (the ESP8266's word
// size), ASan + UBSan, -fno-sanitize-recover, so the first memory error or
// undefined behaviour aborts the run. Each input sits in a heap block of
// exactly its own length, so a read one byte past it is caught. It replays
// the built-in seed files (all valid), then a fixed number of mutants from a
// seeded PRNG. With -DFUZZ_LIBFUZZER it exposes the same target to
// libFuzzer instead (tests/fuzz/libfuzzer.sh map).
//
// Beyond "no crash", every input checks what RainMap.cpp relies on:
//   - the header check and the whole-file check agree on the header, and a
//     file the whole check accepts passes the header check;
//   - a file the check accepts has exactly the size its header says, at most
//     RAIN_PACK_MAX_POINTS points and RAIN_PACK_MAX_RINGS rings, a box with
//     spans that fit uint16 offsets, and every ring and point inside it:
//     walked again here, independently, with the reads RainMap.cpp does.
#include "RainMapPack.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#ifndef FUZZ_LIBFUZZER
#include <sanitizer/common_interface_defs.h>
#endif

using namespace smalltv;
using Bytes = std::vector<uint8_t>;

namespace {

struct Rng {
  uint64_t s;
  explicit Rng(uint64_t seed) : s(seed * 0x9e3779b97f4a7c15ull + 1) {}
  uint32_t next() {
    s += 0x9e3779b97f4a7c15ull;
    uint64_t z = s;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return uint32_t((z ^ (z >> 31)) >> 16);
  }
  uint32_t below(uint32_t n) { return n ? next() % n : 0; }
  bool chance(uint32_t oneIn) { return below(oneIn) == 0; }
};

unsigned accepted = 0;   // inputs the check accepted: shows mutants get past it
void (*g_onFail)() = nullptr;   // saves the input (the driver below)

void fail(const char* what) {
  fprintf(stderr, "fuzz: map: %s\n", what);
  if (g_onFail) g_onFail();
  abort();
}

// The check, on a copy in a block of exactly the input's length.
void fuzzMap(const uint8_t* data, size_t size) {
  uint8_t* p = static_cast<uint8_t*>(malloc(size ? size : 1));
  if (size) memcpy(p, data, size);
  RainPackInfo head, whole;
  memset(&head, 0, sizeof head);
  memset(&whole, 0, sizeof whole);
  const char* h = rainPackHead(p, size, head);
  const char* w = rainPackCheck(p, size, whole);
  if (!w) {
    accepted++;
    if (h) fail("the whole check accepts what the header check refuses");
    if (memcmp(&head, &whole, sizeof head) != 0) fail("the two checks read different headers");
    if (whole.points > RAIN_PACK_MAX_POINTS || whole.rings > RAIN_PACK_MAX_RINGS) fail("over the limits");
    if (size != RAIN_PACK_HEAD + (size_t)whole.rings * RAIN_PACK_RING + (size_t)whole.points * 4) fail("size");
    if (size > RAIN_PACK_MAX_BYTES) fail("over the byte cap");
    if (!(whole.lat0 < whole.lat1 && whole.lon0 < whole.lon1)) fail("box order");
    if (whole.lat1 - whole.lat0 > 65535 || whole.lon1 - whole.lon0 > 65535) fail("box span");
    // RainMap.cpp's reads: each ring's points, edge by edge, and each point.
    unsigned long sum = 0;
    for (uint16_t r = 0; r < whole.rings; r++) {
      const uint8_t* rg = p + RAIN_PACK_HEAD + (size_t)r * RAIN_PACK_RING;
      const uint16_t first = rainPackU16(rg), count = rainPackU16(rg + 2);
      if (rg[4] > RAIN_PACK_BORDER) fail("kind");
      if (count < (rg[4] == RAIN_PACK_BORDER ? 2 : 3)) fail("ring length");
      for (uint16_t j = 0; j < count; j++) {
        const uint32_t a = (uint32_t)first + j, b = (uint32_t)first + (j + 1) % count;
        if (a >= whole.points || b >= whole.points) fail("ring outside the points");
        const uint8_t* q = p + RAIN_PACK_HEAD + (size_t)whole.rings * RAIN_PACK_RING + (size_t)a * 4;
        sum += rainPackU16(q) + rainPackU16(q + 2);
      }
    }
    for (uint16_t i = 0; i < whole.points; i++) {
      const uint8_t* q = p + RAIN_PACK_HEAD + (size_t)whole.rings * RAIN_PACK_RING + (size_t)i * 4;
      if (rainPackU16(q) > (uint32_t)(whole.lat1 - whole.lat0) || rainPackU16(q + 2) > (uint32_t)(whole.lon1 - whole.lon0))
        fail("point outside the box");
    }
    (void)sum;
  } else if (!h && memcmp(&head, &whole, sizeof head) != 0) {
    fail("the two checks read different headers");
  }
  free(p);
}

}  // namespace

#ifdef FUZZ_LIBFUZZER
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  fuzzMap(data, size);
  return 0;
}
#else

namespace {

void put16(Bytes& b, uint16_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); }
void put32(Bytes& b, uint32_t v) { for (int i = 0; i < 4; i++) b.push_back(uint8_t(v >> (8 * i))); }
void set16(Bytes& b, size_t at, uint16_t v) { if (at + 2 <= b.size()) { b[at] = uint8_t(v); b[at + 1] = uint8_t(v >> 8); } }
void set32(Bytes& b, size_t at, uint32_t v) { for (int i = 0; i < 4; i++) if (at + i < b.size()) b[at + i] = uint8_t(v >> (8 * i)); }

struct Ring { uint8_t kind; std::vector<std::pair<uint16_t, uint16_t> > pts; };

// A valid file: box at (lat0, lon0), spans in 1e-4 degree, the rings' points as offsets.
Bytes pack(int32_t lat0, int32_t lon0, uint16_t sLat, uint16_t sLon, const std::vector<Ring>& rings) {
  Bytes b;
  size_t np = 0;
  for (size_t i = 0; i < rings.size(); i++) np += rings[i].pts.size();
  put32(b, RAIN_PACK_MAGIC);
  put32(b, uint32_t(lat0)); put32(b, uint32_t(lon0)); put32(b, uint32_t(lat0 + sLat)); put32(b, uint32_t(lon0 + sLon));
  put16(b, uint16_t(np)); put16(b, uint16_t(rings.size())); put32(b, 1234);
  uint16_t first = 0;
  for (size_t i = 0; i < rings.size(); i++) {
    put16(b, first); put16(b, uint16_t(rings[i].pts.size())); b.push_back(rings[i].kind); b.push_back(0);
    first = uint16_t(first + rings[i].pts.size());
  }
  for (size_t i = 0; i < rings.size(); i++)
    for (size_t j = 0; j < rings[i].pts.size(); j++) { put16(b, rings[i].pts[j].first); put16(b, rings[i].pts[j].second); }
  return b;
}

Ring square(uint8_t kind, uint16_t cLat, uint16_t cLon, uint16_t h) {
  Ring r;
  r.kind = kind;
  r.pts.push_back(std::make_pair(uint16_t(cLat - h), uint16_t(cLon - h)));
  r.pts.push_back(std::make_pair(uint16_t(cLat - h), uint16_t(cLon + h)));
  r.pts.push_back(std::make_pair(uint16_t(cLat + h), uint16_t(cLon + h)));
  r.pts.push_back(std::make_pair(uint16_t(cLat + h), uint16_t(cLon - h)));
  return r;
}

std::vector<Bytes> seeds() {
  std::vector<Bytes> out;
  // Brest, the docs' example: an island with a lake and a border line.
  Ring border;
  border.kind = RAIN_PACK_BORDER;
  border.pts.push_back(std::make_pair(uint16_t(14000), uint16_t(0)));
  border.pts.push_back(std::make_pair(uint16_t(15000), uint16_t(20000)));
  border.pts.push_back(std::make_pair(uint16_t(14000), uint16_t(40000)));
  std::vector<Ring> a;
  a.push_back(square(RAIN_PACK_LAND, 15000, 20000, 3000));
  a.push_back(square(RAIN_PACK_LAKE, 15500, 20000, 500));
  a.push_back(border);
  out.push_back(pack(468400, -64900, 30000, 40000, a));
  // A box at the limits: full uint16 spans, points on its corners and edges.
  std::vector<Ring> b;
  Ring edge;
  edge.kind = RAIN_PACK_LAND;
  edge.pts.push_back(std::make_pair(uint16_t(0), uint16_t(0)));
  edge.pts.push_back(std::make_pair(uint16_t(0), uint16_t(65535)));
  edge.pts.push_back(std::make_pair(uint16_t(65535), uint16_t(65535)));
  edge.pts.push_back(std::make_pair(uint16_t(65535), uint16_t(0)));
  b.push_back(edge);
  out.push_back(pack(-850000, -1800000, 65535, 65535, b));
  // Many small rings (an archipelago), near the ring limit.
  std::vector<Ring> c;
  for (int i = 0; i < 300; i++) c.push_back(square(i % 2 ? RAIN_PACK_LAKE : RAIN_PACK_LAND, uint16_t(1000 + (i % 20) * 1500), uint16_t(1000 + (i / 20) * 1500), 200));
  out.push_back(pack(100000, 100000, 32000, 32000, c));
  // No rings at all (open sea).
  out.push_back(pack(0, 0, 100, 100, std::vector<Ring>()));
  return out;
}

uint32_t extreme(Rng& rng) {
  static const uint32_t v[] = {0, 1, 2, 3, 0x7F, 0xFF, 0x100, 0x7FFF, 0x8000, 0xFFFF, 0x10000, 8000, 8001, 1500, 1501,
                               65535, 65536, 850000, 850001, 1800000, 1800001, 0x7FFFFFFF, 0x80000000u, 0xFFFFFFFFu};
  return rng.chance(4) ? rng.next() : v[rng.below(sizeof v / sizeof v[0])];
}

// One mutant: header fields, ring records and points written with extreme
// values, the size changed, bytes flipped.
Bytes mutate(const Bytes& base, Rng& rng) {
  Bytes s = base;
  const unsigned n = 1 + rng.below(4);
  for (unsigned k = 0; k < n; k++) {
    const uint16_t rings = s.size() >= 24 ? rainPackU16(&s[22]) : 0;
    switch (rng.below(9)) {
      case 0: set32(s, 4 + 4 * rng.below(4), extreme(rng)); break;          // the box
      case 1: set16(s, 20 + 2 * rng.below(2), uint16_t(extreme(rng))); break;   // points, rings
      case 2:                                                                // a ring record
        if (rings) {
          const size_t at = RAIN_PACK_HEAD + RAIN_PACK_RING * rng.below(rings);
          if (rng.chance(3) && at + 4 < s.size()) s[at + 4] = uint8_t(rng.below(5));
          else set16(s, at + 2 * rng.below(2), uint16_t(extreme(rng)));
        }
        break;
      case 3:                                                                // a point
        if (s.size() > RAIN_PACK_HEAD + 4) set16(s, RAIN_PACK_HEAD + 2 * rng.below(uint32_t((s.size() - RAIN_PACK_HEAD) / 2)), uint16_t(extreme(rng)));
        break;
      case 4: if (!s.empty()) s.resize(rng.below(uint32_t(s.size()))); break;   // truncated
      case 5: { const size_t add = 1 + rng.below(64); for (size_t i = 0; i < add; i++) s.push_back(uint8_t(rng.next())); break; }
      case 6:                                                                // header and size kept in step
        if (s.size() >= RAIN_PACK_HEAD) {
          const uint16_t np = uint16_t(rng.below(RAIN_PACK_MAX_POINTS + 2)), nr = uint16_t(rng.below(RAIN_PACK_MAX_RINGS + 2));
          set16(s, 20, np); set16(s, 22, nr);
          s.resize(RAIN_PACK_HEAD + size_t(nr) * RAIN_PACK_RING + size_t(np) * 4, uint8_t(rng.next()));
        }
        break;
      case 7: if (!s.empty()) s[rng.below(uint32_t(s.size()))] ^= uint8_t(1 << rng.below(8)); break;
      default: if (s.size() >= 4 && rng.chance(8)) set32(s, 0, extreme(rng)); break;   // the magic
    }
  }
  return s;
}

bool readFile(const std::string& path, Bytes& out) {
  std::ifstream f(path.c_str(), std::ios::binary);
  if (!f) return false;
  out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  return true;
}

std::string crashDir = ".";
uint64_t currentIter = 0;
const Bytes* current = nullptr;

void saveCrash() {
  if (!current) return;
  const std::string path = crashDir + "/crash-map-" + std::to_string((unsigned long long)currentIter);
  std::ofstream f(path.c_str(), std::ios::binary);
  f.write(reinterpret_cast<const char*>(current->data()), std::streamsize(current->size()));
  fprintf(stderr, "fuzz: map: input saved to %s\n", path.c_str());
}

void run(const Bytes& input, uint64_t iter) {
  current = &input;
  currentIter = iter;
  fuzzMap(input.data(), input.size());
  current = nullptr;
}

}  // namespace

int main(int argc, char** argv) {
  uint64_t iters = 2000, seed = 1;
  if (const char* env = getenv("FUZZ_ITERS")) iters = strtoull(env, nullptr, 10);
  std::string repro, target;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if (a == "--iters" && i + 1 < argc) iters = strtoull(argv[++i], nullptr, 10);
    else if (a == "--seed" && i + 1 < argc) seed = strtoull(argv[++i], nullptr, 10);
    else if (a == "--repro" && i + 1 < argc) repro = argv[++i];
    else if (a == "--crash-dir" && i + 1 < argc) crashDir = argv[++i];
    else if (a == "--target" && i + 1 < argc) target = argv[++i];
    else if (a == "--root" && i + 1 < argc) ++i;   // accepted like fuzz_rain: the seeds are built in
    else {
      fprintf(stderr, "usage: %s [--iters N] [--seed S] [--repro FILE] [--crash-dir DIR]\n", argv[0]);
      return 2;
    }
  }
  if (!target.empty() && target != "map") return 0;   // run.sh --target <other>: not this binary's
  g_onFail = saveCrash;
  __sanitizer_set_death_callback(saveCrash);
  if (!repro.empty()) {
    Bytes input;
    if (!readFile(repro, input)) { fprintf(stderr, "cannot read %s\n", repro.c_str()); return 2; }
    run(input, 0);
    printf("fuzz: map did not fail on %s\n", repro.c_str());
    return 0;
  }
  const std::vector<Bytes> corpus = seeds();
  uint64_t cases = 0;
  for (size_t i = 0; i < corpus.size(); i++) {
    const unsigned before = accepted;
    run(corpus[i], cases++);
    if (accepted == before) { fprintf(stderr, "fuzz: map: seed %zu refused (every seed is a valid file)\n", i); return 1; }
  }
  Rng rng(seed * 1000 + 77);
  for (uint64_t i = 0; i < iters; ++i) run(mutate(corpus[i % corpus.size()], rng), cases++);
  printf("fuzz: %-8s %zu seeds + %llu mutants ok (%u of %llu cases accepted)\n", "map", corpus.size(),
         (unsigned long long)iters, accepted, (unsigned long long)cases);
  return 0;
}
#endif
