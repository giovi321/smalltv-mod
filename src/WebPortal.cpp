#include "WebPortal.h"
#include "Platform.h"
#include "WebGuard.h"
#include "DigestAuth.h"
#include "UploadLatch.h"
#include "UpdateBuffer.h"
#include "RouteTable.h"
#if defined(SMALLTV_FAMILY_ESP8266)
#include <MD5Builder.h>
#include <bearssl/bearssl_hash.h>   // br_sha256_*: BearSSL's hash, already linked for TLS
#endif
#include <ArduinoJson.h>
#include <LittleFS.h>
#include "webui.h"
#include "StatusJson.h"
#include "TlsGate.h"
#include "IramHeap.h"
#if WITH_MINER
#include "features/miner/MinerMode.h"
#endif
#include "Net.h"
#include "Gfx.h"
#include "OtaUpdate.h"
#include "BuildInfo.h"
#include "StockClient.h"
#include "UsageClient.h"
#if WITH_RADAR
#include "RadarClient.h"
#endif
#if WITH_CALENDAR
#include "CalClient.h"
#endif
#if WITH_RAIN
#include "RainClient.h"
#include "RainMode.h"
#include "RainMap.h"   // RAIN_MAP_SUPPORTED
#include "RainMapWeb.h"
#endif
#if WITH_NOTIFY
#include "NotifyMode.h"
#include "NotifyPack.h"
#endif
#include "Clock.h"
#include "WgClient.h"
#if WITH_THEME
#include "features/theme/ThemeDataClient.h"
#include "features/theme/ThemeWeb.h"
#include "features/theme/ThemeMode.h"
#endif
#include "SettingsTransaction.h"
#if WITH_HA
#include "HaBoot.h"
#include "HaScreens.h"
#include "MqttClient.h"
#endif

// Defined in main.cpp — re-init every mode + force a repaint after a config change.
extern void appInvalidate();
extern void appRelease();
extern const char* appResetReason();   // last reset reason (diagnostics)
extern void appApplyBrightness();   // main.cpp: re-resolve effective brightness now
extern int  appBacklightSteps();    // main.cpp: backlight level now, 0..255

// The web server, with one more question answered: is the request in hand
// HTTP/1.0? Neither core has a public way to ask (the version is a protected
// member, `_currentVersion`, 0 for "1.0"). A reply of unknown length is sent
// chunked only to a client of HTTP/1.1 or above (the cores' _prepareHeader), so
// handleStatus needs to know which of the two it is writing.
class PortalServer : public WebServerClass {
 public:
  explicit PortalServer(int port) : WebServerClass(port) {}
  bool requestIsHttp10() const { return _currentVersion == 0; }
  // Whether a multipart upload is being parsed, so that server.upload() points
  // at one. On the ESP32 core, a POST whose body is not multipart/form-data
  // runs a route's upload callback through the raw-body path, with no upload
  // object: server.upload() then reads through a null pointer and the device
  // reboots, without a login (#171). The ESP8266 core has no raw-body path, but
  // the check costs nothing there.
  bool uploadInProgress() const { return _currentUpload != nullptr; }
};
static PortalServer     server(80);
static Settings*        S = nullptr;
static bool             g_reboot = false;
static uint32_t         g_rebootAt = 0;
static bool             g_selfUpdate = false;   // GitHub self-update requested
// A GitHub check or update is running: up to two attempts of a TLS connect and
// a download each, which can take longer than the loop watch's 60 s. Read by
// webPortalBusy() from the watch's timer.
static volatile bool    g_otaBusy = false;
static String           g_updateMsg;            // last self-update status/error

static void scheduleReboot(uint32_t inMs) {
  g_reboot = true;
  g_rebootAt = millis() + inMs;
}

// ---- CSRF and DNS-rebinding guard ------------------------------------------
// Every handler goes through requireAuth(), which calls this first (the usage
// push calls it directly). The two upload callbacks (OTA, theme install) run
// before their final handler, so they only ask guardAllowed() and write nothing
// when it says no; the final handler then answers 403 through requireAuth().
// Rules in WebGuard.h.
//   - Host: checked on every request, but not in AP mode. There the phone's
//     captive-portal probe arrives with whatever name it is checking
//     (connectivitycheck.gstatic.com, captive.apple.com, ...) and must get the
//     redirect; the network is the device's own, so nothing can rebind to it.
//   - Origin / Sec-Fetch-Site: checked on anything that is not GET/HEAD/OPTIONS.
//     A request carrying neither (curl, Home Assistant, n8n, the daemon) passes.
// guardReject() returns the refusal text, or nullptr when the request may
// proceed. It answers nothing, so it is safe inside an upload callback.
static const char* guardReject() {
  String host = server.hostHeader();
  if (netMode() != NET_AP) {
    const char* name = S->hostname.length() ? S->hostname.c_str() : DEFAULT_HOSTNAME;
    if (!webguard::hostAllowed(host.c_str(), name)) return "Forbidden: unexpected Host header";
  }
  HTTPMethod m = server.method();
  if (m != HTTP_GET && m != HTTP_HEAD && m != HTTP_OPTIONS) {
    String origin = server.header("Origin");
    String site   = server.header("Sec-Fetch-Site");
    if (!webguard::originAllowed(origin.c_str(), site.c_str(), host.c_str()))
      return "Forbidden: cross-site request";
  }
  return nullptr;
}

static bool guardAllowed() { return guardReject() == nullptr; }

// Returns true when the request may proceed; on false it has already answered.
static bool guardRequest() {
  const char* why = guardReject();
  if (!why) return true;
  server.send(403, "text/plain", why);
  return false;
}

// ---- optional web UI password ---------------------------------------------
// Off by default. While a password is stored, every handler below starts with
// this line and every page and endpoint needs the credentials. Digest, not basic, so the password
// is never sent over a plain-HTTP LAN. Two deliberate exceptions:
//   - the captive-portal probes, which a phone fires before anyone can type a
//     password and which only ever redirect,
//   - /api/usage, the daemon's push endpoint, which has no way to carry
//     credentials and only writes the numbers on the screen.
//
// On the ESP8266 the Digest check is ours (DigestAuth.h), not the library's: the
// library keeps ONE nonce for the whole server and replaces it on every 401, so a
// second client logs the first one out (esp8266/Arduino#9349). Ours signs the
// nonce with a key drawn from the hardware RNG at boot (and again whenever
// millis() wraps, every 49.7 days) and keeps nothing, so any number of clients
// stay logged in. A Basic login still goes to the library's check, and the ESP32
// builds keep the library's Digest too (its core has the fix).
#if defined(SMALLTV_FAMILY_ESP8266)
static uint32_t g_digestKey[digestauth::kKeyLen / 4];   // random per boot and per millis() wrap, never saved
static digestauth::WrapWatch g_wrapWatch;

// The hardware RNG is a real one while the radio is on, which it is here.
static void drawDigestKey() {
  for (size_t i = 0; i < sizeof g_digestKey / sizeof g_digestKey[0]; i++) g_digestKey[i] = ESP.random();
}

static void digestMd5Hex(const digestauth::Piece* parts, size_t count, char out[33]) {
  MD5Builder md5;
  md5.begin();
  for (size_t i = 0; i < count; i++) md5.add(reinterpret_cast<const uint8_t*>(parts[i].p), (uint16_t)parts[i].n);
  md5.calculate();
  md5.getChars(out);
}

// The streaming SHA-256 that digestauth::hmac16Sha256() runs on: BearSSL's own
// hash (already linked for TLS), called directly. The context lives in the caller's frame.
struct DigestSha256 {
  br_sha256_context ctx;
  void begin() { br_sha256_init(&ctx); }
  void add(const void* p, size_t n) { br_sha256_update(&ctx, p, n); }
  void finish(uint8_t out[32]) { br_sha256_out(&ctx, out); }
};

// The crypto policy of DigestAuth.h. Direct calls only, so the stack tools can follow them.
struct DigestCrypto {
  void md5Hex(const digestauth::Piece* parts, size_t count, char out[33]) const { digestMd5Hex(parts, count, out); }
  void hmac16(const uint8_t key[digestauth::kKeyLen], const uint8_t* msg, size_t len, uint8_t out[16]) const {
    DigestSha256 sha;
    digestauth::hmac16Sha256(sha, key, msg, len, out);
  }
};

// The method names are flash text (RAM is tight, DigestAuth.h): digestLogin
// copies the one it needs into a small buffer, because the hash reads RAM.
static digestauth::PStr methodName(HTTPMethod m) {
  switch (m) {
    case HTTP_POST:    return DIGESTAUTH_P("POST");
    case HTTP_PUT:     return DIGESTAUTH_P("PUT");
    case HTTP_DELETE:  return DIGESTAUTH_P("DELETE");
    case HTTP_HEAD:    return DIGESTAUTH_P("HEAD");
    case HTTP_PATCH:   return DIGESTAUTH_P("PATCH");
    case HTTP_OPTIONS: return DIGESTAUTH_P("OPTIONS");
    default:           return DIGESTAUTH_P("GET");
  }
}

// The stack is tight (TRAPS T12), so each step below is a sibling that returns
// before the next one starts (T13), and none holds a String or a big buffer
// while a deeper call runs. The deepest chain from requireAuth() (frames from
// -fstack-usage, added up along the direct calls of the linked image) stays
// under 1,000 B.

// -1: the request has no Digest header (the library's check decides). Else the
// digestauth::Result of checking it. The Authorization String is read here, in a
// frame that is gone before the check's hashes start.
static int __attribute__((noinline)) digestLogin() {
  const String& auth = server.header(F("Authorization"));
  if (!digestauth::isDigestScheme(auth.c_str(), auth.length())) return -1;
  // 8 bytes: the longest name, OPTIONS, and its NUL
  char method[8];
  digestauth::copyP(method, sizeof method, methodName(server.method()));
  return digestauth::check(
      DigestCrypto(), reinterpret_cast<const uint8_t*>(g_digestKey), millis(), auth.c_str(), auth.length(),
      method, server.uri().c_str(), S->auth.user.c_str(), S->auth.pass.c_str(), AUTH_REALM);
}
#endif

// The library's own check (Basic always; Digest too on the ESP32 builds).
static bool __attribute__((noinline)) basicLogin() {
  return server.authenticate(S->auth.user.c_str(), S->auth.pass.c_str());
}

// Is this request logged in? Sends nothing, so the two upload callbacks can ask
// it too. `stale` (may be null) is set when the password was right but the
// nonce is expired or from another boot: the 401 then says stale=true and the
// browser asks again without showing the password box.
static bool loginValid(bool* stale) {
  if (stale) *stale = false;
#if defined(SMALLTV_FAMILY_ESP8266)
  int r = digestLogin();
  if (r >= 0) {
    if (stale) *stale = (r == digestauth::Stale);
    return r == digestauth::Ok;
  }
#endif
  return basicLogin();
}

#if defined(SMALLTV_FAMILY_ESP8266)
// Adds the WWW-Authenticate header. Its own frame (the text buffer), which is
// gone before the 401 is sent, so the buffer never sits under the send.
static void __attribute__((noinline)) addChallengeHeader(const char* nonce, bool stale) {
  char value[104];
  // "Digest realm=\"" 14 + realm + "\", qop=\"auth\", nonce=\"" 22 + nonce 40 + "\", stale=true" 13 + NUL
  static_assert(sizeof(AUTH_REALM) + 89 <= sizeof value, "the challenge text must fit: there is no fallback");
  if (digestauth::challenge(value, sizeof value, AUTH_REALM, nonce, stale)) server.sendHeader(F("WWW-Authenticate"), value);
}
#endif

// The 401 that asks for a login. Not inlined into requireAuth: its nonce buffer
// would sit in requireAuth's frame while the login check runs.
static void __attribute__((noinline)) sendChallenge(bool stale) {
#if defined(SMALLTV_FAMILY_ESP8266)
  char nonce[digestauth::kNonceLen + 1];
  digestauth::makeNonce(DigestCrypto(), reinterpret_cast<const uint8_t*>(g_digestKey), millis(), nonce);
  addChallengeHeader(nonce, stale);
  server.send(401, "text/html", "Authentication required");
#else
  (void)stale;
  server.requestAuthentication(HTTPAuthMethod::DIGEST_AUTH, AUTH_REALM, "Authentication required");
#endif
}

// Returns true when the request may proceed; on false it has already answered.
static bool requireAuth() {
  if (!guardRequest()) return false;
  if (!S->auth.pass.length()) return true;   // a stored password is the lock
  bool stale = false;
  if (loginValid(&stale)) return true;
  sendChallenge(stale);
  return false;
}

// The theme upload callback cannot answer, so it only asks.
static bool loginOk() { return loginValid(nullptr); }
static bool uploadInProgress() { return server.uploadInProgress(); }

// ---------------------------------------------------------------------------
static void sendJson(JsonDocument& doc, int code = 200) {
  // On a low heap the document can drop members, or the String can stop
  // growing part way. Either would reach the page as a 200 with incomplete
  // settings, so refuse it and let the page show the error instead.
  String out;
  size_t expected = measureJson(doc);
  if (doc.overflowed() || !out.reserve(expected) ||
      serializeJson(doc, out) != expected || out.length() != expected) {
    server.send(503, "application/json", "{\"error\":\"not enough memory to send this, try again\"}");
    return;
  }
  server.send(code, "application/json", out);
}

static void handleRoot() {
  if (!requireAuth()) return;
  server.sendHeader("Cache-Control", "no-cache");
  server.sendHeader("Content-Encoding", "gzip");   // WEBUI_HTML_GZ is gzip'd (webui.h is generated)
  server.send_P(200, "text/html", (PGM_P)WEBUI_HTML_GZ, WEBUI_HTML_GZ_LEN);
}

static void handleGetConfig() {
  if (!requireAuth()) return;
  // The full settings need about 4 KB of heap to send, which a running theme
  // on the ESP8266 does not leave free; the theme reloads on its next frame.
  appRelease();
  JsonDocument doc;
  JsonObject root = doc.to<JsonObject>();
  settingsToJson(*S, root, /*includeSecrets=*/false);
  // Which features are compiled in (so a lean build hides the tabs it dropped).
  JsonObject feat = root["features"].to<JsonObject>();
  feat["ticker"] = (bool)WITH_TICKER;
  feat["usage"]  = (bool)WITH_USAGE;
  feat["radar"]  = (bool)WITH_RADAR;
  feat["rain"]   = (bool)WITH_RAIN;
  feat["miner"] = (bool)WITH_MINER;
  feat["calendar"] = (bool)WITH_CALENDAR;
  feat["ha"]     = (bool)WITH_HA;
  feat["theme"]  = (bool)WITH_THEME;
#if WITH_NOTIFY
  root["notifyAnimation"] = notifyPack::installed.id;
#endif
  // WireGuard is a per-chip decision rather than a per-feature one: it is
  // compiled only where the image has room for it (the ESP32-C2 build).
#if defined(SMALLTV_WIREGUARD)
  feat["wireguard"] = true;
#else
  feat["wireguard"] = false;
#endif
  // Warm night tint: compiled only for the panels it has run on (board header).
  feat["warm"] = (bool)HAS_WARM_GAMMA;
  // Physical button: only present in some boards, so the UI hides its card otherwise.
#ifdef BTN_PIN
  feat["button"] = true;
#else
  feat["button"] = false;
#endif
  // Which chip this build runs on (the UI warns about per-chip limitations).
#if defined(SMALLTV_ESP32C2)
  root["chip"] = "esp32c2";
#elif defined(SMALLTV_ESP32)
  root["chip"] = "esp32";
#else
  root["chip"] = "esp8266";
#endif
  sendJson(doc);
}

// The client of the status reply, for smalltv::ChunkedSink (JsonStream.h): the
// pieces go straight to it, with a pause after each write (CONTRIBUTING: a
// loop over input-sized data yields). sendContent() does the same bytes but
// does not say when a write came up short, so a client that stopped reading
// was never noticed and every piece waited for the send timeout.
struct StatusClient {
  size_t write(const uint8_t* data, size_t count) {
    const size_t taken = server.client().write(data, count);
    yield();
    return taken;
  }
  // stop() would only queue a FIN and leave the unsent data on the heap for
  // minutes; abort() frees the connection at once (ESP8266 core 3.1.2; the
  // ESP32 core has no abort()). See ReplySink in ThemeWeb.cpp.
  void abandon() {
#if defined(SMALLTV_ESP8266)
    server.client().abort();
#else
    server.client().stop();
#endif
  }
};
// 128 bytes that no client takes for this long: the client is gone (the wait
// restarts each time some bytes are taken). The core's 5 s per write held up
// every other request that long.
constexpr uint32_t StatusSendTimeoutMs = 1500;

#if WITH_TICKER
static smalltv::StatusTicker statusTicker(size_t i) {
  const StockData& d = stockAt(i);
  smalltv::StatusTicker t;
  t.symbol = d.symbol;
  t.valid = d.valid;
  t.error = d.error;
  if (d.error) t.retryIn = stockRetryInSec(i);   // seconds to the next attempt
  t.lowHeap = d.lowHeap;
  if (d.valid) {
    t.price = d.price;
    float chg, pct;
    bool onRange = false;
    if (stockDisplayChange(d, S->ticker, chg, pct, &onRange)) {
      t.hasChange = true;
      t.changePct = pct;                           // as displayed on the device
      t.onRange = onRange;                         // which basis that was
    }
  }
  return t;
}
#endif

// GET /api/status. The reply is written in 128-byte pieces as the values are
// read, never built whole (StatusJson.h): its length is not known before the
// last value, and uptime and heap change meanwhile, so it goes out chunked.
// 3.2.1 built a document and a String of it; six requests at once then left
// the ESP8266 with a 648-byte largest block, and a diag build crashed.
#if WITH_THEME
// The theme data fetch keys of the status. A sibling of handleStatus, not
// inlined into it, so its locals never sit in the handler's frame (the ESP8266
// loop stack is 4 KB, and a called function's frame stacks on top of its
// caller's whole frame).
__attribute__((noinline)) static void statusFetch(smalltv::PieceWriter<128>& out) {
  const smalltv::FetchStats& stats = themeFetchStats();
  smalltv::writeStatusFetch(out, stats.refused, stats.last);
#if !defined(SMALLTV_ESP8266)
  // Diagnostic for #264 (ThemeDataClient.h).
  const ThemeFetchDiag& d = themeFetchDiag();
  if (d.count) {
    using smalltv::statusout::member;
    member(out, PSTR(",\"fetchDiag\":{\"n\":"), uint32_t(d.count));
    member(out, PSTR(",\"phase\":"), uint32_t(d.phase));
    member(out, PSTR(",\"https\":"), uint32_t(d.https));
    member(out, PSTR(",\"http\":"), int32_t(d.http));
    member(out, PSTR(",\"tls\":"), int32_t(d.tls));
    member(out, PSTR(",\"heapStart\":"), uint32_t(d.heapStart));
    member(out, PSTR(",\"heapMin\":"), uint32_t(d.heapMin));
    member(out, PSTR(",\"stackFree\":"), uint32_t(d.stackFree));
    member(out, PSTR(",\"ms\":"), uint32_t(d.ms));
    smalltv::jsonout::raw(out, PSTR("}"));
  }
#endif
}
#endif
#if WITH_MINER
__attribute__((noinline)) static void statusMiner(smalltv::PieceWriter<128>& out) {
  const auto& m = g_minerMode.stats();
  if (m.attempts) {
    using smalltv::statusout::member;
    member(out, PSTR(",\"miner\":{\"attempts\":"), m.attempts);
    member(out, PSTR(",\"successes\":"), m.successes);
    member(out, PSTR(",\"http\":"), m.http);
    member(out, PSTR(",\"bytes\":"), m.bytes);
    member(out, PSTR(",\"ms\":"), m.elapsed);
    member(out, PSTR(",\"heapBefore\":"), m.heap);
    if (m.successes) member(out, PSTR(",\"ageSec\":"), (millis()-m.lastGood)/1000UL);
    member(out, PSTR(",\"error\":"), g_minerMode.error());
    smalltv::jsonout::raw(out, PSTR("}"));
  }
}
#endif
// The TLS gate keys (TlsGate.h); a sibling for the same reason as statusFetch.
__attribute__((noinline)) static void statusTls(smalltv::PieceWriter<128>& out) {
  const TlsGateStats& g = tlsGateStats();
  smalltv::writeStatusTls(out, g.free, g.block, g.skipped);
}
#if defined(SMALLTV_ESP8266)
// The heap readings (lows since boot; heap and block at the last install's
// validation); a sibling for the same reason as statusFetch. Reads only.
__attribute__((noinline)) static void statusReadings(smalltv::PieceWriter<128>& out) {
  uint16_t heap, blk;
  platformLows(heap, blk);
  smalltv::writeStatusLows(out, heap, blk);
  smalltv::writeStatusIram(out, iramFreeHeap(), iramMaxFreeBlock());
#if WITH_THEME
  themeUploadReading(heap, blk);
  smalltv::writeStatusUpload(out, heap, blk);
#endif
}
#endif
static void handleStatus() {
  if (!requireAuth()) return;
  const String ssid = netSSID(), ip = netIP();
  const String clockText = clockTimeStr();
  smalltv::StatusData d;
  d.fw = FW_NAME;
  d.version = FW_VERSION_FULL;
  d.variant = FW_VARIANT;   // which release image this is, e.g. "esp8266-lean"
  d.repo = REPO_URL;
  d.updateMsg = g_updateMsg.c_str();
#ifdef FW_NO_GITHUB_UPDATE
  d.githubUpdateOff = true;
#endif
  d.mode = (netMode() == NET_AP) ? "ap" : "sta";
  d.connected = netConnected();
  d.ssid = ssid.c_str();
  d.ip = ip.c_str();
  d.rssi = netRSSI();
  d.wifiFail = netFailReason();
  d.wifiDrop = netDropText();
  d.heap = ESP.getFreeHeap();
  d.maxblk = platformMaxFreeBlock();     // largest contiguous block (TLS handshake needs one)
  d.contstk = platformFreeContStack();   // primary stack headroom (ESP8266)
  d.uptime = millis() / 1000;
  d.reset = appResetReason();
  d.synced = clockSynced();
  d.time = clockText.c_str();
  d.tz = S->clock.tz.c_str();
  d.night = clockNightActive();          // dimming now
  d.nightHeld = clockNightHeld();        // in the window but waiting for a fresh NTP sync
  d.clockFresh = clockTrusted();         // last NTP sync within the trust window
  char sunText[24] = "";
  if (!clockSunText(*S, sunText, sizeof(sunText))) sunText[0] = 0;
  d.sun = sunText;                       // today's sunrise-sunset; left out when empty
  d.bl = appBacklightSteps();            // backlight level now, 0..255
  d.wg = wgStatus();                     // tunnel state (compiledIn=false where it isn't built)
#if WITH_HA
  // Only when Home Assistant is not as set: no room at boot, safe mode, or
  // switched on or off since boot (a restart does it). Left out otherwise.
  const char* haNote = haProblem(haWanted(*S));
  d.ha = haNote ? haNote : "";
#endif
#if WITH_THEME
  // Set when a theme was refused for lack of memory (ThemeMargin.h); the text
  // stays until the next select, install or removal of that theme.
  const String& themeRefusal = g_themeMode.refusal();
  d.themeError = themeRefusal.c_str();
#endif
#if WITH_TICKER
  // Set when the ticker is in use but its price block could not be taken
  // ("ticker: no memory"); it tries again on its next tick. Left out otherwise.
  d.tickerError = stocksProblem() ? stocksProblem() : "";
#endif

  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");
#if defined(SMALLTV_ESP8266)
  server.client().setTimeout(StatusSendTimeoutMs);
#endif
  StatusClient client;
  // An HTTP/1.0 client gets no chunked reply from the web server, so the
  // pieces go out unframed there (JsonStream.h, ChunkedSink).
  smalltv::ChunkedSink<StatusClient> sink(client, !server.requestIsHttp10());
  smalltv::PieceWriter<128> out(sink);
  smalltv::writeStatusHead(out, d);
  PlatformCrashRecord cr;   // last crash, kept in RTC memory until cleared or power-cycled
  if (platformCrashRecordGet(cr)) smalltv::writeStatusCrash(out, cr);   // the record as it is: no second copy on the stack
#if WITH_THEME
  statusFetch(out);
#endif
  statusTls(out);
#if WITH_MINER
  statusMiner(out);
#endif
#if defined(SMALLTV_ESP8266)
  statusReadings(out);
#endif
#if WITH_TICKER
  smalltv::writeStatusTickers(out, stocksCount(), statusTicker);
#endif
#if WITH_RADAR
  // Report the last poll's outcome even when older aircraft remain cached.
  smalltv::StatusRadar r;
  r.count = radarCount();          // aircraft currently retained, possibly cached
  r.error = radarError();
  r.stage = radarStageName();      // why the last poll produced what it did
  r.seenAc = radarSeenAc();        // accepted array count; reset at fetch start
  r.http = radarLastHttp();        // <0 = HTTPClient internal error
  r.tlsRx = radarTlsRx();          // chosen ESP8266 TLS buffer, including fallback
  r.parseError = radarParseError();
  if (radarLastTryMs()) { r.hasTried = true; r.triedAgo = (millis() - radarLastTryMs()) / 1000; }
  if (radarLastOkMs())  { r.hasOk = true;    r.okAgo    = (millis() - radarLastOkMs()) / 1000; }
  r.url = radarLastUrl().c_str();
  smalltv::writeStatusRadar(out, r);
#endif
#if WITH_RAIN
  smalltv::StatusRain rn;
  char rainStage[32];                // the stage name, from flash
  rn.frames = rainCount();           // frames currently on disk
  rn.error = rainError();
  rn.stale = rainStale(S->rain.pollSec, clockSynced() ? (uint32_t)time(nullptr) : 0);
  rn.stage = rainStageName(rainStage, sizeof rainStage);   // why the last poll produced what it did
  rn.http = rainLastHttp();          // <0 = HTTPClient internal error
  rn.cropK = rainCropK();            // centre crop of the last poll
  rn.generated = rainGenerated();    // unix time the server generated the set
  if (rainLastTryMs()) { rn.hasTried = true; rn.triedAgo = (millis() - rainLastTryMs()) / 1000; }
  if (rainLastOkMs())  { rn.hasOk = true;    rn.okAgo    = (millis() - rainLastOkMs()) / 1000; }
  rn.url = rainLastUrl();
  rn.drawMs = rainDrawMs();
  rn.blitMs = rainBlitMs();
  rn.citiesMs = rainCitiesMs();
  rn.decodeMs = rainDecodeMs();
  rn.smallMem = rainSmallMem();
  rn.minHeap = rainMinHeap();
  rn.minBlk = rainMinBlk();
  rn.minWhere = rainMinWhere();
  rn.fsFree = rainFsFree();
  char windStage[32];
  if (rainWindTried()) {
    rn.windTried = true;
    rn.windStage = rainWindStageName(windStage, sizeof windStage);
    rn.windHttp = rainWindHttp();
    if (rainWindOkMs()) { rn.windHasOk = true; rn.windOkAgo = (millis() - rainWindOkMs()) / 1000; }
    int16_t dir;
    float kmh;
    if (rainWindNow(*S, dir, kmh)) { rn.windDir = dir; rn.windKmh = (uint16_t)lroundf(kmh); }
  }
  smalltv::writeStatusRain(out, rn);
#endif
#if WITH_CALENDAR
  {
    smalltv::StatusCalendar cs;
    const CalState& c = calState();
    char calStage[48];
    strncpy_P(calStage, calStageName(c.stage), sizeof calStage - 1);
    calStage[sizeof calStage - 1] = 0;
    cs.stage = calStage;
    cs.error = c.error;
    calEvents(cs.shown);
    cs.http = c.http;
    cs.bytes = c.bytes;
    cs.fetchMs = c.fetchMs;
    cs.events = c.events;
    cs.unsupported = c.unsupported;
    if (c.lastTryMs) { cs.hasTried = true; cs.triedAgo = (millis() - c.lastTryMs) / 1000; }
    if (c.lastOkMs)  { cs.hasOk = true;    cs.okAgo    = (millis() - c.lastOkMs) / 1000; }
    smalltv::writeStatusCalendar(out, cs);
  }
#endif
  smalltv::writeStatusEnd(out);
  // A piece the client did not take ended the reply and gave the connection
  // up; otherwise the web server writes the last chunk (a chunked reply only:
  // an HTTP/1.0 reply just ends when the connection closes).
  if (smalltv::endReply(out, sink) && !server.requestIsHttp10()) server.sendContent("", 0);
  // The lows a crash records are not reset here: they cover the time since
  // boot or since the last crash clear, however often the status is read.
}

// Fingerprint of everything network-identity related: the WiFi list and the
// hostname. Changing any of it needs a reboot, because the connection and the
// mDNS registration are established once at boot.
static String netFingerprint(const Settings& s) {
  String f((int)s.wifiCount);
  for (uint8_t i = 0; i < s.wifiCount; i++) {
    f += '\n';
    f += s.wifi[i].ssid;
    f += '\x01';
    f += s.wifi[i].pass;
  }
  f += '\n';
  f += s.hostname;
  return f;
}

// Everything the tunnel is built from. A change here tears it down and brings
// it back up with the new settings; an unchanged save leaves a working tunnel
// alone.
static String wgFingerprint(const Settings& s) {
  String f(s.wg.enabled ? '1' : '0');
  f += s.wg.privateKey;    f += '\x01';
  f += s.wg.peerPublicKey; f += '\x01';
  f += s.wg.endpointHost;  f += '\x01';
  f += String(s.wg.endpointPort); f += '\x01';
  f += s.wg.address;       f += '\x01';
  f += s.wg.allowedIps;    f += '\x01';
  f += String(s.wg.keepalive);
  return f;
}

// A settings body that could not be parsed. Running out of heap is reported
// as that: on the ESP8266 it is the usual cause, and "bad json" sent people
// looking for a syntax error that was not there.
static void sendParseError(DeserializationError err) {
  if (err == DeserializationError::NoMemory)
    server.send(503, "application/json", "{\"ok\":false,\"error\":\"not enough memory\"}");
  else
    server.send(400, "application/json", String("{\"ok\":false,\"error\":\"bad json (") + err.c_str() + ")\"}");
}

static bool checkRotation(JsonDocument& doc) {
#if WITH_THEME
  JsonVariantConst value = doc[F("themeRotation")];
  if (value.isUnbound()) return true;
  using Error = ThemeRotation::Error;
  const auto o = value.as<JsonObjectConst>();
  String reason;
  switch (S->themeRotation.validate(o)) {
    case Error::None:
      // Reserve before mutating any settings so allocation failure cannot
      // silently turn a valid update into a partial one.
      if (o["ids"].isUnbound() || S->themeRotation.ids.reserve(o["ids"].as<JsonString>().size()))
        return true;
      sendParseError(DeserializationError::NoMemory);
      return false;
    case Error::Object: reason = F("themeRotation must be an object"); break;
    case Error::Ids: reason = F("Expected up to 16 unique, valid theme IDs separated by commas"); break;
    case Error::Flags: reason = F("enabled and sync must be booleans"); break;
    case Error::Seconds: reason = F("seconds must be an integer from 10 to 3600"); break;
    case Error::TooFew: reason = F("Select at least two themes to enable rotation"); break;
  }
  doc.clear();
  doc["ok"] = false;
  doc["error"] = reason;
  sendJson(doc, 400);
  return false;
#else
  (void)doc;
  return true;
#endif
}

static void handlePostConfig() {
  if (!requireAuth()) return;
  if (!server.hasArg("plain")) { server.send(400, "text/plain", "no body"); return; }

  // Parsing the page's full settings and building the document for the file
  // need about 7 KB of heap. On the ESP8266 that is only free with the
  // running theme released; appInvalidate() below brings it back.
  appRelease();
  JsonDocument doc;
  if (DeserializationError err = deserializeJson(doc, server.arg("plain"))) {
    sendParseError(err);
    return;
  }
  if (!checkRotation(doc)) return;

  String oldNet = netFingerprint(*S);
  String oldWg = wgFingerprint(*S);

  // The request is freed once applied, before saveSettings() builds its own
  // document: the two together do not fit on the ESP8266.
  if (!applyAndSaveSettings(*S,
        [&](Settings& settings) { settingsApplyJson(settings, doc.as<JsonObjectConst>()); doc.clear(); },
        [](const Settings& settings) { return saveSettings(settings); })) {
    server.send(500, "application/json", "{\"ok\":false,\"error\":\"could not save settings\"}");
    return;
  }

  // Live apply (no reboot needed for these)
  clockReapply(*S);         // re-arm SNTP iff the timezone changed
  appApplyBrightness();     // apply effective brightness (respects night/auto/manual)
  gfxApplyColors(*S);       // rotation, panel colour order/inversion, channel gain
  appInvalidate();          // re-init every mode + repaint (covers mode/URL/symbol changes)

  // Rebuild the tunnel when its settings changed. A save that changes nothing
  // still rebuilds while the tunnel is held after repeated crashes: that
  // re-save is the deliberate "I fixed it, try again".
  bool wgChanged = (wgFingerprint(*S) != oldWg) || wgHeld();
  bool wifiChanged = netFingerprint(*S) != oldNet;

  JsonDocument res;
  res["ok"] = true;
  res["reboot"] = wifiChanged;
#if WITH_HA
  // Switching Home Assistant on or off (filling or clearing the broker host)
  // takes effect at the next restart, when its memory is taken or given back.
  // Tell the page, so it says so; it does not restart the device by itself.
  if (const char* haNote = haProblem(haWanted(*S))) res["ha"] = haNote;
#endif
  sendJson(res);

  // After the response, not before: a browser reaching the device *through* the
  // tunnel would otherwise lose the answer to the very save that rebuilt it.
  if (wgChanged) wgReapply(*S);

  if (wifiChanged) scheduleReboot(800);
}

static void handleScan() {
  if (!requireAuth()) return;
  // A scan keeps the radio's results and the reply's document in the heap at
  // once; beside a running theme that can run the ESP8266 out of memory. It
  // has no body, so the handler frees the theme itself, after the password
  // check: a client without the password cannot blank the screen. The theme
  // keeps running when the heap has room (the request limits of appRelease()),
  // and reloads on its next frame.
  appRelease();
  int n = WiFi.scanNetworks();
  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();
  for (int i = 0; i < n && i < 25; i++) {
    JsonObject o = arr.add<JsonObject>();
    o["ssid"] = WiFi.SSID(i);
    o["rssi"] = WiFi.RSSI(i);
    o["enc"] = !platformScanIsOpen(i);
  }
  WiFi.scanDelete();
  sendJson(doc);
}

#if WITH_RAIN && RAIN_MAP_SUPPORTED
// ---- rain map file (RainMapWeb.h) -------------------------------------------
// The handlers live in RainMapWeb.cpp (host-tested); WebPortal lends them its
// guard, login and reply, and keeps the raw-body check.
static bool rainMapUploadAllowed() {
  return guardAllowed() && (!S->auth.pass.length() || loginValid(nullptr));
}
static void rainMapSendJson(JsonDocument& doc, int code) { sendJson(doc, code); }
static void rainMapSendGzip(const char* type, const uint8_t* data, size_t len) {
  server.sendHeader("Cache-Control", "no-cache");
  server.sendHeader("Content-Encoding", "gzip");
  server.send_P(200, type, (PGM_P)data, len);
}

static void handleRainMapUpload() {
  // A body that is not a multipart form has no upload object (#171).
  if (!server.uploadInProgress()) return;
  HTTPUpload& up = server.upload();
  RainMapUploadPart part;
  part.status = up.status == UPLOAD_FILE_START ? RainMapUploadPart::START
              : up.status == UPLOAD_FILE_WRITE ? RainMapUploadPart::WRITE
              : up.status == UPLOAD_FILE_END   ? RainMapUploadPart::END
                                               : RainMapUploadPart::ABORTED;
  part.buf = up.buf;
  part.size = up.currentSize;
  part.total = up.totalSize;
  part.declared = up.status == UPLOAD_FILE_START ? (size_t)max(0, server.clientContentLength()) : 0;
  rainMapWebUpload(part);
}
#elif WITH_RAIN
// A board without the map (RainMap.h) keeps only this, so the page hides it.
static void handleRainMapNone() {
  if (!requireAuth()) return;
  server.send(200, "application/json", "{\"supported\":false,\"present\":false}");
}
#endif

static void handleReboot() {
  if (!requireAuth()) return;
  server.send(200, "application/json", "{\"ok\":true}");
  scheduleReboot(400);
}

static void handleCrashClear() {
  if (!requireAuth()) return;
  platformCrashRecordClear();
  platformCrashLowsReset();   // a new record starts with new lows
  server.send(200, "application/json", "{\"ok\":true}");
}

static void handleFactory() {
  if (!requireAuth()) return;
  factoryReset(*S);
#if WITH_THEME
  themeLocationConsentOff();   // nothing keeps the old choices: no theme may send the device location until it is allowed again
#endif
  saveSettings(*S);
  server.send(200, "application/json", "{\"ok\":true}");
  scheduleReboot(400);
}

// Full settings backup: stream the persisted config.json verbatim. It includes
// the WiFi passwords — same trust domain as typing them into this page.
// With a web password set, only a logged-in browser gets here, and the export
// is the saved config.json with every secret in it. Without one anyone on the
// network could read it (#257), so the reply is the settings as
// /api/config gives them: no WiFi, AP or broker password, no WireGuard key,
// no calendar address. Importing such a file keeps the device's own secrets
// (a blank or missing secret keeps the stored one, Settings.cpp).
static void handleExport() {
  if (!requireAuth()) return;
  if (!S->auth.pass.length()) {
    appRelease();   // as in handleGetConfig(): the whole settings need ~4 KB
    JsonDocument doc;
    settingsToJson(*S, doc.to<JsonObject>(), /*includeSecrets=*/false);
    server.sendHeader("Content-Disposition", "attachment; filename=smalltv-config.json");
    sendJson(doc);
    return;
  }
  File f = LittleFS.open("/config.json", "r");
  if (!f) { server.send(404, "text/plain", "no config saved yet"); return; }
  server.sendHeader("Content-Disposition", "attachment; filename=smalltv-config.json");
  server.streamFile(f, "application/json");
  f.close();
}

// Restore a backup: apply everything, persist, reboot (WiFi/hostname may change).
static void handleImport() {
  if (!requireAuth()) return;
  if (!server.hasArg("plain")) { server.send(400, "text/plain", "no body"); return; }
  appRelease();   // as in handlePostConfig(); the reboot below restores it
  JsonDocument doc;
  if (DeserializationError err = deserializeJson(doc, server.arg("plain"))) {
    sendParseError(err);
    return;
  }
  if (!checkRotation(doc)) return;
  if (!applyAndSaveSettings(*S,
        [&](Settings& settings) { settingsApplyJson(settings, doc.as<JsonObjectConst>()); doc.clear(); },
        [](const Settings& settings) { return saveSettings(settings); })) {
    server.send(500, "application/json", "{\"ok\":false,\"error\":\"could not save settings\"}");
    return;
  }
  server.send(200, "application/json", "{\"ok\":true,\"reboot\":true}");
  scheduleReboot(800);
}

static void handleRefresh() {
  if (!requireAuth()) return;
#if WITH_TICKER
  stocksForceRefresh();
#endif
#if WITH_RAIN
  rainForceRefresh();
#endif
#if WITH_CALENDAR
  calForceRefresh();
#endif
  server.send(200, "application/json", "{\"ok\":true}");
}


#if WITH_HA
// Purge every HA screen: empties the local store + deletes /ha_screens.json,
// then deletes the broker's retained copies by publishing an empty retained
// payload per known slot — the same delete the MQTT contract defines for a
// zero-length payload. haScreensClearAll() sets the renderer dirty flag, so
// the HA mode repaints on its next tick without an explicit appInvalidate().
// Slots whose retained messages exist only on the broker (the device was
// offline when the screen was deleted) are unknowable from here and survive;
// "broker" in the reply tells the UI whether the broker side was purged at all.
static void handleHaClear() {
  if (!requireAuth()) return;
  char names[HA_MAX_SCREENS][HA_SLOT_LEN];
  uint8_t n = haScreensClearAll(names, HA_MAX_SCREENS);
  bool broker = mqttConnected();
  if (broker) {
    for (uint8_t i = 0; i < n; i++) {
      char topic[128];   // slot is <= 24 chars; hostname is a bounded String, but
                         // the compiler can't prove it — keep the buffer generous
      snprintf(topic, sizeof(topic), "smalltv/%s/screen/%s",
               S->hostname.c_str(), names[i]);
      if (!mqttPublish(topic, "", /*retained=*/true)) broker = false;
    }
  }
  JsonDocument res;
  res["ok"] = true;
  res["cleared"] = n;
  res["broker"] = broker;   // false: local purge done, broker copies may remain
  sendJson(res);
}
#endif

// Check the newest GitHub release against the running version.
static void handleCheckUpdate() {
  if (!requireAuth()) return;
  if (!FW_GITHUB_UPDATE) { server.send(200, "application/json", FW_UPDATE_OFF_CHECK_REPLY); return; }
  g_otaBusy = true;
  OtaLatest r = otaCheckLatest(*S);
  g_otaBusy = false;
  JsonDocument doc;
  JsonObject o = doc.to<JsonObject>();
  o["current"] = FW_VERSION;
  o["ok"] = r.ok;
  o["latest"] = r.tag;
  o["newer"] = r.newer;
  if (!r.ok) o["error"] = r.error;
  sendJson(doc);
}

// Trigger the self-update. The actual (blocking) download runs from the loop so
// this response returns first; on success the device reboots into the new image.
static void handleSelfUpdate() {
  if (!requireAuth()) return;
  if (!FW_GITHUB_UPDATE) { server.send(403, "application/json", FW_UPDATE_OFF_SELF_REPLY); return; }
  g_selfUpdate = true;
  g_updateMsg = "starting...";
  server.send(200, "application/json", "{\"ok\":true}");
}

// Push endpoint: the daemon POSTs the usage payload here when the device can't
// reach it (Wi-Fi client isolation). Body is the {s,sr,w,wr,st,ok} contract.
static void handleUsagePush() {
  if (!guardRequest()) return;
  if (!server.hasArg("plain")) { server.send(400, "text/plain", "no body"); return; }
#if WITH_USAGE
  bool ok = usageApply(server.arg("plain"));
#else
  bool ok = false;
#endif
  server.send(ok ? 200 : 400, "application/json",
              ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

// Prompt activity from Claude Code hooks: /api/activity?state=running|done|idle.
// A query argument rather than JSON so a hook is a single curl with no quoting.
// Behind the password like /api/notify, for the same reason.
static void handleActivity() {
  if (!requireAuth()) return;
#if WITH_USAGE
  bool ok = usageSetActivity(server.arg("state"));
#else
  bool ok = false;
#endif
  server.send(ok ? 200 : 400, "application/json",
              ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

// Attention overlay. Every field is optional and falls back to the preset named
// by "type" (itself defaulting to "info"), so the smallest useful request is
// {"label":"..."} and the largest overrides the lot:
//   {"type":"alert","title":"NAS","label":"<text>","anim":"bang",
//    "color":"#3399ff","ttl":<seconds>,"priority":0..3}
// Never persisted. Behind the password like the rest of the API: unlike the
// daemon's usage push, whatever fires these is a script of your own and can
// send credentials, and taking over the whole screen is not something to leave
// open on a device you deliberately locked.
#if WITH_NOTIFY
namespace notifyPack {
static UploadLatch latch;
static File staging;
static bool started, ended;
static size_t received, budget;
static int failure;

bool room() {
#if WITH_THEME
  return ESP.getFreeHeap() >= ThemeMode::ValidateFreeHeap &&
         platformMaxFreeBlock() >= ThemeMode::ValidateLargestBlock;
#else
  return ESP.getFreeHeap() >= 5120 && platformMaxFreeBlock() >= 1536;
#endif
}

static size_t available() {
#if defined(SMALLTV_FAMILY_ESP8266)
  FSInfo info;
  if (!LittleFS.info(info)) return 0;
  if (info.usedBytes >= info.totalBytes) return 0;
  size_t free = info.totalBytes - info.usedBytes;
  const size_t block = info.blockSize ? info.blockSize : 8192;
#else
  const size_t total = LittleFS.totalBytes(), used = LittleFS.usedBytes();
  if (used >= total) return 0;
  size_t free = total - used;
  const size_t block = 4096;
#endif
  const size_t reserve = std::max<size_t>(16384, settingsStoredSize() + 4096);
  return free <= reserve ? 0 : std::min<size_t>(MaxBytes, (free - reserve) / block * block);
}

// A request can end without UPLOAD_FILE_ABORTED or the final handler.
static void resetUpload() {
  if (started) {
    staging.close();
    if (latch.allows()) LittleFS.remove(Stage);
  }
  latch.abort();
  started = ended = false;
  received = budget = failure = 0;
}

static void upload() {
  if (!server.uploadInProgress()) return;
  HTTPUpload& part = server.upload();
  if (part.status == UPLOAD_FILE_START) {
    if (started) { failure = 400; return; }
    started = true;
    latch.start(guardAllowed() && (!S->auth.pass.length() || loginOk()));
    if (!latch.allows()) return;
    if (g_notifyMode.active() || LittleFS.exists(Path)) { failure = 409; return; }
#if WITH_THEME
    g_themeMode.release(UINT32_MAX);
#endif
    if (!room()) { failure = 503; return; }
    budget = available();
    if (budget < sizeof(Header) + 3) { failure = 507; return; }
    staging = LittleFS.open(Stage, "w");
    if (!staging) failure = 507;
    return;
  }
  if (!latch.allows() || failure) return;
  if (part.status == UPLOAD_FILE_WRITE && !ended) {
    if (part.currentSize > budget - received) { failure = 413; return; }
    if (staging.write(part.buf, part.currentSize) != part.currentSize) { failure = 507; return; }
    received += part.currentSize;
  } else if (part.status == UPLOAD_FILE_END && !ended) {
    staging.close();
    ended = true;
    if (received != part.totalSize) failure = 400;
  } else failure = 400;
}

static void setInstalled(const Header& header) {
  installed = header;
#if WITH_THEME
  themeWebStorageChanged();
#endif
}

static void finish() {
  if (!latch.allows()) {
    if (requireAuth()) server.send_P(400, "text/plain", PSTR("Expected multipart upload"));
    return;
  }
  staging.close();
  Header next;
  if (!failure && !ended) failure = 400;
  if (!failure && !room()) failure = 503;
  if (!failure && !load(Stage, next)) failure = 400;
  if (!failure && !LittleFS.rename(Stage, Path)) failure = 507;
  if (!failure) setInstalled(next);
  const int code = failure;
  resetUpload();
  if (code) server.send_P(code, "text/plain", code == 409 ? PSTR("Busy or slot occupied") :
      code == 503 ? PSTR("Low memory") : code == 507 ? PSTR("Storage full") :
      code == 413 ? PSTR("File too large") : PSTR("Invalid animation"));
  else server.send(201, "text/plain", installed.id);
}

static void removeInstalled() {
  if (!requireAuth()) return;
  if (g_notifyMode.active()) { server.send_P(409, "text/plain", PSTR("Busy")); return; }
  if (!LittleFS.remove(Path)) { server.send_P(404, "text/plain", PSTR("No animation")); return; }
  setInstalled(Header{});
  server.send_P(200, "text/plain", PSTR("Removed"));
}

static void begin() {
  LittleFS.remove(Stage);
  Header h;
  if (LittleFS.exists(Path) && load(Path, h)) installed = h;
}
}
#endif

#if WITH_NOTIFY
static void handleNotify() {
  if (!requireAuth()) return;
  if (!server.hasArg("plain")) { server.send(400, "text/plain", "no body"); return; }
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain"))) {
    server.send(400, "text/plain", "bad json");
    return;
  }
  // "state" is what the endpoint shipped with, before types existed. It named
  // the same two things "type" now does, so it is read as an alias rather than
  // a second field: scripts written against the old API keep working untouched.
  const char* type = doc["type"];
  if (!type) type = doc["state"];

  NotifyRequest r;
  r.type  = type;
  r.title = doc["title"];
  r.label = doc["label"];
  r.anim  = doc["anim"];
  r.color = doc["color"];
  r.ttlSec = doc["ttl"] | (uint32_t)0;              // 0 -> the preset's own hold
  r.prio   = doc["priority"] | (int)-1;             // <0 -> the preset's own priority

  // A full queue answers 429, not 400: it is the one failure worth retrying, and
  // a script cannot back off sensibly if it looks the same as a typo in "type".
  // No heap for the items is a third answer, 503: the request was fine and the
  // queue has room, the device was short of memory for a moment, so the same
  // request can be sent again.
  switch (g_notifyMode.request(r)) {
    case NOTIFY_REJECTED:
      server.send(400, "application/json", "{\"ok\":false,\"error\":\"bad request\"}");
      return;
    case NOTIFY_QUEUE_FULL:
      server.send(429, "application/json", "{\"ok\":false,\"error\":\"queue full\"}");
      return;
    case NOTIFY_NO_MEMORY:
      // In flash: a literal here would sit in DRAM and take back 44 of the bytes
      // the items no longer hold (the text is 40 B, 41 with its NUL, which the
      // linker pads to 44; measured on `smalltv`: RAM 46,404 B against 46,448 B).
      // PSTR is a plain string on the ESP32.
      server.send_P(503, "application/json", PSTR("{\"ok\":false,\"error\":\"notify: no memory\"}"));
      return;
    case NOTIFY_ACCEPTED:
      break;
  }

  char body[48];
  snprintf(body, sizeof(body), "{\"ok\":true,\"queued\":%u}",
           (unsigned)g_notifyMode.queued());
  server.send(200, "application/json", body);
}
#endif

// ---- OTA ------------------------------------------------------------------
#if defined(SMALLTV_FAMILY_ESP8266)
// The core's updater asks for one buffer in one piece and gives up if the
// heap has none (UpdateBuffer.h). A refused start is remembered here, so the
// final handler can say why instead of "OK" or a generic failure.
static bool g_updateRefused = false;
static uint32_t g_refusedFree = 0;
static uint32_t g_refusedBlock = 0;
#endif

// The firmware upload's guard and login, decided once at UPLOAD_FILE_START
// (see UploadLatch.h) and used by every chunk and by the final handler.
static UploadLatch g_updateLatch;
// Set when the request carried a firmware file, so that a POST without one is
// answered 400 instead of "OK" and a reboot.
static bool g_updateHadFile = false;

static void handleUpdateDone() {
  // Taken before the login check, so that a refused request does not leave the
  // flag set for the next one.
  bool hadFile = g_updateHadFile;
  g_updateHadFile = false;
  // An upload's own check at its start stands for the whole request: its Digest
  // nonce may have run out while the image streamed in, and that must not make
  // a finished upload fail. A request with no upload of its own logs in here.
  if (!g_updateLatch.finish() && !requireAuth()) return;
  if (!hadFile) {
    server.sendHeader("Connection", "close");
    server.send(400, "text/plain", "No firmware file in the request");
    return;
  }
#if defined(SMALLTV_FAMILY_ESP8266)
  if (g_updateRefused) {
    g_updateRefused = false;
    char msg[200];
    updatebuf::refusalText(msg, sizeof(msg), g_refusedFree, g_refusedBlock);
    server.sendHeader("Connection", "close");
    server.send(500, "text/plain", msg);
    return;
  }
#endif
  bool ok = !Update.hasError();
  server.sendHeader("Connection", "close");
  server.send(ok ? 200 : 500, "text/plain", ok ? "OK" : platformUpdateError().c_str());
  if (ok) scheduleReboot(1200);
}

// The upload callback runs while the body streams in, ahead of
// handleUpdateDone, so the password has to be checked here too: guarding only
// the final handler would let an unauthenticated POST write a whole image to
// flash and merely lose the 200 at the end. The guard and the login are checked
// once, at UPLOAD_FILE_START, and latched for the request: the headers cannot
// change while the body streams in, and a Digest nonce that runs out during a
// long upload must not cut it off.
static void handleUpdateUpload() {
  // A body that is not a multipart form has no upload object (#171).
  if (!server.uploadInProgress()) return;
  HTTPUpload& up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    g_updateHadFile = true;
    g_updateLatch.start(guardAllowed() && (!S->auth.pass.length() || loginValid(nullptr)));
  }
  if (!g_updateLatch.allows()) {
    if (up.status != UPLOAD_FILE_START) Update.end();
    return;
  }
  if (up.status == UPLOAD_FILE_START) {
#if defined(SMALLTV_FAMILY_ESP8266)
    WiFiUDP::stopAll();   // free UDP sockets so the OTA has max contiguous flash/heap
    g_updateRefused = false;
    // Read after stopAll(): these are the numbers Update.begin() will see.
    uint32_t freeNow = ESP.getFreeHeap();
    uint32_t blockNow = ESP.getMaxFreeBlockSize();
    if (!updatebuf::uploadCanStart(freeNow, blockNow)) {
      g_updateRefused = true;
      g_refusedFree = freeNow;
      g_refusedBlock = blockNow;
      return;
    }
#endif
    uint32_t maxSpace = (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000;
    if (!Update.begin(maxSpace)) Update.printError(Serial);
  }
#if defined(SMALLTV_FAMILY_ESP8266)
  else if (g_updateRefused) {
    // Refused at the start: nothing was begun, so the chunks, the end and
    // the abort have nothing to act on.
  }
#endif
  else if (up.status == UPLOAD_FILE_WRITE) {
    if (Update.write(up.buf, up.currentSize) != up.currentSize) Update.printError(Serial);
  } else if (up.status == UPLOAD_FILE_END) {
    if (!Update.end(true)) Update.printError(Serial);
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    Update.end();
  }
  // An abort closes the latch (the final handler does not run): nothing stays
  // open for the next request.
  if (up.status == UPLOAD_FILE_ABORTED) {
    g_updateLatch.abort();
    g_updateHadFile = false;
  }
  yield();
}

// ---- captive portal -------------------------------------------------------
static void handleNotFound() {
  if (netMode() == NET_AP) {
    // Redirect everything to the config page so the captive portal pops.
    server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString(), true);
    server.send(302, "text/plain", "");
  } else {
    server.send(404, "text/plain", "Not found");
  }
}

// ---- routes ----------------------------------------------------------------
// One table in flash, not a handler on the heap for each route (RouteTable.h,
// #254). The first row that fits a request takes it, as the first handler did.
// The theme routes are ThemeWeb.cpp's own.
static const smalltv::Route<HTTPMethod> kRoutes[] PROGMEM = {
  {"/", HTTP_GET, handleRoot, nullptr},
  {"/api/config", HTTP_GET, handleGetConfig, nullptr},
  {"/api/config", HTTP_POST, handlePostConfig, nullptr},
  {"/api/status", HTTP_GET, handleStatus, nullptr},
  {"/api/scan", HTTP_GET, handleScan, nullptr},
  {"/api/reboot", HTTP_POST, handleReboot, nullptr},
#if WITH_RAIN && RAIN_MAP_SUPPORTED
  {"/rainmap.js", HTTP_GET, rainMapWebScript, nullptr},
  {"/api/rain/map", HTTP_GET, rainMapWebGet, nullptr},
  {"/api/rain/map", HTTP_POST, rainMapWebPost, handleRainMapUpload},
  {"/api/rain/map", HTTP_DELETE, rainMapWebDelete, nullptr},
#elif WITH_RAIN
  {"/api/rain/map", HTTP_GET, handleRainMapNone, nullptr},
#endif
  {"/api/factory", HTTP_POST, handleFactory, nullptr},
  {"/api/crash/clear", HTTP_POST, handleCrashClear, nullptr},
  {"/api/refresh", HTTP_POST, handleRefresh, nullptr},
  {"/api/export", HTTP_GET, handleExport, nullptr},
  {"/api/import", HTTP_POST, handleImport, nullptr},
  {"/api/checkupdate", HTTP_GET, handleCheckUpdate, nullptr},
  {"/api/selfupdate", HTTP_POST, handleSelfUpdate, nullptr},
  {"/api/usage", HTTP_POST, handleUsagePush, nullptr},   // daemon pushes usage here
  {"/api/activity", HTTP_POST, handleActivity, nullptr}, // Claude Code hooks
#if WITH_HA
  {"/api/ha/clear", HTTP_POST, handleHaClear, nullptr},  // purge HA screens (device + broker retained)
#endif
#if WITH_NOTIFY
  {"/api/notify/install", HTTP_POST, notifyPack::finish, notifyPack::upload},
  {"/api/notify/remove", HTTP_POST, notifyPack::removeInstalled, nullptr},
  {"/api/notify", HTTP_POST, handleNotify, nullptr},     // full-screen attention overlay
#endif
  {"/update", HTTP_POST, handleUpdateDone, handleUpdateUpload},
  // Common captive-portal probe endpoints
  {"/generate_204", HTTP_ANY, handleNotFound, nullptr},
  {"/gen_204", HTTP_ANY, handleNotFound, nullptr},
  {"/hotspot-detect.html", HTTP_ANY, handleNotFound, nullptr},
  {"/connecttest.txt", HTTP_ANY, handleNotFound, nullptr},
};
static const size_t kRouteCount = sizeof kRoutes / sizeof kRoutes[0];

#if defined(SMALLTV_FAMILY_ESP8266)
// The one handler the server asks for every route of the table.
class RouteTableHandler : public esp8266webserver::RequestHandler<WiFiServer> {
 public:
  bool canHandle(HTTPMethod method, const String& uri) override {
    smalltv::Route<HTTPMethod> r;
    return smalltv::routeFind(kRoutes, kRouteCount, HTTP_ANY, method, uri.c_str(), r);
  }
  bool canUpload(const String& uri) override {
    smalltv::Route<HTTPMethod> r;
    return smalltv::routeFindUpload(kRoutes, kRouteCount, HTTP_ANY, HTTP_POST, uri.c_str(), r);
  }
  bool handle(ESP8266WebServer&, HTTPMethod method, const String& uri) override {
    smalltv::Route<HTTPMethod> r;
    if (!smalltv::routeFind(kRoutes, kRouteCount, HTTP_ANY, method, uri.c_str(), r)) return false;
    r.fn();
    return true;
  }
  void upload(ESP8266WebServer&, const String& uri, HTTPUpload&) override {
    smalltv::Route<HTTPMethod> r;
    if (smalltv::routeFindUpload(kRoutes, kRouteCount, HTTP_ANY, HTTP_POST, uri.c_str(), r)) r.ufn();
  }
};
#endif

// ---------------------------------------------------------------------------
void webPortalBegin(Settings& settings) {
  S = &settings;
#if WITH_NOTIFY
  notifyPack::begin();
#endif
#if defined(SMALLTV_FAMILY_ESP8266)
  // The Digest nonce key: fresh at every boot (and at every millis() wrap, in
  // webPortalLoop), kept in RAM only.
  drawDigestKey();
#endif

  // If the last boot ran a queued GitHub update and failed, surface why
  // (success reboots into the new image before we ever get here).
  g_updateMsg = otaTakeBootResult();

#if WITH_THEME
  themeWebBegin(server, settings, requireAuth, guardAllowed, loginOk, uploadInProgress);
#endif
#if WITH_RAIN && RAIN_MAP_SUPPORTED
  rainMapWebBegin(settings, {rainMapUploadAllowed, requireAuth, rainMapSendJson, rainMapSendGzip});
#endif
#if defined(SMALLTV_FAMILY_ESP8266)
  server.addHandler(new RouteTableHandler());
#else
  // The ESP32 has the heap for a handler a route, and its server another
  // handler interface: the same table, registered row by row.
  for (size_t i = 0; i < kRouteCount; i++) {
    if (kRoutes[i].ufn) server.on(kRoutes[i].uri, kRoutes[i].method, kRoutes[i].fn, kRoutes[i].ufn);
    else                server.on(kRoutes[i].uri, kRoutes[i].method, kRoutes[i].fn);
  }
#endif
  server.onNotFound(handleNotFound);

  // Headers the guard reads; the server drops all others.
#if defined(SMALLTV_FAMILY_ESP8266)
  server.collectHeaders("Origin", "Sec-Fetch-Site");   // variadic, keeps Authorization
#else
  static const char* kGuardHeaders[] = {"Origin", "Sec-Fetch-Site"};
  server.collectHeaders(kGuardHeaders, 2);
#endif

  server.begin();
}

void webPortalLoop() {
#if defined(SMALLTV_FAMILY_ESP8266)
  // A new Digest key when millis() wraps (49.7 days), before the next request is
  // served: the nonce's time stamp repeats after a wrap, and with the old key a
  // header sniffed earlier would open the device again.
  if (g_wrapWatch.wrapped(millis())) drawDigestKey();
#endif
  // A latch never outlives its request. One request (the upload callbacks and the
  // final handler) runs inside one handleClient() call, but the core can drop a
  // request after a finished upload part without ABORTED and without the final
  // handler (Parsing-impl.h: a read timeout in the next form field returns false,
  // CLIENT_MUST_STOP). The latch would stay open and let the next POST /update
  // through without a login. So it is closed before every call, and so are the
  // latches of the theme install and the rain map upload (#172).
#if WITH_THEME
  themeWebCloseLatch();
#endif
#if WITH_RAIN && RAIN_MAP_SUPPORTED
  rainMapWebCloseLatch();
#endif
  g_updateLatch.abort();
  server.handleClient();
#if WITH_NOTIFY
  notifyPack::resetUpload();
#endif

#if FW_GITHUB_UPDATE
  // Run the GitHub self-update outside the request handler so the browser gets its
  // response first. A build with the update off (-DFW_NO_GITHUB_UPDATE) has none
  // of this.
  if (g_selfUpdate) {
    g_selfUpdate = false;
    g_otaBusy = true;
#if defined(SMALLTV_FAMILY_ESP8266)
    // RAM-tight chip: verify there is something to install, then queue the
    // download for the next boot (otaBootUpdate in setup(), ~45 KB free) and
    // reboot. A failure there lands back in g_updateMsg via otaTakeBootResult.
    OtaLatest r = otaCheckLatest(*S);
    if (!r.ok)         g_updateMsg = "check failed: " + r.error;
    else if (!r.newer) g_updateMsg = "already up to date (" FW_VERSION ")";
    else if (otaRequestBootUpdate(r.tag.c_str())) {
      g_updateMsg = "updating...";
      scheduleReboot(400);
    } else {
      g_updateMsg = F("could not queue update (storage error)");
    }
#else
    // ESP32 targets: mbedTLS has the RAM to download in place; blocks while it
    // runs and reboots into the new image on success.
    String err = otaUpdateFromGitHub(*S);
    g_updateMsg = err.length() ? err : "updating...";
#endif
    g_otaBusy = false;
  }
#endif
}

// An upload (firmware, theme, rain map) from its first part until the client
// is dropped, a firmware write, or a GitHub check or update. Reads flags only:
// the loop watch asks it from its timer, outside the loop.
bool webPortalBusy() {
  return server.uploadInProgress() || Update.isRunning() || g_otaBusy;
}

bool webPortalRebootDue() {
  return g_reboot && (int32_t)(millis() - g_rebootAt) >= 0;
}
