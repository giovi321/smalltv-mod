#pragma once
#include "BlockList.h"
#include "ThemeConsent.h"
#include "ThemePackage.h"
#include "ThemeText.h"
#include <ArduinoJson.h>
#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <new>
#include <utility>
#include "../../JsonStream.h"   // Sink, PieceWriter and the PSTR() shim

namespace smalltv {
// One row of GET /api/themes: metadata for an installed package regardless
// of whether it loads successfully -- an invalid package still gets an `id`,
// `bytes`, and `error` so the web UI can list and offer to remove it.
struct InstalledTheme {
  std::string id, name, author, version, error;
  uint32_t bytes = 0;
  bool valid = false;
  // The package could not be read for lack of memory, so `valid` says nothing
  // about it (UP26).
  bool unchecked = false;
  // The hosts the theme sends the device location to (locationHosts(), joined by `,`), "" if it has
  // no "location" source; and whether the user has allowed it (the switch is kept in the index line,
  // a package that has just been read never has it on).
  std::string hosts;
  bool consent = false;
};
// ArduinoJson names a failed allocation "NoMemory"; the loader puts its text
// in the error ("theme.json: NoMemory at byte N"). Any other text is a
// finding about the package itself.
inline bool isMemoryError(const std::string& error) { return error.find("NoMemory") != std::string::npos; }
// Identity always comes from the installed filename, even when the manifest is
// unreadable or has a conflicting ID. Such packages remain visible/removable.
inline InstalledTheme inspectInstalledTheme(Source& source, const std::string& id) {
  InstalledTheme entry;
  entry.id = entry.name = id;
  entry.bytes = source.size();
  if (!validId(id)) {
    assignFlash(entry.error, PSTR("Invalid installed filename"));
    return entry;
  }
  Package package(source);
  ThemeSummary theme;
  if (!package.validate(theme, entry.error)) {
    entry.unchecked = isMemoryError(entry.error);
    return entry;
  }
  if (theme.id != id) {
    assignFlash(entry.error, PSTR("Theme ID does not match installed filename"));
    return entry;
  }
  entry.valid = true;
  entry.name = theme.name;
  entry.author = theme.author;
  entry.version = theme.version;
  entry.hosts = theme.hosts;
  return entry;
}
// What POST /api/themes/select does with an installed package. Ok: it passes
// Package::validate(), which gives the verdict the load in the loop will give
// (the loop can still run out of memory: ThemeMode refuses such a theme), and
// its ID is the file name. MemoryError: the check ran out of memory, so nothing
// is known about the package (503). LoadError: the check found the package
// invalid; `error` is its text (400). IdMismatch: it passes, but its ID is not
// the file name; `error` is empty then (400, with a text of its own).
enum class SelectVerdict { Ok, MemoryError, LoadError, IdMismatch };
// Keep the summary in the route frame so it shares stack space with the reply.
__attribute__((always_inline)) inline SelectVerdict selectVerdict(Source& source, const char* id, std::string& error) {
  Package package(source);
  ThemeSummary theme;
  if (!package.validate(theme, error)) return isMemoryError(error) ? SelectVerdict::MemoryError : SelectVerdict::LoadError;
  return theme.id == id ? SelectVerdict::Ok : SelectVerdict::IdMismatch;
}
// What POST /api/themes/delete does with a package that is selected and on
// screen. Keep: answer 409. Remove: clear the stored id and delete the file.
// CouldNotCheck: the package could not be read for lack of memory, so nobody
// knows whether it is valid; it stays.
enum class DeleteVerdict { Keep, Remove, CouldNotCheck };
// The theme that runs is kept without a look at the package: it loaded, and
// reading it again next to its own copy is what ran out of memory (UP26).
// Otherwise the package is read: one that loads is kept, one that fails for
// lack of memory could not be checked, and only one that is found invalid is
// removable.
inline DeleteVerdict deleteVerdict(bool running, Source& source, const std::string& id) {
  if (running) return DeleteVerdict::Keep;
  // Delete needs only the verdict. Building a full listing entry here
  // keeps six strings on the stack throughout package validation.
  std::string error;
  const auto verdict = selectVerdict(source, id.c_str(), error);
  if (verdict == SelectVerdict::Ok) return DeleteVerdict::Keep;
  return verdict == SelectVerdict::MemoryError ? DeleteVerdict::CouldNotCheck : DeleteVerdict::Remove;
}
// Every install already runs the full validator, so it also records the
// listing fields in one index file for all installed themes; GET /api/themes
// then reads that instead of loading each package again next to the running
// theme (issue #30). One file, not one per theme: on the ESP8266 every file
// takes at least one 8 KB block of storage. An entry is trusted only for a
// package of exactly the size it records, for the same MetaRevision, and with
// the list of hosts ("loc", which only a firmware that knows the device
// location writes). Bump MetaRevision whenever Package::load() (and so
// Package::validate(), which answers as load() does:
// tests/theme/test_validate_parity.cpp) starts rejecting something it used to
// accept, so packages checked by an older firmware are validated again instead
// of keeping their old result.
constexpr int MetaRevision = 1;
// The longest line the limits below allow is about 600 bytes (a name made of
// quotes doubles in JSON); a longer one is skipped unread.
constexpr size_t MaxIndexLine = 768;
// 16 themes (MaxThemes in ThemeWeb.cpp) of the longest lines. A larger
// index was not written by this firmware; it is not read at all.
constexpr size_t MaxIndexBytes = 16 * MaxIndexLine;
// One entry: a JSON object on a line of its own.
inline std::string themeIndexLine(const InstalledTheme& entry) {
  JsonDocument doc;
  doc["revision"] = MetaRevision;
  doc["id"] = entry.id;
  doc["bytes"] = entry.bytes;
  doc["name"] = entry.name;
  doc["author"] = entry.author;
  doc["version"] = entry.version;
  // The hosts the theme sends the device location to, on every line: an empty list for a theme that sends
  // nothing. The list is what tells this line from one that 3.18.0 or older wrote again (they write the same
  // revision and no list, every time they install or delete a theme) and from one of 3.19.0, which writes no
  // list for a theme without hosts: the reader does not trust a line without the list (see fill()). The switch is written only with hosts to show (the user switched on what was listed).
  JsonArray loc = doc["loc"].to<JsonArray>();
  if (!entry.hosts.empty()) {
    for (size_t at = 0; at <= entry.hosts.size();) {
      size_t end = entry.hosts.find(',', at);
      if (end == std::string::npos) end = entry.hosts.size();
      loc.add(entry.hosts.substr(at, end - at));
      at = end + 1;
    }
    if (entry.consent) doc["ok"] = true;
  }
  std::string json;
  serializeJson(doc, json);
  json += '\n';
  return json;
}
enum class IndexEntry { Usable, Unusable, End };
// Reads the index one line at a time through a 32-byte buffer: the listing
// runs with little loop stack and heap left, so the file is never held whole.
class ThemeIndexReader {
 public:
  explicit ThemeIndexReader(Source& index)
      : source_(index), size_(index.size() > MaxIndexBytes ? 0 : index.size()) {}
  // The next entry. A line that is not a well-formed entry -- wrong revision,
  // an invalid id, a missing or oversized field, malformed JSON, longer than
  // MaxIndexLine -- is Unusable and skipped; the lines after it still count.
  // Each line ends with a pause for the device (CONTRIBUTING: a loop over
  // input-sized data yields).
  IndexEntry next(InstalledTheme& entry) {
    // Free the last entry's strings before the next line is parsed.
    // Assigning empty strings would keep their buffers, and swapping with a
    // whole empty entry took 128 B of loop stack on the list path.
    for (std::string* s : {&entry.id, &entry.name, &entry.author, &entry.version, &entry.error}) std::string().swap(*s);
    entry.bytes = 0;
    entry.valid = false;
    entry.consent = false;
    std::string().swap(entry.hosts);
    int c;
    while ((c = peek()) == '\n' || c == '\r' || c == ' ') take();
    if (c < 0) return IndexEntry::End;
    bool usable;
    {
      JsonDocument doc;
      Line line(*this);
      usable = !deserializeJson(doc, line) && lineEnds() && fill(doc.as<JsonObjectConst>(), entry);
    }
    while ((c = take()) >= 0 && c != '\n') {}
    source_.pause();
    return usable ? IndexEntry::Usable : IndexEntry::Unusable;
  }
 private:
  // What deserializeJson() reads: one line, cut off after MaxIndexLine bytes,
  // or inside a string longer than any field can be (96 bytes once
  // unescaped): ArduinoJson grows a string's buffer as it reads, and an
  // over-long one took a 1 KB block. It stops at the end of the object, so
  // the rest of the line stays unread.
  struct Line {
    explicit Line(ThemeIndexReader& reader) : index(reader) {}
    ThemeIndexReader& index;
    size_t used = 0, length = 0;
    bool inString = false, escaped = false;
    int read() {
      if (used++ >= MaxIndexLine) return -1;
      int c = index.take();
      if (escaped) {
        escaped = false;
        ++length;
      } else if (inString && c == '\\') {
        escaped = true;
      } else if (c == '"') {
        inString = !inString;
        length = 0;
      } else if (inString) {
        ++length;
      }
      return inString && length > 96 ? -1 : c;
    }
    size_t readBytes(char* out, size_t count) {
      size_t n = 0;
      for (int c; n < count && (c = read()) >= 0;) out[n++] = char(c);
      return n;
    }
  };
  int peek() {
    if (next_ == length_) {
      uint32_t count = std::min<uint32_t>(sizeof(buffer_), size_ - offset_);
      if (!count || !source_.read(offset_, buffer_, count)) return -1;
      offset_ += count;
      length_ = count;
      next_ = 0;
    }
    return static_cast<unsigned char>(buffer_[next_]);
  }
  int take() {
    int c = peek();
    if (c >= 0) ++next_;
    return c;
  }
  // Only spaces may follow the object on its line.
  bool lineEnds() {
    int c;
    while ((c = peek()) == ' ' || c == '\r') take();
    return c < 0 || c == '\n';
  }
  // Line keeps every string to 96 bytes, the limit for a name and an author.
  // `entry` comes in empty (next() cleared it).
  static bool fill(JsonObjectConst root, InstalledTheme& entry) {
    const char* id = root["id"];
    const char* name = root["name"];
    const char* author = root["author"];
    const char* version = root["version"];
    if (!root["revision"].is<int>() || root["revision"].as<int>() != MetaRevision || !root["bytes"].is<uint32_t>() ||
        !id || !validId(id) || !name || !author || !version || strlen(version) > 32) return false;
    entry.id = id;
    entry.name = name;
    entry.author = author;
    entry.version = version;
    entry.bytes = root["bytes"].as<uint32_t>();
    // The hosts the theme sends the location to: a list of at most MaxDataSources names of at most
    // MaxLocationHost bytes, none empty and none with a comma (a validated theme has such hosts);
    // anything else makes the line unusable, so the package is read again. A line without the list was
    // written by 3.18.0 or older, or by 3.19.0 for a theme without hosts, with the same revision. 3.18.0 and
    // older refuse a theme with a location source, so nobody installs one there; but a theme installed with
    // 3.19.0 loses its hosts when an older firmware runs later and installs or deletes any theme (it writes
    // every line again, without them). The line alone cannot tell the two cases apart, so it is unusable
    // too: the package is read once and the line is written with its hosts. (Not a new MetaRevision: that
    // would drop the switch of every line 3.19.0 wrote already, and share a counter with whatever else bumps
    // it.) An empty list is a theme with no hosts.
    JsonVariantConst loc = root["loc"];
    if (!loc.is<JsonArrayConst>()) return false;
    size_t count = 0;
    for (JsonVariantConst host : loc.as<JsonArrayConst>()) {
      const char* name = host.as<const char*>();
      if (!name || !*name || strlen(name) > MaxLocationHost || strchr(name, ',') || ++count > MaxDataSources) return false;
      if (!entry.hosts.empty()) entry.hosts += ',';
      entry.hosts += name;
    }
    entry.consent = !entry.hosts.empty() && root["ok"].is<bool>() && root["ok"].as<bool>();
    entry.valid = true;
    return true;
  }
  Source& source_;
  uint32_t size_, offset_ = 0;
  uint8_t length_ = 0, next_ = 0;
  char buffer_[32];
};
// One package of GET /api/themes while the list is put together. Its five
// text fields are packed into one string, each ended by a 0 byte: 32 bytes
// and one short string per package. 3.2.0 held the list in one JSON
// document, about 3.2 KB with 16 themes, and with the reply built next to it
// the ESP8266 ran out of heap after a row of installs (issue #63).
class ListedTheme {
 public:
  uint32_t bytes = 0;
  bool valid = false;
  // The user has allowed the theme to send the device location (the reply says so only for a
  // theme with hosts).
  bool consent = false;
  // A field ends at its first 0 byte. The fields may be this package's own:
  // the new text is put together before the old one goes. The hosts stay as they are.
  void set(const char* id, const char* name, const char* author, const char* version, const char* error) {
    pack(id, name, author, version, error, hosts());
  }
  // The hosts (comma separated, "" for none) go into a sixth field; the others stay.
  void setHosts(const char* hosts) { pack(id(), name(), author(), version(), error(), hosts); }
  const char* id() const { return field(0); }
  const char* name() const { return field(1); }
  const char* author() const { return field(2); }
  const char* version() const { return field(3); }
  const char* error() const { return field(4); }
  const char* hosts() const { return field(5); }
 private:
  void pack(const char* id, const char* name, const char* author, const char* version, const char* error, const char* hosts) {
    std::string text;
    // `error` may be in flash (PSTR); the _P functions read every field.
    text.reserve(strlen(id) + strlen(name) + strlen(author) + strlen(version) + strlen_P(error) + strlen(hosts) + 6);
    for (const char* field : {id, name, author, version, error, hosts}) {
      appendFlash(text, field);
      text += '\0';
    }
    text_.swap(text);
  }
  const char* field(int n) const {
    const char* p = text_.c_str();
    if (text_.empty()) return p;
    while (n--) p += strlen(p) + 1;
    return p;
  }
  std::string text_;
};
// What POST /api/themes/location does with an installed package when the user allows the location. Ok: the
// package passes Package::validate(), its ID is the file name, it sends the location to hosts, and they are the ones the
// page showed (`found` then holds what its index line needs). MemoryError: the check ran out of memory (503). Invalid: the
// package fails the check, or its ID is not the file name (400). NoLocation: it has no "location" source, so
// there is nothing to switch on (400). HostsChanged: it has other hosts than the page showed (409).
enum class GrantVerdict { Ok, MemoryError, Invalid, NoLocation, HostsChanged };
// The package is read as inspectInstalledTheme() reads it (Package::validate(), the verdict of Package::load() without
// keeping the layers of the theme, so a package that is listed as invalid is not granted, and the heap it needs is the
// select's), and the hosts compared are those of the package as it is now: never the index's, which can say other hosts
// than a file of the same size (tests/theme/test_location_route.cpp). Not inspectInstalledTheme() itself: its entry (about
// 150 B) next to the reader and the summary in a frame of their own made the grant the deepest route on the ESP8266's
// 4 KB loop stack (560 B left on the first device run, tests/theme/check_grant_stack.sh). The summary (the spec, the
// identity and the hosts, a few dozen bytes) is taken from the heap instead, with the nothrow new (the core has no
// exceptions: a plain new that fails restarts the device), and a refusal is a MemoryError like any other; what the
// index line needs is kept in `found`, 32 B on the caller's stack. An ID that is no ID is no package's ID, so it is
// Invalid here as it is there.
inline GrantVerdict grantVerdict(Source& source, const char* id, const char* shown, ListedTheme& found) {
  Package package(source);
  std::unique_ptr<ThemeSummary> summary(new (std::nothrow) ThemeSummary);
  if (!summary) return GrantVerdict::MemoryError;
  std::string error;
  if (!package.validate(*summary, error)) return isMemoryError(error) ? GrantVerdict::MemoryError : GrantVerdict::Invalid;
  if (summary->id != id) return GrantVerdict::Invalid;
  if (summary->hosts.empty()) return GrantVerdict::NoLocation;
  if (summary->hosts != shown) return GrantVerdict::HostsChanged;
  found.set(id, summary->name.c_str(), summary->author.c_str(), summary->version.c_str(), "");
  found.setHosts(summary->hosts.c_str());
  found.bytes = source.size();
  found.valid = true;
  return GrantVerdict::Ok;
}
// What the list's check of a package keeps while the package is read: the summary of the theme and the text of a
// refusal. They are taken from the heap (one block, with the nothrow new) and not kept in the frame of the check,
// which sits above Package::validate() on the 4 KB loop stack (see inspectListed()).
struct ListedCheck {
  ThemeSummary summary;
  std::string error;
};
// What the check puts into the row, whatever it found. (The pointers may be the row's own fields: set() puts the new text
// together before the old one goes.)
inline void fillListed(ListedTheme& row, const char* id, const char* name, const char* author, const char* version, const char* hosts,
                       const char* error, bool valid) {
  row.set(id, name, author, version, error);
  row.setHosts(hosts);
  row.valid = valid;
}
// The check of GET /api/themes for a package its index has no line for (the first list after an update, a package
// that was put on the device by other means): what inspectInstalledTheme() finds (the same Package::validate(), the
// same verdict and the same texts), put into `row`, which the list made from the directory (the ID in every field, and the
// size, which stays). True when the package is valid. A package that could not be read for lack of memory is a row
// with a text that isMemoryError() knows, and no index line is written for it, so it is checked again at the next
// list (UP26): never a package that is invalid for no reason, and never one that sends no location.
// Not inspectInstalledTheme() itself: its entry (five strings and more, about 150 B) next to the reader in a frame of
// the list left 368 bytes of the loop stack on a device (1,104 bytes were free before the list, which checked 6 packages
// because the lines of its index had no hosts); the grant had the same case (grantVerdict(),
// tests/theme/check_grant_stack.sh holds both to the select's depth). The summary and the error text are taken from the
// heap with the nothrow new (the core has no exceptions: a plain new that fails restarts the device); a refusal of the
// heap is the row of a package that could not be checked.
inline bool inspectListed(Source& source, ListedTheme& row) {
  const char* id = row.id();
  if (!validId(id)) {
    fillListed(row, id, id, "", "", "", PSTR("Invalid installed filename"), false);
    return false;
  }
  std::unique_ptr<ListedCheck> check(new (std::nothrow) ListedCheck);
  if (!check) {
    fillListed(row, id, id, "", "", "", PSTR("Not enough memory to check this package now (NoMemory)"), false);
    return false;
  }
  Package package(source);
  if (!package.validate(check->summary, check->error)) {
    fillListed(row, id, id, "", "", "", check->error.c_str(), false);
    return false;
  }
  if (check->summary.id != id) {
    fillListed(row, id, id, "", "", "", PSTR("Theme ID does not match installed filename"), false);
    return false;
  }
  fillListed(row, id, check->summary.name.c_str(), check->summary.author.c_str(), check->summary.version.c_str(), check->summary.hosts.c_str(), "", true);
  return true;
}
namespace listing = jsonout;   // raw(), text() and number(), shared with the status reply
// The reply of GET /api/themes, written straight to `to` in pieces of
// `Piece` bytes (the last one shorter), never whole in one block of heap:
// the same bytes as 3.2.0's document, fields in the same order. False if
// `to` refused a piece; nothing after that piece was sent.
template <size_t Piece>
bool writeThemeList(const char* selected, const char* error, uint32_t freeBytes, const BlockList<ListedTheme>& themes, Sink& to) {
  PieceWriter<Piece> out(to);
  listing::raw(out, PSTR("{\"selected\":"));
  listing::text(out, selected);
  listing::raw(out, PSTR(",\"error\":"));
  listing::text(out, error);
  listing::raw(out, PSTR(",\"freeBytes\":"));
  listing::number(out, freeBytes);
  listing::raw(out, PSTR(",\"themes\":["));
  bool first = true;
  for (const ListedTheme& t : themes) {
    listing::raw(out, first ? PSTR("{\"id\":") : PSTR(",{\"id\":"));
    first = false;
    listing::text(out, t.id());
    listing::raw(out, PSTR(",\"name\":"));
    listing::text(out, t.name());
    listing::raw(out, PSTR(",\"author\":"));
    listing::text(out, t.author());
    listing::raw(out, PSTR(",\"version\":"));
    listing::text(out, t.version());
    listing::raw(out, PSTR(",\"bytes\":"));
    listing::number(out, t.bytes);
    listing::raw(out, t.valid ? PSTR(",\"valid\":true,\"error\":") : PSTR(",\"valid\":false,\"error\":"));
    listing::text(out, t.error());
    // A theme that sends the device location says to which hosts, and whether the user allowed it.
    if (*t.hosts()) {
      listing::raw(out, PSTR(",\"locationHosts\":"));
      listing::text(out, t.hosts());
      listing::raw(out, t.consent ? PSTR(",\"locationConsent\":true") : PSTR(",\"locationConsent\":false"));
    }
    listing::raw(out, PSTR("}"));
  }
  listing::raw(out, PSTR("]}"));
  out.flush();
  if (!out.sent()) to.abandon();
  return out.sent();
}
// Install and delete rewrite the index through a copy: every usable entry
// except the one for `id`, then `added` if given. False if a write fails.
// A line without `loc` (from 3.19.0 or older) is not usable, so a copy before
// the first list drops it; that list checks the package and writes it again.
// A change of the user's switch is the same copy: the line of `consentId` (if there is one, with
// hosts to show) is written with the switch `consent`, the others as they are. With `allOff` every line
// is written with the switch off (a factory reset).
inline bool copyThemeIndex(Source& from, Sink& to, const std::string& id, const InstalledTheme* added, const char* consentId = nullptr, bool consent = false, bool allOff = false) {
  ThemeIndexReader reader(from);
  InstalledTheme entry;
  for (IndexEntry kind; (kind = reader.next(entry)) != IndexEntry::End;) {
    if (kind != IndexEntry::Usable || entry.id == id) continue;
    if (consentId && entry.id == consentId) entry.consent = consent && !entry.hosts.empty();
    if (allOff) entry.consent = false;
    std::string line = themeIndexLine(entry);
    if (!to.write(line.data(), line.size())) return false;
  }
  if (!added) return true;
  std::string line = themeIndexLine(*added);
  return to.write(line.data(), line.size());
}
// The set of IDs the user has allowed to send the location, from the index (at boot): every usable
// line with hosts and the switch. Anything else (no index, an unusable line) allows nothing.
inline void loadConsent(Source& index, LocationConsent& out) {
  out.reset();
  ThemeIndexReader reader(index);
  InstalledTheme entry;
  for (IndexEntry kind; (kind = reader.next(entry)) != IndexEntry::End;) {
    if (kind == IndexEntry::Usable && entry.consent) out.set(entry.id.c_str(), true);
  }
}
}
