#pragma once
#include "../../WifiReserve.h"   // stdint only, no Arduino header; a path from this file, so every -I of the host tests works
#include "ThemeEngine.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>

namespace smalltv {
constexpr size_t MaxDataBody = 2048;
// The deadline of one data fetch: the whole request (connect, TLS handshake,
// headers) and the read of the reply (BodyReader) together.
//  - DataTimeoutMs, 3,000 ms: every fetch on the ESP8266, and plain HTTP
//    everywhere. On the ESP8266 the fetch blocks the display loop, so the
//    display waits for as long as the deadline allows.
//  - DataTimeoutHttpsTaskMs, 10,000 ms: HTTPS on the ESP32 boards, where the
//    fetch runs in its own task and the display does not wait for it. An
//    ECDHE handshake on the single 120 MHz core of the C2 can take a good
//    part of 3 s by itself (#264), so the old deadline could end the fetch
//    as "failed". 10 s gives the request more than three times the old budget
//    and stays under the 15 s the firmware's other HTTPS clients allow
//    (TLS_HANDSHAKE_TIMEOUT_S). A source is scheduled from the end of its
//    fetch, so a slow fetch moves the next one later and never overlaps it.
// No theme can set it: a per-source timeout would be a manifest key that
// older firmware refuses.
constexpr uint32_t DataTimeoutMs = 3000;
constexpr uint32_t DataTimeoutHttpsTaskMs = 10000;
#if defined(ARDUINO) && !defined(SMALLTV_ESP8266)
constexpr bool DataFetchInTask = true;
#else
constexpr bool DataFetchInTask = false;
#endif
// The deadline of a fetch, for an HTTPS URL or not, with the fetch in a task
// of its own (the ESP32 boards) or not. The host tests model the ESP8266.
constexpr uint32_t dataTimeoutMs(bool https, bool inTask = DataFetchInTask) {
  return https && inTask ? DataTimeoutHttpsTaskMs : DataTimeoutMs;
}

// The most heap the parse of one reply may take (the filter, the document and
// ArduinoJson's strings together, counted by the allocator; see
// extractThemeValues). A reply that needs more fails the whole source, as a
// failed fetch.
//  - ESP8266: 2,048 B. ArduinoJson's first pool is 1,024 B on the device, so
//    this allows one pool and the strings next to it, and no second pool: the
//    real weather replies need 1.4 to 1.8 KB (tests/theme/test_memory.cpp).
//  - ESP32: 8,192 B. The parse runs in the fetch task, with far more heap
//    (a fetch starts only with 26 KB free), so a valid source with 8 fields,
//    96-byte paths and string values (5.4 KB at the most, measured in
//    test_memory.cpp) is read. A field that names a list as long as a reply
//    may be (about 1,000 numbers) still exceeds it.
// The host tests model the ESP8266, so they take its ceiling.
constexpr size_t DataParseBudgetEsp8266 = 2048;
constexpr size_t DataParseBudgetEsp32 = 8192;
#if defined(ARDUINO) && !defined(SMALLTV_ESP8266)
constexpr size_t DataParseBudget = DataParseBudgetEsp32;
#else
constexpr size_t DataParseBudget = DataParseBudgetEsp8266;
#endif

// What a data fetch needs on the ESP8266 before it may start. An allocation
// that fails in `new` (the HTTP client, the parse) restarts the device, so a
// fetch short of heap is refused instead (the source stays as it was and is
// tried again, see fetchWaitMs).
//  - FetchFreeHeap: the Wi-Fi reserve (WifiReserveFreeHeap) plus what one
//    fetch takes from the heap while it runs (FetchMeasuredCost). A fetch that
//    starts at the floor and costs no more than that ends at the reserve and
//    not under it. A reply near the 2,048 B limit costs more (see next).
//  - FetchMeasuredCost: 3,120 B. This is the largest drop of free heap
//    measured during a real fetch on an ESP8266 (SmallTV-Ultra, plain HTTP,
//    the lowest free heap from the core's allocator counter): a weather theme
//    with 36 layers, real replies with headers of 165 to 493 B, 5 fetches.
//    The other measurements: a reply of 2,048 B, the largest the client
//    accepts, 4,392 B. Such a reply that starts right at the floor can go
//    about 1.3 KB (4,392 - 3,120 = 1,272 B) into the reserve while it is
//    read. 550 B in one write 2,736 B; a 404 1,464 B. Not covered: replies
//    with about 2 KB of headers (5,512 B) and replies over the parse budget
//    (4,792 to 5,512 B).
//  - FetchLargestBlock: the largest single block a fetch asks for. The reply
//    is not held (it goes from the socket into a filtered parse), so this is
//    ArduinoJson's first pool, 1,024 B plus 8 of the allocator's. Measured on
//    the host (32-bit): 1,032 B for the real replies and the worst ones;
//    tests/theme/test_memory.cpp ties the constant to that (at most 1,024
//    over, 512 is the slack).
//  - FetchParseHeap: free heap needed once the connection is up, just before
//    the parse. Measured on the host: the peak of the parse (the filter, the
//    document and the values) is 1,792 B for a 6-field weather reply and
//    1,376 B for a 2-field one; a worst-case reply is stopped by
//    DataParseBudget. Tied in test_memory.cpp, at most 1,024 over.
constexpr uint32_t FetchMeasuredCost = 3120;
constexpr uint32_t FetchFreeHeap = WifiReserveFreeHeap + FetchMeasuredCost;   // 8,240 B
constexpr uint32_t FetchLargestBlock = 1536;
constexpr uint32_t FetchParseHeap = 2048;
// What the fill of a "location" URL holds for a moment, above the request: the filled URL, at most
// MaxDataUrl bytes and its end 0 (a second copy of the URL, while the template is still there), and
// what the allocator keeps with a block (16 bytes on the ESP8266). The gate is asked for it before the
// fill (themeFetchRoom), so the fill stays inside what the gate checks. Measured in test_mode_flow.cpp.
constexpr uint32_t UrlFillRoom = MaxDataUrl + 1 + 16;

// A reply as the parse takes it: bytes in the order they arrive, read from the
// network only as the parser asks, so no copy of the reply is ever held.
// Stream supplies a monotonic clock and nonblocking socket reads. The total
// elapsed time is limited, slow trickles included; a socket's idle timeout is
// insufficient.
// `length` is the declared Content-Length, or -1 when the reply has none
// (chunked, or no length at all: "read until the connection closes" instead
// of "read until N bytes"). The fetch asks for HTTP/1.0, so a server does not
// send chunks. (getStream() does not de-chunk: a chunked reply would reach
// the parse with its chunk sizes in it.) Either way the reply is capped at
// MaxDataBody: a longer one fails.
template <class Stream>
class BodyReader : public DataReply {
 public:
  BodyReader(Stream& stream, int length, uint32_t timeoutMs = DataTimeoutMs)
      : stream_(stream), length_(length), timeout_(timeoutMs), started_(stream.now()) {}
  int read() override {
    char c;
    return readBytes(&c, 1) ? static_cast<unsigned char>(c) : -1;
  }
  size_t readBytes(char* dest, size_t count) override {
    if (at_ == have_ && !fill()) return 0;
    const size_t n = std::min(count, have_ - at_);
    memcpy(dest, buffer_ + at_, n);
    at_ += n;
    return n;
  }
  // The peer closed before the declared Content-Length was reached.
  bool shortRead() const { return ended_ && length_ > 0 && taken_ < static_cast<size_t>(length_); }
  // The document is complete: the rest of the reply is read and dropped, so a
  // reply that goes on past the cap, stops short of its declared length, or
  // never ends still fails. True when the reply was whole.
  bool finish() {
    do at_ = have_; while (fill());
    return !failed_ && (length_ < 0 || taken_ == static_cast<size_t>(length_));
  }
 private:
  // Waits for at least one more byte. False at the end of the reply, or when
  // the fetch must stop (deadline, cancel, past the cap); `failed_` tells which.
  bool fill() {
    at_ = have_ = 0;
    for (;;) {
      if (failed_ || ended_) return false;
      if (stream_.cancelled() || uint32_t(stream_.now() - started_) >= timeout_) {
        failed_ = true;
        return false;
      }
      if (length_ > 0 && taken_ == static_cast<size_t>(length_)) {
        ended_ = true;
        return false;
      }
      const int available = stream_.available();
      if (available > 0) {
        const size_t limit = length_ > 0 ? static_cast<size_t>(length_) : MaxDataBody;
        if (taken_ == limit) {
          failed_ = true;
          return false;
        }
        const size_t count = std::min(sizeof(buffer_), std::min(static_cast<size_t>(available), limit - taken_));
        const int got = stream_.read(buffer_, count);
        if (got > 0) {
          taken_ += got;
          have_ = static_cast<size_t>(got);
          return true;
        }
      } else if (!stream_.connected()) {
        // On the ESP8266, available() lets the network stack run when it finds
        // nothing and still returns 0, even if the rest of the reply arrived
        // with the server's close meanwhile. Those bytes are waiting: read them.
        if (stream_.available() > 0) continue;
        ended_ = true;
        return false;
      }
      stream_.idle();
    }
  }
  Stream& stream_;
  const int length_;
  const uint32_t timeout_;
  const uint32_t started_;
  uint8_t buffer_[32];
  size_t at_ = 0, have_ = 0, taken_ = 0;
  bool failed_ = false, ended_ = false;
};

// Reads one reply and appends the source's values (extractThemeValues): false,
// with `values` unchanged, for anything but a whole, valid reply. `timeoutMs`
// is the fetch's deadline (dataTimeoutMs), counted from the start of the read.
template <class Stream>
bool readDataValues(Stream& stream, int length, const ThemeDataSource& source, std::vector<ThemeValue>& values,
                    size_t budget = DataParseBudget, uint32_t timeoutMs = DataTimeoutMs, bool* shortRead = nullptr) {
  if (shortRead) *shortRead = false;
  if (length == 0 || length < -1 || length > static_cast<int>(MaxDataBody)) return false;
  BodyReader<Stream> reader(stream, length, timeoutMs);
  const size_t before = values.size();
  if (extractThemeValues(reader, source, values, budget) && reader.finish()) return true;
  if (shortRead) *shortRead = reader.shortRead();
  values.erase(values.begin() + before, values.end());
  return false;
}

// How the theme data fetches ended since boot: how many were refused for lack
// of memory, and how the last one ended. 4 bytes of RAM. `outcome` is
// 0 ok, 1 refused, 2 failed, 3 no location (a "location" source, and the device
// has none set), 4 no consent (a "location" source of a theme the user has not
// allowed to send the location); anything else is ignored.
struct FetchStats {
  uint16_t refused = 0;
  uint8_t last = 0;   // 0 none yet, else outcome + 1
  void note(int outcome) {
    if (outcome < 0 || outcome > 4) return;
    if (outcome == 1 && refused < 65535) ++refused;
    last = uint8_t(outcome + 1);
  }
  bool any() const { return last != 0; }
};

// ---- the device location in a data URL --------------------------------------
// A source with `"location": true` has {lat} and {lon} in its URL. Each fetch
// fills them in with the device location (Settings clock.lat / clock.lon), 2
// decimals (about 1 km: a weather source needs no more, and the location is
// personal data on a link that is often plain http), so one theme works
// anywhere. The saved setting is not rounded: only the text of the URL is. 0,0
// is "not set" (as for the sun and the radars): no request is made with it.
enum class UrlFill : uint8_t {
  Ok,
  NoLocation,        // the device has no location
  TooLong,           // the filled URL would be over MaxDataUrl bytes
  BadPlaceholder,    // a {...} span that is not {lat} or {lon}, or a lone }
  NoRoom,            // not made by fillLocationUrl: the heap gate had no room for the fill (ThemeMode)
};
// `v` with 2 decimals into `out` (7 bytes, no NUL): "-90.00". Integer
// arithmetic, half away from zero, so a host and a chip print the same text and
// no float formatting code is linked. Returns the length. A value that rounds
// to zero has no sign.
inline size_t locationText(float v, char* out) {
  if (!(v > -999.0f)) v = -999.0f;   // never true for a stored location; also catches NaN
  if (v > 999.0f) v = 999.0f;
  const int32_t scaled = static_cast<int32_t>(v * 100.0f + (v < 0 ? -0.5f : 0.5f));
  const uint32_t u = scaled < 0 ? uint32_t(-scaled) : uint32_t(scaled);
  const uint32_t whole = u / 100, frac = u % 100;
  size_t n = 0;
  if (scaled < 0) out[n++] = '-';
  if (whole >= 100) out[n++] = char('0' + whole / 100);
  if (whole >= 10) out[n++] = char('0' + whole / 10 % 10);
  out[n++] = char('0' + whole % 10);
  out[n++] = '.';
  out[n++] = char('0' + frac / 10);
  out[n++] = char('0' + frac % 10);
  return n;
}
// The device has a location unless both coordinates are 0 ("not set"); one 0 is a place (the equator,
// the prime meridian). The mode asks this before it makes a request, with no copy of the source.
inline bool hasLocation(float lat, float lon) { return !(lat == 0.0f && lon == 0.0f); }
// Replaces every {lat} and {lon} in `url`. On anything but Ok `url` is left as
// it was.
inline UrlFill fillLocationUrl(std::string& url, float lat, float lon) {
  size_t lats, lons;
  if (!urlPlaceholders(url, lats, lons)) return UrlFill::BadPlaceholder;
  if (!hasLocation(lat, lon)) return UrlFill::NoLocation;
  char latText[LocationTextBytes], lonText[LocationTextBytes];
  const size_t latLen = locationText(lat, latText), lonLen = locationText(lon, lonText);
  if (url.size() - 5 * (lats + lons) + latLen * lats + lonLen * lons > MaxDataUrl) return UrlFill::TooLong;
  std::string out;
  out.reserve(url.size() + (LocationLatBytes - 5) * lats + (LocationLonBytes - 5) * lons);
  for (size_t i = 0; i < url.size(); ++i) {
    if (url[i] != '{') out += url[i];
    else {
      if (url[i + 1] == 'l' && url[i + 2] == 'a') out.append(latText, latLen);
      else out.append(lonText, lonLen);
      i += 4;
    }
  }
  url.swap(out);
  return UrlFill::Ok;
}

// One in-flight (or just-completed) fetch, shared between the display loop
// and whatever actually performs the request -- a FreeRTOS task on ESP32, or
// a direct synchronous call on ESP8266 (see startThemeDataFetch in
// ThemeDataClient.cpp for both). `cancelled_`/`finished_` are the only fields
// either side may touch after construction, so they are atomic; `source`,
// `index`, and `values` are written once by their respective owner and never
// contended. `finish()`'s release / `finished()`'s acquire pairing is what
// makes `values` (written just before finish()) visible to the reader once
// finished() observes true.
struct DataFetch {
  ThemeDataSource source;
  size_t index;
  std::vector<ThemeValue> values;
  bool success = false;
  DataFetch(const ThemeDataSource& s, size_t i) : source(s), index(i) {}
  void cancel() { cancelled_.store(true); }
  bool cancelled() const { return cancelled_.load(); }
  void finish(bool ok) {
    success = ok;
    finished_.store(true, std::memory_order_release);
  }
  bool finished() const { return finished_.load(std::memory_order_acquire); }
 private:
  std::atomic<bool> cancelled_{false}, finished_{false};
};

// A source that declares a field called "age" of its own keeps it: no "<source>.age" age value is
// made for that source (DataAges::publish), and none is counted for it (fetchedValueSlots).
inline bool declaresAge(const ThemeDataSource& source) {
  for (const auto& field : source.fields)
    if (field.id == "age") return true;
  return false;
}

// How old each source's data is, for the "<source>.age" value a spec 2 theme
// can read (docs/features/themes.md): whole minutes since the source's last
// successful fetch. Unknown until the first success, and then no value is
// published, so a binding keeps its static value, text shows "--" and a
// `show` rule with "missing": true holds. A failed fetch (no connection, a
// bad status, a cut-off or unreadable reply) changes nothing, so the age keeps
// growing from the last success.
// It counts the millis() ticks it is given and needs no wall clock, so it
// works before NTP. tick() must be called more often than millis() wraps
// (49.7 days); it adds the difference to the last call, which survives the
// wrap. The age stops at 71582 minutes (about 49.7 days).
class DataAges {
 public:
  // Starts over for a theme with `count` sources: every age is unknown.
  // `enabled` is false for a spec 1 theme: it has no "<source>.age" values, so
  // no age is ever known for it and publish() has nothing to publish.
  void reset(size_t count, bool enabled = true) {
    ageMs_.assign(enabled ? count : 0, Unknown);
    published_.assign(count, Unpublished);   // the first publish() looks at every source
    started_ = false;
  }
  // Moves every known age on to `now`. The first call after reset() only sets
  // the time base.
  void tick(uint32_t now) {
    const uint32_t delta = started_ ? uint32_t(now - last_) : 0;
    started_ = true;
    last_ = now;
    for (auto& age : ageMs_)
      if (age != Unknown) age = delta >= MaxAge - age ? MaxAge : age + delta;
  }
  // A fetch of source `index` ended. Only a success sets its age to 0.
  void result(size_t index, bool success) {
    if (success && index < ageMs_.size()) ageMs_[index] = 0;
  }
  // Whole minutes, or -1 while unknown.
  int minutes(size_t index) const {
    return index < ageMs_.size() && ageMs_[index] != Unknown ? int(ageMs_[index] / 60000) : -1;
  }
  // Brings the "<source>.age" entries of `values` up to date and tells whether
  // anything changed. A source that declares a field called "age" of its own
  // keeps it: nothing is added for that source.
  bool publish(const std::vector<ThemeDataSource>& sources, std::vector<ThemeValue>& values) {
    // Runs on every frame, and a minute changes once a minute. So remember
    // which whole-minute value each source was last published with, and build
    // a key or a number text (a heap allocation each) only for a source whose
    // value moved. A source's own "age" field is skipped by the same rule.
    if (published_.size() < sources.size()) published_.resize(sources.size(), Unpublished);
    bool changed = false;
    for (size_t i = 0; i < sources.size(); ++i) {
      if (minutes(i) == published_[i]) continue;
      published_[i] = minutes(i);
      if (declaresAge(sources[i])) continue;
      const std::string key = sources[i].id + ".age";
      auto it = std::find_if(values.begin(), values.end(), [&](const ThemeValue& v) { return v.key == key; });
      const int age = minutes(i);
      if (age < 0) {
        if (it != values.end()) {
          values.erase(it);
          changed = true;
        }
        continue;
      }
      const std::string text = std::to_string(age);
      if (it == values.end()) {
        values.push_back({key, text});
        changed = true;
      } else if (it->value != text) {
        it->value = text;
        changed = true;
      }
    }
    return changed;
  }
 private:
  // An enum, so neither value is ever stored in or read from memory (C++11
  // would need a definition for a static constexpr member that is odr-used).
  enum : uint32_t { Unknown = 0xffffffffu, MaxAge = 0xfffffffeu };
  // What publish() last did for each source: its whole-minute value (-1 for
  // unknown, which is "no value"), or Unpublished before it looked at all.
  enum : int { Unpublished = -2 };
  std::vector<uint32_t> ageMs_;
  std::vector<int> published_;
  uint32_t last_ = 0;
  bool started_ = false;
};

// How many values the fetches of a theme hold at most, in the engine's one list: the fields of every
// source, and `ages` (a spec 2 theme) one "<source>.age" more for each source that does not declare
// a field called "age". ThemeMode reserves that many slots when the first values of a load arrive,
// so the list is one block of the size it needs and not the power of two push_back stops at.
inline size_t fetchedValueSlots(const std::vector<ThemeDataSource>& sources, bool ages) {
  size_t slots = 0;
  for (const auto& source : sources) slots += source.fields.size() + (ages && !declaresAge(source) ? 1 : 0);
  return slots;
}

// Takes in one finished fetch: tells `ages` how it ended and, on a success,
// merges its values into `all` by key rather than replacing the set, so a
// source's fields persist across refreshes of the *other* sources and a slow
// source does not blank fields a fast one already delivered. A failed fetch
// leaves the values and the age alone. Returns true after any success, even
// when no text differs from what `all` held (the memory watch looks at that).
// `differs`, when given, is set to whether a text is new or changed: a new key,
// or a known key with another text. The caller tells the engine only then.
inline bool collectFetch(DataFetch& result, DataAges& ages, std::vector<ThemeValue>& all, bool* differs = nullptr) {
  if (differs) *differs = false;
  ages.result(result.index, result.success);
  if (!result.success) return false;
  for (auto& value : result.values) {
    auto existing = std::find_if(all.begin(), all.end(), [&](const ThemeValue& old) { return old.key == value.key; });
    if (existing == all.end()) {
      all.push_back(std::move(value));
      if (differs) *differs = true;
    } else if (existing->value != value.value) {
      existing->value = std::move(value.value);
      if (differs) *differs = true;
    }
  }
  return true;
}

// When a source is fetched again. Each source keeps one byte, `tries`:
// 0 = never started; otherwise 1 + the number of fetches in a row that
// failed (it stops at 255, so 254 failures count and then no more). One byte
// holds both facts, so it replaces the old one-bit "scheduled" flag and adds
// no allocation.
//
// After a failure the wait is 1, 2, 4 and 8 minutes, then the source's own
// interval, and it stays there until a fetch works. A success goes straight
// back to the interval and clears the count. A wait is never longer than the
// interval, so a theme with a short interval fetches no less often than
// before. At most 4 retries come sooner than the interval: a failed fetch
// blocks the loop for up to 3 s on the ESP8266.
constexpr uint32_t RetryFirstWaitMs = 60000;
constexpr uint8_t RetryShortWaits = 4;

// A source is due when it was never started, or when `nowMs` has reached
// `nextMs`. The test is the signed difference, so it survives the wrap of
// millis(); waits are at most a day (the interval is 86,400 s at most), far
// under the 24.8 days that the signed test can tell apart.
inline bool fetchDue(uint8_t tries, uint32_t nextMs, uint32_t nowMs) {
  return tries == 0 || static_cast<int32_t>(nowMs - nextMs) >= 0;
}
// A fetch of the source starts: it is scheduled from now on. The count of
// failures stays.
inline void fetchStarted(uint8_t& tries) {
  if (tries == 0) tries = 1;
}
// A due source is skipped: no request is made (a "location" source whose theme the user has not
// allowed to send the location, or a device with no location). Nothing failed, so there is nothing to
// back off from: the count of failures stays where it was (a real failure's 1, 2, 4 and 8 minute steps
// go on from there), and the source is looked at again after SkipRecheckMs. So the request goes out
// within seconds of the user's tick or of the location, not after the source's interval. The source
// counts as started (never "never started" again). Returns the wait in milliseconds.
constexpr uint32_t SkipRecheckMs = 5000;
inline uint32_t fetchSkipped(uint8_t& tries) {
  fetchStarted(tries);
  return SkipRecheckMs;
}
// Failures in a row so far.
inline uint8_t fetchFailures(uint8_t tries) { return tries == 0 ? 0 : tries - 1; }
// A cancelled request uses the same retry schedule as a failed one.
inline uint32_t fetchRetryMs(uint32_t intervalS, uint8_t& tries) {
  const uint32_t intervalMs = intervalS * 1000u;
  if (tries == 0) tries = 1;
  if (tries < 255) ++tries;
  const uint8_t failures = fetchFailures(tries);
  if (failures > RetryShortWaits) return intervalMs;
  const uint32_t retryMs = RetryFirstWaitMs << (failures - 1);
  return retryMs < intervalMs ? retryMs : intervalMs;
}

// A fetch of the source ended: updates the count and returns the wait until the
// next one, in milliseconds. `intervalS` is the source's interval in seconds
// (the theme parser allows 10 to 86,400, so the product cannot overflow).
inline uint32_t fetchWaitMs(uint32_t intervalS, bool success, uint8_t& tries) {
  if (!success) return fetchRetryMs(intervalS, tries);
  tries = 1;
  return intervalS * 1000u;
}

// The worker owns a shared reference, so changing/unloading a theme never frees
// its request underneath it. Only the display loop consumes completed values.
class DataRequests {
 public:
  ~DataRequests() { cancel(); }
  bool busy() const { return bool(pending_); }
  // Refuses a second request while one is already pending -- callers must
  // check busy() first; this only guards against a caller that does not.
  std::shared_ptr<DataFetch> start(const ThemeDataSource& source, size_t index) {
    if (pending_) return {};
    pending_ = std::make_shared<DataFetch>(source, index);
    return pending_;
  }
  void cancel() { if (pending_) pending_->cancel(); }
  // Returns the finished result once, or nothing if still pending or if it
  // was cancelled (a cancelled fetch's values are stale by definition, e.g.
  // from a theme that has since been switched away from).
  std::shared_ptr<DataFetch> take() {
    if (!pending_ || !pending_->finished()) return {};
    auto result = std::move(pending_);
    return result->cancelled() ? std::shared_ptr<DataFetch>{} : result;
  }
 private:
  std::shared_ptr<DataFetch> pending_;
};
}
