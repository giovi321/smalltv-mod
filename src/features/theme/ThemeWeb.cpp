#include "ThemeWeb.h"
#if WITH_THEME
#include "ThemeMode.h"
#include "ThemeText.h"
#include "ThemeCatalog.h"
#include "Clock.h"
#include "UploadLatch.h"
#include <ArduinoJson.h>
#include <algorithm>
#if WITH_RAIN
#include "RainClient.h"
#endif
extern void appInvalidate();
namespace {
WebServerClass* server;
Settings* settings;
bool (*auth)();
bool (*allowed)();   // Host/Origin guard, for the upload callback
bool (*loginOk)();   // the login check, without a reply, for the upload callback
bool (*uploadActive)();   // whether server->upload() points at an upload (#171)
File upload;
String uploadError;
// The login of an install, decided once at UPLOAD_FILE_START and kept for the
// request (UploadLatch.h): a package of up to 3 MiB can outlive the Digest nonce
// it started with, and must not be refused at the end for that (#172).
UploadLatch uploadLatch;
bool uploadEnded = false;
unsigned uploadParts = 0;
uint32_t uploaded = 0, uploadBudget = 0;
constexpr unsigned MaxThemes = 16;
static_assert(MaxThemes <= 32, "listThemes() marks packages in a 32-bit mask");
const char* staging = "/themes/.upload";
#if defined(SMALLTV_ESP8266)
// The web server's upload object is alive while finishUpload() parses the
// package; platformio.ini sets its buffer to 1 KB to leave the heap for that.
static_assert(HTTP_UPLOAD_BUFLEN <= 1024, "HTTP_UPLOAD_BUFLEN: see build_flags in platformio.ini");
// Free heap and largest block at the start of the validation of the last
// install (finishUpload), for /api/status. 0 = no install since boot.
uint16_t uploadHeap = 0, uploadBlk = 0;
#endif
// Every theme API route replies with the same small JSON shape: `{"id":...}`
// on success, `{"error":...}` otherwise, keyed by whether `code` is a success
// status.
void reply(int code, const String& message) {
  JsonDocument doc;
  doc[code < 300 ? "id" : "error"] = message;
  String json;
  serializeJson(doc, json);
  server->send(code, "application/json", json);
}
// ESP32's LittleFS exposes totalBytes()/usedBytes() directly; ESP8266's only
// reports them through info(FSInfo&). Both walk the filesystem's blocks, and
// every list and upload start asks, so the answer is kept for a few seconds
// and dropped after this file's own writes (forgetFreeBytes()).
size_t cachedFree = 0;
uint32_t cachedFreeAt = 0;
bool cachedFreeValid = false;
size_t freeBytes() {
  if (cachedFreeValid && millis() - cachedFreeAt < 5000) return cachedFree;
#if defined(SMALLTV_ESP8266)
  FSInfo info;
  cachedFree = LittleFS.info(info) ? info.totalBytes - info.usedBytes : 0;
#else
  cachedFree = LittleFS.totalBytes() - LittleFS.usedBytes();
#endif
  cachedFreeAt = millis();
  cachedFreeValid = true;
  return cachedFree;
}
void forgetFreeBytes() { cachedFreeValid = false; }
// The listing fields of every installed theme (see ThemeIndexReader). It is
// rewritten through `.index.new`, which replaces it only once complete.
const char* indexPath = "/themes/.index";
const char* indexNext = "/themes/.index.new";
struct FileSink : smalltv::Sink {
  File& file;
  explicit FileSink(File& f) : file(f) {}
  bool write(const char* data, size_t count) override {
    return file.write(reinterpret_cast<const uint8_t*>(data), count) == count;
  }
};
// Puts `.index.new` in place of the index. The old index is removed first, as
// a rename onto an existing file is not the same on every core. Whatever
// fails, no index is left that could be out of date: a missing one only
// costs a full inspection of each package at the next list, which writes it
// again.
bool publishIndex(bool written) {
  LittleFS.remove(indexPath);
  const bool published = written && LittleFS.rename(indexNext, indexPath);
  if (!published) LittleFS.remove(indexNext);
  forgetFreeBytes();
  return published;
}
// After an install or a delete: the index without `id`'s old line, plus
// `added` if given. The line of `consentId` (a change of the user's switch for the
// device location) is written with `consent`; with `allOff` every line is written with the switch off.
// False if the index could not be written (and then no index is left, see publishIndex).
bool updateIndex(const String& id, const smalltv::InstalledTheme* added, const char* consentId = nullptr, bool consent = false, bool allOff = false) {
  bool written;
  {
    ThemeFile from;
    from.open(indexPath);   // none yet: copies nothing
    File to = LittleFS.open(indexNext, "w");
    FileSink sink(to);
    written = to && smalltv::copyThemeIndex(from, sink, id.c_str(), added, consentId, consent, allOff);
  }
  return publishIndex(written);
}
// At boot: the themes the user has allowed to send the device location are the lines of the
// index with the switch. A missing or unreadable index allows none.
void loadConsentFromIndex() {
  ThemeFile file;
  file.open(indexPath);
  smalltv::loadConsent(file, g_themeMode.locationConsent());
}
// Firmware 3.1.0 and 3.1.1 kept one `<id>.meta` file per theme, each in an
// 8 KB block of storage; the index replaces them. Removed at boot, a few
// names per pass, so the directory is never changed while it is read.
void removeSidecars() {
  for (int pass = 0; pass < 64; ++pass) {
    String names[4];
    unsigned found = 0;
#if defined(SMALLTV_ESP8266)
    Dir dir = LittleFS.openDir("/themes");
    while (found < 4 && dir.next()) if (dir.fileName().endsWith(".meta")) names[found++] = dir.fileName();
#else
    File dir = LittleFS.open("/themes", "r");
    for (File f = dir.openNextFile(); found < 4 && f; f = dir.openNextFile()) {
      String name = f.name();
      if (name.endsWith(".meta")) names[found++] = name.substring(name.lastIndexOf('/') + 1);
    }
    dir.close();
#endif
    bool removed = false;
    for (unsigned i = 0; i < found; ++i) removed |= LittleFS.remove("/themes/" + names[i]);
    if (found < 4 || !removed) break;
  }
}
unsigned installedCount() {
  unsigned count = 0;
#if defined(SMALLTV_ESP8266)
  // Reads the directory entries only. openNextFile() opens every file in
  // turn, and this runs at the start of an upload, when heap is shortest.
  Dir dir = LittleFS.openDir("/themes");
  while (dir.next()) if (dir.isFile() && dir.fileName().endsWith(".stheme")) ++count;
#else
  File dir = LittleFS.open("/themes", "r");
  for (File f = dir.openNextFile(); f; f = dir.openNextFile()) if (!f.isDirectory() && String(f.name()).endsWith(".stheme")) ++count;
#endif
  return count;
}
void resetUpload() {
  upload.close();
  LittleFS.remove(staging);
  forgetFreeBytes();
  uploadParts = 0;
  uploadLatch.abort();
  uploadEnded = false;
  uploaded = 0;
}
// The web server framework streams a multipart upload through repeated calls
// to this handler (START, then one or more WRITE, then END or ABORTED), with
// the request body itself validated and stored in finishUpload() only after
// it is complete. Every check here is about the *stream*, not the package
// format: exactly one file, auth, a plausible filename, the theme count
// limit, and available storage, all determined before a single byte is
// written to the staging file so a doomed upload fails fast.
void receiveUpload() {
  // A body that is not a multipart form has no upload object (#171).
  // finishUpload() then answers 400, since nothing was staged.
  if (!uploadActive()) return;
  HTTPUpload& up = server->upload();
  if (up.status == UPLOAD_FILE_START) {
    ++uploadParts;
    if (uploadParts > 1) {
      uploadError = F("Upload exactly one package");
      upload.close();
      return;
    }
    uploadError = "";
    uploaded = 0;
    uploadEnded = false;
    uploadLatch.start(allowed() && (!settings->auth.pass.length() || loginOk()));
    if (!uploadLatch.allows()) return;
    if (!up.filename.endsWith(".stheme")) {
      uploadError = F("Expected a .stheme file");
      return;
    }
    if (installedCount() >= MaxThemes) {
      uploadError = F("Remove a theme first (limit 16)");
      return;
    }
    // Receiving a package needs the receive buffers and the staging file at
    // once, and then a package parse. On the ESP8266 that did not fit beside
    // a running theme (a 16-byte allocation failed here with 160 B free), so
    // an install always frees it; there the hook in themeWebBegin() has freed
    // it already.
    g_themeMode.release(UINT32_MAX);
    LittleFS.remove(staging);
#if WITH_RAIN
    // The rain radar keeps its frames on LittleFS down to RAIN_FS_KEEP_FREE
    // (~750 KB for a full set): free them for the package. They are fetched
    // again by the next poll, which then makes room around the new theme.
    rainRemoveAll();
#endif
    // Preserve room for a settings rewrite plus filesystem metadata overhead,
    // so a large upload cannot leave too little space for the device to save
    // its own configuration afterward. The size of the last save stands in
    // for the next one: building the settings document here to measure it
    // took the ESP8266's heap down to 896 B at an install's tightest point.
    size_t reserve = settingsStoredSize() + 4096;
    if (reserve < 16384) reserve = 16384;
    size_t free = freeBytes();
    if (free <= reserve) {
      uploadError = F("Not enough storage; remove a theme first");
      return;
    }
    uploadBudget = std::min<size_t>(smalltv::MaxPackage, free - reserve);
    upload = LittleFS.open(staging, "w");
    if (!upload) uploadError = F("Cannot create staging file");
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (!uploadLatch.allows() || uploadError.length()) return;
    if (!upload || up.currentSize > uploadBudget - uploaded) {
      uploadError = F("Package exceeds available storage or 3 MiB");
      upload.close();
      return;
    }
    if (upload.write(up.buf, up.currentSize) != up.currentSize) {
      uploadError = F("Not enough storage");
      upload.close();
      return;
    }
    uploaded += up.currentSize;
  } else if (up.status == UPLOAD_FILE_END) {
    upload.close();
    uploadEnded = uploadLatch.allows() && !uploadError.length() && uploaded == up.totalSize;
    if (!uploadEnded && !uploadError.length()) uploadError = F("Incomplete upload");
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    resetUpload();
    uploadError = F("Upload aborted");
  }
}
// Whether the heap holds a check of a package (ThemeMode::ValidateFreeHeap and
// ValidateLargestBlock, sized for Package::validate()). Asked by install, select,
// the list and the grant of the device location after they have freed the theme
// that runs, and before they read the package: below it they answer 503 and
// change nothing, instead of trying.
bool roomToCheck() {
  return ESP.getFreeHeap() >= ThemeMode::ValidateFreeHeap && platformMaxFreeBlock() >= ThemeMode::ValidateLargestBlock;
}
// The validation, in a function of its own and not inlined: the checked theme
// and the package reader are on the stack and the heap only while this runs,
// so the rename, the index write and the reply in finishUpload() have neither.
// What they need is copied into `entry`. As a block inside finishUpload() the
// frame there was 64 B larger on the ESP8266 (#205).
__attribute__((noinline)) bool validateStaged(smalltv::InstalledTheme& entry, std::string& error) {
  smalltv::ThemeSummary theme;
  ThemeFile file;
  if (!file.open(staging)) {
    smalltv::assignFlash(error, PSTR("Cannot read uploaded package"));
    return false;
  }
  smalltv::Package package(file);
  if (!package.validate(theme, error)) return false;
  entry.id = theme.id;
  entry.name = theme.name;
  entry.author = theme.author;
  entry.version = theme.version;
  entry.hosts = theme.hosts;   // the list shows them
  return true;
}
// Runs once the multipart body is fully received: validates the staged file
// with Package::validate(), which gives the verdict and the text of the
// Package::load() the device makes at runtime (so an accepted upload is a
// package that loads, memory allowing), then publishes it under a filename
// derived from the theme's own declared ID.
void finishUpload() {
  // The upload's own check at its start stands for the whole request; a request
  // with no upload of its own logs in here.
  const bool latched = uploadLatch.finish();
  if (!latched && !auth()) {
    resetUpload();
    return;
  }
  upload.close();
  if (!latched || !uploadEnded || uploadError.length()) {
    reply(400, uploadError.length() ? uploadError : String(F("No complete package uploaded")));
    resetUpload();
    return;
  }
  // Validation parses a second theme; free the running one first if the heap
  // is short (issue #30).
  g_themeMode.release();
#if defined(SMALLTV_ESP8266)
  // The reading asked for on #130: what the validation starts with. The
  // upload object still holds its buffer here. One counter read and one heap
  // walk per install; the values go to /api/status.
  uploadHeap = uint16_t(std::min<uint32_t>(ESP.getFreeHeap(), 65535u));
  uploadBlk = uint16_t(std::min<uint32_t>(platformMaxFreeBlock(), 65535u));
#endif
  // The body is in the staging file, not in the heap, so this is the heap the
  // check will have. Refused as any install is that is not accepted: the staged
  // upload goes (resetUpload) and nothing else was touched.
  if (!roomToCheck()) {
    reply(503, F("Not enough memory to check this package now; nothing was installed. Try again, or restart the device first."));
    resetUpload();
    return;
  }
  smalltv::InstalledTheme entry;
  std::string error;
  if (!validateStaged(entry, error)) {
    reply(400, error.c_str());
    resetUpload();
    return;
  }
  String target = "/themes/" + String(entry.id.c_str()) + ".stheme";
  if (LittleFS.exists(target)) {
    reply(409, F("Theme ID already installed; remove it or use a new ID"));
    resetUpload();
    return;
  }
  // Rename, not copy: the staging file becomes the installed one atomically,
  // so a partially-installed package is never visible to listThemes().
  if (!LittleFS.rename(staging, target)) {
    reply(500, F("Cannot publish package"));
    resetUpload();
    return;
  }
  g_themeMode.forgetRefusal(entry.id.c_str());   // a package of the same ID replaced after a removal is a new try; any other theme's refusal and pass stay
  entry.bytes = uploaded;
  entry.valid = true;
  updateIndex(entry.id.c_str(), &entry);
  reply(201, entry.id.c_str());
  resetUpload();
}
// Shared by select/delete: reads a JSON body's `id` and validates it as a
// well-formed theme ID before either route touches the filesystem.
// `id.length() != strlen(id.c_str())` catches an embedded NUL byte ArduinoJson
// would otherwise pass through silently.
// The location route (`allow`) also holds the hosts the page showed, up to 4 of 96 bytes: its body is read up to
// 512 bytes, the others' up to 128.
bool requestId(String& id, int* allow = nullptr, String* hosts = nullptr) {
  if (!server->hasArg("plain") || server->arg("plain").length() > (allow ? 512u : 128u)) {
    reply(400, F("Expected JSON with id"));
    return false;
  }
  JsonDocument doc;
  if (deserializeJson(doc, server->arg("plain")) || !doc["id"].is<const char*>()) {
    reply(400, F("Expected JSON with id"));
    return false;
  }
  id = doc["id"].as<String>();
  if (!smalltv::validId(id.c_str()) || id.length() != strlen(id.c_str())) {
    reply(400, F("Invalid theme ID"));
    return false;
  }
  if (allow) {   // the location route also wants a boolean `allow`
    if (!doc["allow"].is<bool>()) {
      reply(400, F("Expected JSON with id and allow"));   // F(): a message in flash, not in the ESP8266's RAM
      return false;
    }
    *allow = doc["allow"].as<bool>();
    if (*allow && hosts) {   // a grant says which hosts the user was shown (a revoke has no use for them)
      if (!doc["hosts"].is<const char*>()) {
        reply(400, F("Expected JSON with id, allow and hosts"));
        return false;
      }
      *hosts = doc["hosts"].as<String>();
    }
  }
  return true;
}
// The three steps of a list after the directory walk each run in a function
// of their own, called one after another: kept out of listThemes() (no
// inlining), their locals are on the loop stack only while that step runs.
// Inlined, they made listThemes()'s own frame 576 B; on 3.1.0 the sidecar
// code did the same, and the list lost 160 B of stack (#41).

// The index, read once: a usable line fills the listed package with the
// same id and size. Returns those packages as bits (MaxThemes fits) and sets
// `rewrite` when a line matches no package.
using Listing = smalltv::BlockList<smalltv::ListedTheme>;
__attribute__((noinline)) uint32_t fillFromIndex(Listing& list, bool& rewrite) {
  uint32_t listed = 0;
  ThemeFile file;
  if (!file.open(indexPath)) return 0;
  smalltv::ThemeIndexReader index(file);
  smalltv::InstalledTheme line;
  for (smalltv::IndexEntry kind; (kind = index.next(line)) != smalltv::IndexEntry::End;) {
    int match = -1;
    for (unsigned i = 0; kind == smalltv::IndexEntry::Usable && match < 0 && i < list.size(); ++i) {
      if (!(listed & (1u << i)) && line.id == list[i].id() && line.bytes == list[i].bytes) match = i;
    }
    if (match < 0) {
      rewrite = true;
      continue;
    }
    smalltv::ListedTheme& t = list[match];
    t.set(t.id(), line.name.c_str(), line.author.c_str(), line.version.c_str(), t.error());
    t.setHosts(line.hosts.c_str());
    t.valid = true;
    listed |= 1u << match;
  }
  return listed;
}
// Opens the file of an installed package. A function of its own: the strings that put the path together are then not in
// the frame of inspectInto(), which is on the loop stack for as long as the package is read.
__attribute__((noinline)) void openInstalled(ThemeFile& file, const char* id) { file.open("/themes/" + String(id) + ".stheme"); }
// Fills a listed package from the package itself, the way a selection
// checks it (inspectListed()). True when it is valid. Only the file is in
// this frame: the rest of the check is in inspectListed()'s, and its
// answer goes straight into the listed package.
__attribute__((noinline)) bool inspectInto(smalltv::ListedTheme& t) {
  ThemeFile file;
  openInstalled(file, t.id());
  return smalltv::inspectListed(file, t);
}
// The packages on the device, from the directory alone: each one's id and size; the other fields as a package that
// does not load has them, until something better is known. A function of its own, so that the directory walk (two
// files and three strings) is not in the frame of listThemes(), under the check of every package.
__attribute__((noinline)) void listPackages(Listing& list) {
  File dir = LittleFS.open("/themes", "r");
  for (File entry = dir.openNextFile(); entry && list.size() < MaxThemes; entry = dir.openNextFile()) {
    String name = entry.name();
    if (entry.isDirectory() || !name.endsWith(".stheme")) continue;
    int slash = name.lastIndexOf('/');
    if (slash >= 0) name = name.substring(slash + 1);
    String id = name.substring(0, name.length() - 7);
    if (!smalltv::validId(id.c_str())) continue;
    smalltv::ListedTheme& t = list.emplace_back();
    t.set(id.c_str(), id.c_str(), "", "", "");
    t.bytes = entry.size();
    yield();
  }
  dir.close();
}
// The index from a listing: one line per valid package.
__attribute__((noinline)) void writeIndex(const Listing& list) {
  bool written;
  {
    File to = LittleFS.open(indexNext, "w");
    FileSink sink(to);
    written = bool(to);
    for (const smalltv::ListedTheme& t : list) {
      if (!written) break;
      if (!t.valid) continue;
      smalltv::InstalledTheme entry;
      entry.id = t.id();
      entry.name = t.name();
      entry.author = t.author();
      entry.version = t.version();
      entry.bytes = t.bytes;
      entry.hosts = t.hosts();
      entry.consent = t.consent;
      std::string line = smalltv::themeIndexLine(entry);
      written = sink.write(line.data(), line.size());
    }
  }
  publishIndex(written);
}
// The body of the current reply, piece by piece, with a pause after each
// (CONTRIBUTING: a loop over input-sized data yields). Written to the client
// itself: with a Content-Length that is all sendContent() does on both cores,
// but sendContent() does not say when a write came up short. A short write
// (the client gone, or not reading until the send timeout) refuses the
// piece, and the rest of the reply is dropped.
struct ReplySink : smalltv::Sink {
  bool write(const char* data, size_t count) override {
    const bool sent = server->client().write(reinterpret_cast<const uint8_t*>(data), count) == count;
    yield();
    return sent;
  }
  // stop() would only queue a FIN: the unsent and unacked data of a client
  // that does not read stays on the heap until lwIP gives up (minutes), and
  // the next request answered with headers but no body (device test, 2026-11-01).
  // abort() frees the connection at once and sends a reset (ESP8266 core
  // 3.1.2; the ESP32 core has no abort(), so stop() there).
  void abandon() override {
#if defined(SMALLTV_ESP8266)
    server->client().abort();
#else
    server->client().stop();
#endif
  }
};
constexpr uint32_t ListSendTimeoutMs = 1500;
struct CountSink : smalltv::Sink {
  size_t bytes = 0;
  bool write(const char*, size_t count) override {
    bytes += count;
    return true;
  }
};
// The reply, written twice the same way: once only to count its bytes for
// the Content-Length, then straight to the client in 128-byte pieces, never
// whole in one block of heap (#63). A step of its own like the three above,
// so its buffer is on the loop stack only while it sends.
__attribute__((noinline)) void sendList(const Listing& list, const String& error, size_t storage) {
  CountSink count;
  smalltv::writeThemeList<128>(settings->themeId.c_str(), error.c_str(), storage, list, count);
  server->setContentLength(count.bytes);
  server->send(200, "application/json", "");
  ReplySink sink;
#if defined(SMALLTV_ESP8266)
  // 128 bytes that no client takes for this long: the client is gone (the
  // wait restarts each time some bytes are taken). The core's 5 s per piece
  // held up every other request that long.
  server->client().setTimeout(ListSendTimeoutMs);
#endif
  smalltv::writeThemeList<128>(settings->themeId.c_str(), error.c_str(), storage, list, sink);
}
// GET /api/themes: every installed package's metadata and validity, without
// requiring any of them to be the currently active theme. A package with a
// matching line in the index (written at install, see ThemeIndexReader) is
// listed from it; any other one goes through inspectListed(), which asks the
// same validator a selection would use, so an invalid or corrupt package
// still gets listed (with its error), just not selectable. When that finds a
// valid package, or the index has a line that matches no package, the index
// is written again, so a package is only inspected once.
void listThemes() {
  if (!auth()) return;
  // The running theme's error and the free storage as the list starts.
  const String error = g_themeMode.error();
  const size_t storage = freeBytes();
  Listing list;
  list.reserve(MaxThemes);
  // First each package's id and size, from the directory alone.
  listPackages(list);
  // Then the index; any package it does not cover is inspected. Inspecting
  // a package parses it; before the first one that needs it, free the
  // running theme (issue #30, UP26). Its error is already copied above.
  bool rewrite = false;  // the index needs writing again
  const uint32_t listed = fillFromIndex(list, rewrite);
  bool released = false;
  for (unsigned i = 0; i < list.size(); ++i) {
    if (listed & (1u << i)) continue;
    if (!released) {
      // The whole running theme goes, not only when the heap is short: a
      // package read next to it can run out of memory, and then the list
      // would show a valid package as invalid (UP26).
      g_themeMode.release(UINT32_MAX);
      released = true;
      // Only a package that has to be checked needs the room: a list whose
      // packages are all in the index is made below the floor too. Refused
      // before the first check, so the index and the files stay as they are.
      if (!roomToCheck()) {
        reply(503, F("Not enough memory to check the installed themes now; nothing was changed. Try again."));
        return;
      }
    }
    if (inspectInto(list[i])) rewrite = true;
    yield();
  }
  // The user's switch for the device location, as the device holds it now, for the reply and for an
  // index that is written again below. Only a theme with hosts has one.
  for (smalltv::ListedTheme& t : list) t.consent = *t.hosts() && g_themeMode.locationConsent().allowed(t.id());
  if (rewrite) writeIndex(list);
  sendList(list, error, storage);
}
// POST /api/themes/select: re-validates the package before committing to it,
// so a corrupt or invalid installed theme can never become the active
// selection (it can still be listed and removed, just not selected). Settings
// are not written here: the live selection changes at once, and the load that
// passes the memory check saves it (ThemeSelection.h), so a theme that crashes
// the device while it loads never reaches flash.
void selectTheme() {
  if (!auth()) return;
  if (settings->themeRotation.enabled) {
    reply(409, F("Disable rotation and save before selecting a single theme"));
    return;
  }
  String id;
  if (!requestId(id)) return;
  // Validation parses a second theme; free the running one first if the heap
  // is short (issue #30).
  g_themeMode.release();
  {
    ThemeFile file;
    std::string error;
    if (!file.open("/themes/" + id + ".stheme")) {
      reply(404, F("Theme not installed"));
      return;
    }
    // Below the floor the package is not read: nothing is changed, as for the
    // three answers below.
    if (!roomToCheck()) {
      reply(503, F("Not enough memory to check this theme now; nothing was changed. Try again, or restart the device first."));
      return;
    }
    // Nothing is changed by any of the three answers below: the selection and
    // the saved settings stay as they are. A load that only ran out of memory
    // is told apart from an invalid package by the test the delete uses.
    switch (smalltv::selectVerdict(file, id.c_str(), error)) {
      case smalltv::SelectVerdict::MemoryError:
        reply(503, F("Not enough memory to load this theme now; nothing was changed. Try again, or restart the device first."));
        return;
      case smalltv::SelectVerdict::LoadError:
        reply(400, error.c_str());
        return;
      case smalltv::SelectVerdict::IdMismatch:
        reply(400, F("the package's ID does not match its file name"));
        return;
      case smalltv::SelectVerdict::Ok:
        break;
    }
  }
  // A refusal for lack of memory (ThemeMargin.h) puts these back.
  g_themeMode.rememberPrevious(settings->mode, settings->themeId);
  settings->themeId = id;
  settings->mode = MODE_THEME;
  // Not saved yet: a theme that crashes the device while it loads would come
  // back at every boot. The load that passes the memory check saves it
  // (ThemeSelection.h); until then the old setting stays in flash.
  g_themeMode.saveAfterLoad(id);
  clockReapply(*settings);
  g_themeMode.clearRefusal(id.c_str());   // a new pick may try again, even the refused theme
  appInvalidate();
  reply(200, id);
}
// The index line of a granted theme: the fields grantVerdict() kept, with the switch on. A step of its own and
// not inlined, so the entry (about 150 B) is on the loop stack only while the line is written, and not while the
// package is read.
__attribute__((noinline)) bool writeGrant(const String& id, const smalltv::ListedTheme& found) {
  smalltv::InstalledTheme info;
  info.id = id.c_str();
  info.name = found.name();
  info.author = found.author();
  info.version = found.version();
  info.bytes = found.bytes;
  info.hosts = found.hosts();
  info.consent = true;
  return updateIndex(id, &info);
}
// POST /api/themes/location: the user's switch for a theme that sends the device
// location (a data source with "location": true). JSON `{"id":...,"allow":true|false}`, and
// with `true` also `"hosts":"<the hosts the list showed, as it showed them>"`.
// A revoke needs no memory and always works: the switch goes off at once, so the next
// fetch is skipped, and then the index line is written; if that write fails the reply is 500
// (the switch is off all the same, and no index is left that a boot could read it from). A
// request already running when the user unticks still completes. A grant reads the package
// with grantVerdict() (the running theme is freed first, as for the list; the index is not
// asked, it can be stale), so the hosts are those of the package as it is, and a theme that
// sends nothing has nothing to switch on. The user agreed to the
// hosts the page showed: if the package has other ones now (the same ID installed again from
// another tab), the answer is 409 and nothing is switched on. The package itself is not
// changed and the theme is not reloaded.
void setLocationConsent() {
  if (!auth()) return;
  String id, shown;
  int allow;
  if (!requestId(id, &allow, &shown)) return;
  if (!allow) {
    g_themeMode.locationConsent().set(id.c_str(), false);
    // The copy keeps every usable line, and this one is written without the switch. A line without `loc`
    // (from 3.19.0 or older) is not usable, so it is dropped here; the next list writes it again.
    if (!updateIndex("", nullptr, id.c_str(), false)) {
      reply(500, F("The switch is off, but it could not be saved"));
      return;
    }
    reply(200, id);
    return;
  }
  const String path = "/themes/" + id + ".stheme";
  if (!LittleFS.exists(path)) {
    reply(404, F("Theme not installed"));
    return;
  }
  g_themeMode.release(UINT32_MAX);
  // Below the floor the package is not read: nothing is changed, as for the answers below (the switch and the
  // index stay as they are). A revoke, above, reads no package and does not ask.
  if (!roomToCheck()) {
    reply(503, F("Not enough memory to check this theme now; nothing was changed. Try again, or restart the device first."));
    return;
  }
  smalltv::ListedTheme found;
  smalltv::GrantVerdict verdict;
  {
    ThemeFile file;
    file.open(path);
    verdict = smalltv::grantVerdict(file, id.c_str(), shown.c_str(), found);
  }
  switch (verdict) {
    case smalltv::GrantVerdict::MemoryError:
      reply(503, F("Not enough memory to check this theme; nothing was changed. Try again."));
      return;
    case smalltv::GrantVerdict::Invalid:
      reply(400, F("Invalid installed theme"));
      return;
    case smalltv::GrantVerdict::NoLocation:
      reply(400, F("This theme does not use the device location"));
      return;
    case smalltv::GrantVerdict::HostsChanged:
      reply(409, F("The hosts of this theme have changed since the list was loaded; check them in the new list"));
      return;
    case smalltv::GrantVerdict::Ok:
      break;
  }
  if (!writeGrant(id, found)) {
    reply(500, F("Could not save the switch"));
    return;
  }
  g_themeMode.locationConsent().set(id.c_str(), true);
  reply(200, id);
}
// POST /api/themes/delete: refuses to remove a package that is both selected
// and currently valid (it would silently blank the active display); removing
// a selected-but-invalid one is allowed, since keeping it installed serves no
// purpose once it can never render.
void deleteTheme() {
  if (!auth()) return;
  String id;
  if (!requestId(id)) return;
  String path = "/themes/" + id + ".stheme";
  if (!LittleFS.exists(path)) {
    reply(404, F("Theme not found"));
    return;
  }
  bool onScreen = settings->mode == MODE_THEME || (settings->mode == MODE_CAROUSEL && settings->carouselTheme);
  if (settings->themeRotation.includes(id)) {
    reply(409, F("Remove this theme from rotation and save first"));
    return;
  }
  if (settings->themeId == id && onScreen && !settings->themeRotation.enabled) {
    // The theme that runs is kept without parsing it. Another one is read
    // with the running copy freed: a second load next to it ran out of memory
    // for the heavy themes (UP26), and a load that fails must not read as an
    // invalid package.
    const bool running = g_themeMode.runs(id.c_str());
    ThemeFile file;
    if (!running) {
      g_themeMode.release(UINT32_MAX);
      file.open(path);
    }
    const smalltv::DeleteVerdict verdict = smalltv::deleteVerdict(running, file, id.c_str());
    if (verdict == smalltv::DeleteVerdict::Keep) {
      reply(409, F("Switch away from theme mode or untick it in the carousel before removing this theme"));
      return;
    }
    if (verdict == smalltv::DeleteVerdict::CouldNotCheck) {
      reply(503, F("Not enough memory to check this theme; nothing was removed. Try again."));
      return;
    }
  }
  if (settings->themeId == id) {
    settings->themeId = "";
    if (!saveSettings(*settings)) {
      settings->themeId = id;
      reply(500, F("Could not clear saved selection"));
      return;
    }
    appInvalidate();
  }
  if (!LittleFS.remove(path)) {
    reply(404, F("Theme not found or could not be removed"));
    return;
  }
  g_themeMode.forgetRefusal(id.c_str());
  updateIndex(id, nullptr);
  reply(200, id);
}
}
#if defined(SMALLTV_ESP8266)
void themeUploadReading(uint16_t& heap, uint16_t& blk) {
  heap = uploadHeap;
  blk = uploadBlk;
}
#endif
// Registers the theme API routes on the shared web server; `requireAuth`
// is the same digest-auth check every other route in the device uses, so
// theme install/select/delete get identical protection without duplicating it.
// `requestAllowed` is the CSRF / DNS-rebinding check without the 403 reply: the
// upload callback runs before finishUpload() and must refuse to stage the body.
// `loginValid` is the login check without the 401 reply, for the same reason.
// `uploadInProgress` says whether the server has an upload object: a POST that
// is not a multipart form reaches the upload callback without one on the ESP32.
// Before every handleClient() (WebPortal): a latch never outlives its request.
// The core can drop a request after a finished upload part without ABORTED and
// without the final handler, and an open latch would then let the next install
// through without a login.
void themeWebCloseLatch() { uploadLatch.abort(); }
void themeWebStorageChanged() { forgetFreeBytes(); }
// A factory reset: nothing keeps the old choices, so every consent for the device location goes
// off, in RAM (the fetch asks it) and in the index (the next boot reads it). The reset reboots the
// device soon after. The installed themes stay. If the index cannot be written, no index is left
// (publishIndex removes the old one first), so the boot allows nothing either.
void themeLocationConsentOff() {
  g_themeMode.locationConsent().reset();
  updateIndex("", nullptr, nullptr, false, true);
}
void themeWebBegin(WebServerClass& web, Settings& s, bool (*requireAuth)(), bool (*requestAllowed)(), bool (*loginValid)(), bool (*uploadInProgress)()) {
  server = &web;
  settings = &s;
  auth = requireAuth;
  allowed = requestAllowed;
  loginOk = loginValid;
  uploadActive = uploadInProgress;
  loadConsentFromIndex();
  web.on("/api/themes", HTTP_GET, listThemes);
  web.on("/api/themes/install", HTTP_POST, finishUpload, receiveUpload);
  web.on("/api/themes/select", HTTP_POST, selectTheme);
  web.on("/api/themes/delete", HTTP_POST, deleteTheme);
  web.on("/api/themes/location", HTTP_POST, setLocationConsent);
  removeSidecars();
#if defined(SMALLTV_ESP8266)
  // The web server reserves its upload buffer (1 KB here) before the first call to
  // receiveUpload(), so the release there comes too late: beside a running
  // theme the heap fell to 512 B at that point, and the Wi-Fi driver crashed
  // on an empty heap. This hook runs once the request line is read, before
  // the headers and the body, so an install frees the theme first. (The
  // ESP32 WebServer has no hooks, and has the heap.)
  web.addHook([](const String& method, const String& url, WiFiClient*, WebServerClass::ContentTypeFunction) {
    if (method == "POST" && (url == "/api/themes/install" || url == "/api/notify/install")) g_themeMode.release(UINT32_MAX);
    return WebServerClass::CLIENT_REQUEST_CAN_CONTINUE;
  });
#endif
}
#endif
