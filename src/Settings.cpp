#include "Settings.h"
#include "AtomicJson.h"
#include "Platform.h"   // platformChipId() for the unique default hostname
#include "features/theme/Languages.h"
#include <LittleFS.h>
#include <ctype.h>
#include <stdlib.h>

static const char* CONFIG_PATH = "/config.json";
// Bytes in CONFIG_PATH as last read or written: what the next save needs on
// the filesystem, known without building the settings document again.
static size_t g_storedSize = 0;

// ===========================================================================
// Ticker slice
// ===========================================================================
static const char* srcToStr(uint8_t s) {
  return (s == SRC_YAHOO) ? "yahoo"
       : (s == SRC_CASH)  ? "cash"
       : (s == SRC_GHUB)  ? "github" : "webhook";
}
static uint8_t srcFromStr(const String& s) {
  return s.equalsIgnoreCase("yahoo")  ? SRC_YAHOO
       : s.equalsIgnoreCase("cash")   ? SRC_CASH
       : s.equalsIgnoreCase("github") ? SRC_GHUB : SRC_WEBHOOK;
}

void TickerSettings::setDefaults() {
  webhookUrl = "";
  range = DEFAULT_RANGE;
  points = DEFAULT_POINTS;
  pollSec = DEFAULT_POLL_SEC;
  rotateSec = DEFAULT_ROTATE_SEC;
  colorInverted = false;
  changeOnRange = true;

  showName = true;
  showPrice = true;
  showChange = true;
  showChart = true;
  showRangeLabel = true;
  showUpdatedAgo = false;
  dashboard = false;
  showPageDots = true;
  showPortfolio = true;   // only visible once a symbol has qty+cost set

  symbolCount = 0;
  for (uint8_t i = 0; i < MAX_SYMBOLS; i++) {
    symbols[i].symbol[0] = 0;
    symbols[i].name[0] = 0;
    symbols[i].source = DEFAULT_SOURCE;
    symbols[i].qty = 0;
    symbols[i].cost = 0;
  }
}

void TickerSettings::toJson(JsonObject o) const {
  o["webhookUrl"]     = webhookUrl;
  o["range"]          = range;
  o["points"]         = points;
  o["pollSec"]        = pollSec;
  o["rotateSec"]      = rotateSec;
  o["colorInverted"]  = colorInverted;
  o["changeOnRange"]  = changeOnRange;
  o["showName"]       = showName;
  o["showPrice"]      = showPrice;
  o["showChange"]     = showChange;
  o["showChart"]      = showChart;
  o["showRangeLabel"] = showRangeLabel;
  o["showUpdatedAgo"] = showUpdatedAgo;
  o["dashboard"]      = dashboard;
  o["showPageDots"]   = showPageDots;
  o["showPortfolio"]  = showPortfolio;

  JsonArray arr = o["symbols"].to<JsonArray>();
  for (uint8_t i = 0; i < symbolCount; i++) {
    JsonObject e = arr.add<JsonObject>();
    e["symbol"] = symbols[i].symbol;
    e["name"]   = symbols[i].name;
    e["source"] = srcToStr(symbols[i].source);
    e["qty"]    = symbols[i].qty;
    e["cost"]   = symbols[i].cost;
  }
}

void TickerSettings::fromJson(JsonObjectConst o) {
  // Legacy (pre-2.4) configs carried one global "source"; it becomes the
  // default for any symbol that doesn't carry its own.
  uint8_t legacySrc = DEFAULT_SOURCE;
  if (o["source"].is<const char*>()) legacySrc = srcFromStr(o["source"].as<String>());

  if (o["webhookUrl"].is<const char*>()) webhookUrl = o["webhookUrl"].as<String>();
  if (o["range"].is<const char*>())      range = o["range"].as<String>();
  if (o["points"].is<int>())             points = constrain((int)o["points"], 0, MAX_SPARK_POINTS);
  // Clamped at both ends: these land in a uint16_t, and the web UI's own
  // min/max are only advisory (the page POSTs JSON, it does not submit a form).
  if (o["pollSec"].is<int>())            pollSec = constrain((int)o["pollSec"], 10, 3600);
  if (o["rotateSec"].is<int>())          rotateSec = constrain((int)o["rotateSec"], 2, 3600);
  if (o["colorInverted"].is<bool>())     colorInverted = o["colorInverted"];
  if (o["changeOnRange"].is<bool>())     changeOnRange = o["changeOnRange"];

  if (o["showName"].is<bool>())       showName = o["showName"];
  if (o["showPrice"].is<bool>())      showPrice = o["showPrice"];
  if (o["showChange"].is<bool>())     showChange = o["showChange"];
  if (o["showChart"].is<bool>())      showChart = o["showChart"];
  if (o["showRangeLabel"].is<bool>()) showRangeLabel = o["showRangeLabel"];
  if (o["showUpdatedAgo"].is<bool>()) showUpdatedAgo = o["showUpdatedAgo"];
  if (o["dashboard"].is<bool>())      dashboard = o["dashboard"];
  if (o["showPageDots"].is<bool>())   showPageDots = o["showPageDots"];
  if (o["showPortfolio"].is<bool>())  showPortfolio = o["showPortfolio"];

  if (o["symbols"].is<JsonArrayConst>()) {
    JsonArrayConst arr = o["symbols"].as<JsonArrayConst>();
    symbolCount = 0;
    for (JsonObjectConst e : arr) {
      if (symbolCount >= MAX_SYMBOLS) break;
      const char* sym = e["symbol"] | "";
      if (!sym[0]) continue;                 // skip blank rows
      SymbolCfg& dst = symbols[symbolCount];
      strlcpy(dst.symbol, sym, MAX_SYMBOL_LEN);
      strlcpy(dst.name, e["name"] | "", MAX_NAME_LEN);
      dst.source = e["source"].is<const char*>()
                     ? srcFromStr(e["source"].as<String>()) : legacySrc;
      dst.qty  = e["qty"].as<float>();     // absent -> 0
      dst.cost = e["cost"].as<float>();
      if (dst.qty < 0)  dst.qty = 0;
      if (dst.cost < 0) dst.cost = 0;
      symbolCount++;
    }
  }
}

// ===========================================================================
// Usage slice
// ===========================================================================
void UsageSettings::setDefaults() {
  usageUrl = "";
  pollSec = DEFAULT_POLL_SEC;
  hide5h = false;
}

void UsageSettings::toJson(JsonObject o) const {
  o["usageUrl"] = usageUrl;
  o["pollSec"]  = pollSec;
  o["hide5h"]   = hide5h;
}

void UsageSettings::fromJson(JsonObjectConst o) {
  if (o["usageUrl"].is<const char*>()) usageUrl = o["usageUrl"].as<String>();
  if (o["pollSec"].is<int>())          pollSec = constrain((int)o["pollSec"], 10, 3600);
  if (o["hide5h"].is<bool>())          hide5h = o["hide5h"];
}

// ===========================================================================
// Clock / night mode slice
// ===========================================================================
static uint16_t hhmmToMin(const char* s, uint16_t fallback) {
  if (!s || !s[0]) return fallback;
  int h = 0, m = 0;
  if (sscanf(s, "%d:%d", &h, &m) != 2) return fallback;
  if (h < 0 || h > 23 || m < 0 || m > 59) return fallback;
  return (uint16_t)(h * 60 + m);
}
static String minToHhmm(uint16_t v) {
  if (v > 1439) v = 0;
  char b[6];
  snprintf(b, sizeof(b), "%02u:%02u", (unsigned)(v / 60), (unsigned)(v % 60));
  return String(b);
}

void ClockSettings::setDefaults() {
  tz            = DEFAULT_TZ_NAME;
  tzPosix       = DEFAULT_TZ_POSIX;
  lang          = "en";
  nightEnabled  = DEFAULT_NIGHT_ENABLED;
  nightStartMin = DEFAULT_NIGHT_START_MIN;
  nightEndMin   = DEFAULT_NIGHT_END_MIN;
  nightLevel    = DEFAULT_NIGHT_LEVEL;
  nightWarm     = false;
  lat = lon     = 0;
  sunEnabled    = false;
  sunLow        = 5;
  sunRise = sunSet = 60;
  sunOverlap    = 0;
}

void ClockSettings::toJson(JsonObject o) const {
  o["tz"]           = tz;
  o["tzPosix"]      = tzPosix;
  o["lang"]         = lang;
  o["nightEnabled"] = nightEnabled;
  o["nightStart"]   = minToHhmm(nightStartMin);
  o["nightEnd"]     = minToHhmm(nightEndMin);
  o["nightLevel"]   = nightLevel;
  o["nightWarm"]    = nightWarm;
  o["lat"]          = lat;
  o["lon"]          = lon;
  o["sunEnabled"]   = sunEnabled;
  o["sunLow"]       = sunLow;
  o["sunRise"]      = sunRise;
  o["sunSet"]       = sunSet;
  o["sunOverlap"]   = sunOverlap;
}

void ClockSettings::fromJson(JsonObjectConst o) {
  if (o["tz"].is<const char*>())          tz = o["tz"].as<String>();
  if (o["tzPosix"].is<const char*>())     tzPosix = o["tzPosix"].as<String>();
  if (o["lang"].is<const char*>()) {
    const char* code = o["lang"];
    if (smalltv::languageIndex(code, strlen(code)) >= 0) lang = code;   // an unknown code keeps the old one
  }
  if (o["nightEnabled"].is<bool>())       nightEnabled = o["nightEnabled"];
  if (o["nightStart"].is<const char*>())  nightStartMin = hhmmToMin(o["nightStart"], nightStartMin);
  if (o["nightEnd"].is<const char*>())    nightEndMin   = hhmmToMin(o["nightEnd"], nightEndMin);
  if (o["nightLevel"].is<int>())          nightLevel = constrain((int)o["nightLevel"], 0, 100);
  if (o["nightWarm"].is<bool>())          nightWarm = o["nightWarm"];
  if (o["lat"].is<float>() || o["lat"].is<int>()) lat = constrain(o["lat"].as<float>(), -90.0f, 90.0f);
  if (o["lon"].is<float>() || o["lon"].is<int>()) lon = constrain(o["lon"].as<float>(), -180.0f, 180.0f);
  if (o["sunEnabled"].is<bool>())         sunEnabled = o["sunEnabled"];
  if (o["sunLow"].is<int>())              sunLow = constrain((int)o["sunLow"], 0, 100);
  if (o["sunRise"].is<int>())             sunRise = constrain((int)o["sunRise"], 0, 120);
  if (o["sunSet"].is<int>())              sunSet = constrain((int)o["sunSet"], 0, 120);
  if (o["sunOverlap"].is<int>())          sunOverlap = constrain((int)o["sunOverlap"], 0, 2);
}

// ===========================================================================
// Physical button slice
// ===========================================================================
void ButtonSettings::setDefaults() {
  sensitivity = DEFAULT_BTN_SENS;
  shortAction = DEFAULT_BTN_SHORT;
  longAction  = DEFAULT_BTN_LONG;
}

void ButtonSettings::toJson(JsonObject o) const {
  o["sensitivity"] = sensitivity;
  o["shortAction"] = shortAction;
  o["longAction"]  = longAction;
}

void ButtonSettings::fromJson(JsonObjectConst o) {
  if (o["sensitivity"].is<int>()) sensitivity = constrain((int)o["sensitivity"], 50, 99);
  if (o["shortAction"].is<int>()) shortAction = constrain((int)o["shortAction"], 0, BTN_ACT_MAX);
  if (o["longAction"].is<int>())  longAction  = constrain((int)o["longAction"],  0, BTN_ACT_MAX);
}

// ===========================================================================
// Web UI password slice
// ===========================================================================
void AuthSettings::setDefaults() {
  user = DEFAULT_AUTH_USER;
  pass = "";
}

void AuthSettings::toJson(JsonObject o, bool includeSecrets) const {
  // "enabled" is no setting any more: it mirrors the password. It is still
  // written (and sent to the page) so that older firmware, which reads it, and
  // older pages treat a locked device as locked.
  o["enabled"] = pass.length() > 0;
  o["user"]    = user;
  o["passSet"] = pass.length() > 0;
  if (includeSecrets) o["pass"] = pass;
}

// One parser for the stored file, a save from the page and an import.
// A stored password is what locks the page. Rules:
//  - "removePass": true takes the password off. It is the only way to do so;
//    a blank "pass" keeps the stored one, as everywhere else in this file.
//  - "enabled": false next to a "pass" means that password was never in force
//    (older firmware let you store one with the box unticked). It is ignored,
//    so an update does not start locking a device whose owner may have
//    forgotten it. On its own, "enabled" (true or false) changes nothing: an
//    old page or script cannot unlock or lock the device with it.
//  - A password with no "enabled" key counts (a hand-edited file).
void AuthSettings::fromJson(JsonObjectConst o) {
  if (o["user"].is<const char*>()) user = o["user"].as<String>();
  if (o["removePass"].is<bool>() && o["removePass"].as<bool>()) pass = "";
  bool neverInForce = o["enabled"].is<bool>() && !o["enabled"].as<bool>();
  if (!neverInForce && o["pass"].is<const char*>()) {
    String p = o["pass"].as<String>();
    if (p.length()) pass = p;
  }
  if (user.length() >= MAX_AUTH_USER_LEN) user.remove(MAX_AUTH_USER_LEN - 1);
  if (pass.length() >= MAX_AUTH_PASS_LEN) pass.remove(MAX_AUTH_PASS_LEN - 1);
  if (!user.length()) user = DEFAULT_AUTH_USER;
}

// ===========================================================================
// WireGuard slice
// ===========================================================================
void WgSettings::setDefaults() {
  enabled = false;
  privateKey = "";
  peerPublicKey = "";
  endpointHost = "";
  endpointPort = DEFAULT_WG_PORT;
  address = "";
  allowedIps = "";
  keepalive = DEFAULT_WG_KEEPALIVE;
}

void WgSettings::toJson(JsonObject o, bool includeSecrets) const {
  o["enabled"]        = enabled;
  o["peerPublicKey"]  = peerPublicKey;
  o["endpointHost"]   = endpointHost;
  o["endpointPort"]   = endpointPort;
  o["address"]        = address;
  o["allowedIps"]     = allowedIps;
  o["keepalive"]      = keepalive;
  // The private key follows the same rule as the WiFi passwords: it reaches
  // the config file and the settings export, never the web API.
  o["privateKeySet"]  = privateKey.length() > 0;
  if (includeSecrets) o["privateKey"] = privateKey;
}

void WgSettings::fromJson(JsonObjectConst o) {
  if (o["enabled"].is<bool>())              enabled = o["enabled"];
  if (o["peerPublicKey"].is<const char*>()) peerPublicKey = o["peerPublicKey"].as<String>();
  if (o["endpointHost"].is<const char*>())  endpointHost = o["endpointHost"].as<String>();
  if (o["endpointPort"].is<int>())          endpointPort = constrain((int)o["endpointPort"], 1, 65535);
  if (o["address"].is<const char*>())       address = o["address"].as<String>();
  if (o["allowedIps"].is<const char*>())    allowedIps = o["allowedIps"].as<String>();
  if (o["keepalive"].is<int>())             keepalive = constrain((int)o["keepalive"], 0, 3600);
  // Blank keeps the stored key, so the web UI can save the rest of the form
  // without ever holding the secret. Clearing it takes a factory reset or an
  // imported config that carries a new one.
  if (o["privateKey"].is<const char*>()) {
    String p = o["privateKey"].as<String>();
    if (p.length()) privateKey = p;
  }
  if (peerPublicKey.length() >= MAX_WG_KEY_LEN)   peerPublicKey.remove(MAX_WG_KEY_LEN - 1);
  if (privateKey.length()    >= MAX_WG_KEY_LEN)   privateKey.remove(MAX_WG_KEY_LEN - 1);
  if (endpointHost.length()  >= MAX_WG_HOST_LEN)  endpointHost.remove(MAX_WG_HOST_LEN - 1);
  if (allowedIps.length()    >= MAX_WG_ALLOWED_LEN) allowedIps.remove(MAX_WG_ALLOWED_LEN - 1);
}

// ===========================================================================
// Panel colour slice
// ===========================================================================
void DisplaySettings::setDefaults() {
  colorOrder = DEFAULT_COLOR_ORDER;
  invert     = DEFAULT_COLOR_INVERT;
  rGain = gGain = bGain = DEFAULT_COLOR_GAIN;
}

void DisplaySettings::toJson(JsonObject o) const {
  o["colorOrder"] = (colorOrder == COLOR_ORDER_RGB) ? "rgb"
                  : (colorOrder == COLOR_ORDER_BGR) ? "bgr" : "auto";
  o["invert"] = invert;
  o["rGain"]  = rGain;
  o["gGain"]  = gGain;
  o["bGain"]  = bGain;
}

void DisplaySettings::fromJson(JsonObjectConst o) {
  if (o["colorOrder"].is<const char*>()) {
    String c = o["colorOrder"].as<String>();
    colorOrder = c.equalsIgnoreCase("rgb") ? COLOR_ORDER_RGB
               : c.equalsIgnoreCase("bgr") ? COLOR_ORDER_BGR : COLOR_ORDER_AUTO;
  }
  if (o["invert"].is<bool>()) invert = o["invert"];
  if (o["rGain"].is<int>()) rGain = constrain((int)o["rGain"], MIN_COLOR_GAIN, MAX_COLOR_GAIN);
  if (o["gGain"].is<int>()) gGain = constrain((int)o["gGain"], MIN_COLOR_GAIN, MAX_COLOR_GAIN);
  if (o["bGain"].is<int>()) bGain = constrain((int)o["bGain"], MIN_COLOR_GAIN, MAX_COLOR_GAIN);
}

// ===========================================================================
// Home Assistant / MQTT slice
// ===========================================================================
void HaSettings::setDefaults() {
  brokerHost = "";
  brokerPort = DEFAULT_HA_BROKER_PORT;
  brokerUser = "";
  brokerPass = "";
  dwellSec   = DEFAULT_HA_DWELL_SEC;
  carouselScreens = false;
}

void HaSettings::toJson(JsonObject o, bool includeSecrets) const {
  o["brokerHost"] = brokerHost;
  o["brokerPort"] = brokerPort;
  o["brokerUser"] = brokerUser;
  o["passSet"]    = brokerPass.length() > 0;
  if (includeSecrets) o["brokerPass"] = brokerPass;
  o["dwellSec"]   = dwellSec;
  o["carouselScreens"] = carouselScreens;
}

void HaSettings::fromJson(JsonObjectConst o) {
  if (o["brokerHost"].is<const char*>()) brokerHost = o["brokerHost"].as<String>();
  if (o["brokerPort"].is<int>())         brokerPort = constrain((int)o["brokerPort"], 1, 65535);
  if (o["brokerUser"].is<const char*>()) brokerUser = o["brokerUser"].as<String>();
  // Blank keeps the stored password, as everywhere else in this file.
  if (o["brokerPass"].is<const char*>()) {
    String p = o["brokerPass"].as<String>();
    if (p.length()) brokerPass = p;
  }
  if (o["dwellSec"].is<int>()) dwellSec = constrain((int)o["dwellSec"], HA_DWELL_MIN_SEC, HA_DWELL_MAX_SEC);
  if (o["carouselScreens"].is<bool>()) carouselScreens = o["carouselScreens"].as<bool>();
  if (brokerHost.length() >= MAX_HA_HOST_LEN) brokerHost.remove(MAX_HA_HOST_LEN - 1);
  if (brokerUser.length() >= MAX_HA_USER_LEN) brokerUser.remove(MAX_HA_USER_LEN - 1);
  if (brokerPass.length() >= MAX_HA_PASS_LEN) brokerPass.remove(MAX_HA_PASS_LEN - 1);
}

// ===========================================================================
// Radar slice
// ===========================================================================
static void writeColor(JsonObject o, const char* key, uint32_t color) {
  char hex[8];
  snprintf(hex, sizeof(hex), "#%06lx", (unsigned long)(color & 0xFFFFFF));
  o[key] = hex;
}

static void readColor(JsonVariantConst value, uint32_t& color) {
  if (!value.is<const char*>()) return;
  const char* hex = value.as<const char*>();
  bool valid = strlen(hex) == 7 && hex[0] == '#';
  for (uint8_t i = 1; valid && i < 7; i++)
    valid = isxdigit((unsigned char)hex[i]);
  if (valid) color = (uint32_t)strtoul(hex + 1, nullptr, 16);
}

void RadarSettings::setDefaults() {
  lat = DEFAULT_RADAR_LAT;
  lon = DEFAULT_RADAR_LON;
  useDevice = true;
  source = DEFAULT_RADAR_SRC;
  webhookUrl = "";
  rangeKm = DEFAULT_RADAR_RANGE_KM;
  pollSec = DEFAULT_RADAR_POLL_SEC;
  unitsMi = false;
  showLabels = true;
  showVectors = true;
  showRimDots = true;
  showMap = true;
  uiScale = 1;            // medium
  minAltFt = 0;           // show all
  markerColor = 0xFF0000;  // original red aircraft markers
  lineColor = 0x424142;    // original C_DGRAY (RGB565 0x4208)
  textColor = 0x848284;    // original C_GRAY (RGB565 0x8410)
  airportColor = 0x0082FF; // original blue airport names and diamonds
  airportCount = 0;
  for (uint8_t i = 0; i < MAX_AIRPORTS; i++) {
    airports[i].icao[0] = 0;
    airports[i].lat = airports[i].lon = 0;
  }
}

void RadarSettings::toJson(JsonObject o) const {
  o["lat"]         = lat;
  o["lon"]         = lon;
  o["useDevice"]   = useDevice;
  o["source"]      = (source == RADAR_SRC_WEBHOOK) ? "webhook"
                   : (source == RADAR_SRC_ADSBLOL) ? "adsblol" : "adsbfi";
  o["webhookUrl"]  = webhookUrl;
  o["rangeKm"]     = rangeKm;
  o["pollSec"]     = pollSec;
  o["unitsMi"]     = unitsMi;
  o["showLabels"]  = showLabels;
  o["showVectors"] = showVectors;
  o["showRimDots"] = showRimDots;
  o[F("showMap")] = showMap;
  o["uiScale"]     = uiScale;
  o["minAltFt"]    = minAltFt;
  writeColor(o, "markerColor", markerColor);
  writeColor(o, "lineColor", lineColor);
  writeColor(o, "textColor", textColor);
  writeColor(o, "airportColor", airportColor);

  JsonArray arr = o["airports"].to<JsonArray>();
  for (uint8_t i = 0; i < airportCount; i++) {
    JsonObject e = arr.add<JsonObject>();
    e["icao"] = airports[i].icao;
    e["lat"]  = airports[i].lat;
    e["lon"]  = airports[i].lon;
  }
}

void RadarSettings::fromJson(JsonObjectConst o) {
  if (o["lat"].is<float>() || o["lat"].is<int>()) lat = o["lat"].as<float>();
  if (o["lon"].is<float>() || o["lon"].is<int>()) lon = o["lon"].as<float>();
  // Files from before the device location have a home but no switch: the radar
  // keeps its own coordinates. An unset home (0/0) follows the device location.
  // The rule only applies when this object carries a home itself: a partial
  // save such as {"radar":{"rangeKm":50}} must not read the stored coordinates.
  if (o["useDevice"].is<bool>()) useDevice = o["useDevice"];
  else if ((!o["lat"].isNull() || !o["lon"].isNull()) && (lat != 0.0f || lon != 0.0f))
    useDevice = false;
  if (o["source"].is<const char*>()) {
    String src = o["source"].as<String>();
    // "direct" is the pre-2.11 name for "whichever direct feed we default to".
    // Configs written back then predate the adsb.fi Cloudflare move, so they
    // resolve to the platform default rather than pinning adsb.fi.
    if      (src.equalsIgnoreCase("webhook")) source = RADAR_SRC_WEBHOOK;
    else if (src.equalsIgnoreCase("adsblol")) source = RADAR_SRC_ADSBLOL;
    else if (src.equalsIgnoreCase("adsbfi"))  source = RADAR_SRC_ADSBFI;
    else                                      source = DEFAULT_RADAR_SRC;
  }
  if (o["webhookUrl"].is<const char*>()) webhookUrl = o["webhookUrl"].as<String>();
  if (o["rangeKm"].is<int>())    rangeKm = constrain((int)o["rangeKm"], 1, 500);
  if (o["pollSec"].is<int>())    pollSec = constrain((int)o["pollSec"], 3, 3600);
  if (o["unitsMi"].is<bool>())   unitsMi = o["unitsMi"];
  if (o["showLabels"].is<bool>())  showLabels = o["showLabels"];
  if (o["showVectors"].is<bool>()) showVectors = o["showVectors"];
  if (o["showRimDots"].is<bool>()) showRimDots = o["showRimDots"];
  if (o[F("showMap")].is<bool>()) showMap = o[F("showMap")];
  if (o["uiScale"].is<int>())      uiScale = constrain((int)o["uiScale"], 0, 2);
  if (o["minAltFt"].is<int>())     minAltFt = constrain((int)o["minAltFt"], 0, 60000);
  readColor(o["markerColor"], markerColor);
  readColor(o["lineColor"], lineColor);
  readColor(o["textColor"], textColor);
  readColor(o["airportColor"], airportColor);

  if (o["airports"].is<JsonArrayConst>()) {
    JsonArrayConst arr = o["airports"].as<JsonArrayConst>();
    airportCount = 0;
    for (JsonObjectConst e : arr) {
      if (airportCount >= MAX_AIRPORTS) break;
      const char* ic = e["icao"] | "";
      if (!ic[0]) continue;                  // skip blank rows
      Airport& dst = airports[airportCount];
      strlcpy(dst.icao, ic, MAX_ICAO_LEN);
      dst.lat = e["lat"].as<float>();
      dst.lon = e["lon"].as<float>();
      airportCount++;
    }
  }
}

// ===========================================================================
// Rain radar slice
// ===========================================================================
void RainSettings::setDefaults() {
  lat = DEFAULT_RAIN_LAT;
  lon = DEFAULT_RAIN_LON;
  useDevice = true;
  rangeKm = DEFAULT_RAIN_RANGE_KM;
  pollSec = DEFAULT_RAIN_POLL_SEC;
  animSec = DEFAULT_RAIN_ANIM_SEC;
  unitsMi = false;
  showCities = true;
  showMap = true;
  uiScale = 1;            // medium
  wind = 0;               // opt in: one more third-party request per poll
  windUnit = 0;           // as the distances: km/h, or mph with miles
}

void RainSettings::toJson(JsonObject o) const {
  o["lat"]        = lat;
  o["lon"]        = lon;
  o["useDevice"]  = useDevice;
  o["rangeKm"]    = rangeKm;
  o["pollSec"]    = pollSec;
  o[F("animSec")]    = animSec;
  o["unitsMi"]    = unitsMi;
  o[F("showCities")] = showCities;
  o[F("showMap")]    = showMap;
  o["uiScale"]    = uiScale;
  o[F("wind")]       = wind;
  o[F("windUnit")]   = windUnit;
}

void RainSettings::fromJson(JsonObjectConst o) {
  if (o["lat"].is<float>() || o["lat"].is<int>()) lat = o["lat"].as<float>();
  if (o["lon"].is<float>() || o["lon"].is<int>()) lon = o["lon"].as<float>();
  // Same rule as the plane radar: an unset home (0/0) follows the device
  // location, and a partial save must not read the stored coordinates.
  if (o["useDevice"].is<bool>()) useDevice = o["useDevice"];
  else if ((!o["lat"].isNull() || !o["lon"].isNull()) && (lat != 0.0f || lon != 0.0f))
    useDevice = false;
  if (o["rangeKm"].is<int>())    rangeKm = constrain((int)o["rangeKm"], 10, 100);
  if (o["pollSec"].is<int>())    pollSec = constrain((int)o["pollSec"], 600, 3600);   // a full fetch takes ~5-6 min
  if (o[F("animSec")].is<int>())    animSec = constrain((int)o[F("animSec")], 1, 30);
  if (o["unitsMi"].is<bool>())   unitsMi = o["unitsMi"];
  if (o[F("showCities")].is<bool>()) showCities = o[F("showCities")];
  if (o[F("showMap")].is<bool>())    showMap = o[F("showMap")];
  if (o["uiScale"].is<int>())     uiScale = constrain((int)o["uiScale"], 0, 2);
  if (o[F("wind")].is<int>())        wind = constrain((int)o[F("wind")], 0, 2);   // RAIN_WIND_*
  if (o[F("windUnit")].is<int>())    windUnit = constrain((int)o[F("windUnit")], 0, 4);   // RAIN_WUNIT_*
}

// ===========================================================================
// Calendar slice
// ===========================================================================
void CalSettings::setDefaults() {
  source = CAL_SOURCE_ICS;
  url = "";
  pollSec = DEFAULT_CAL_POLL_SEC;
  days = DEFAULT_CAL_DAYS;
  showAllDay = true;
  showLocation = true;
}

// "https://calendar.google.com/calendar/ical/..." -> "https://calendar.google.com":
// enough for the page to show which feed is set, nothing of the secret path.
static String urlOrigin(const String& u) {
  int scheme = u.indexOf("://");
  if (scheme < 0) return "";
  // Up to the path, query or fragment: a relay may carry its token in any.
  int end = -1;
  for (unsigned i = scheme + 3; i < u.length(); i++) {
    char c = u[i];
    if (c == '/' || c == '?' || c == '#') { end = (int)i; break; }
  }
  String host = end < 0 ? u : u.substring(0, end);
  int at = host.lastIndexOf('@');   // drop user:password@
  if (at > scheme) host = host.substring(0, scheme + 3) + host.substring(at + 1);
  return host;
}

void CalSettings::toJson(JsonObject o, bool includeSecrets) const {
  o[F("source")]       = source;
  o[F("urlSet")]       = url.length() > 0;
  o[F("urlHost")]      = urlOrigin(url);
  if (includeSecrets) o["url"] = url;
  o["pollSec"]         = pollSec;
  o[F("days")]         = days;
  o[F("showAllDay")]   = showAllDay;
  o[F("showLocation")] = showLocation;
}

void CalSettings::fromJson(JsonObjectConst o) {
  if (o[F("source")].is<int>()) source = constrain((int)o[F("source")], 0, 1);   // CAL_SOURCE_*
  if (o["url"].is<const char*>()) {
    String u = o["url"].as<String>();
    u.trim();
    // Blank keeps the stored address (the page never gets it back to resend).
    if (u.length() && u.length() <= CAL_URL_MAX) url = u;
  }
  if (o[F("urlClear")].is<bool>() && o[F("urlClear")].as<bool>()) url = "";
  if (o["pollSec"].is<int>())         pollSec = constrain((int)o["pollSec"], 300, 3600);
  if (o[F("days")].is<int>())         days = constrain((int)o[F("days")], 1, 60);
  if (o[F("showAllDay")].is<bool>())   showAllDay = o[F("showAllDay")];
  if (o[F("showLocation")].is<bool>()) showLocation = o[F("showLocation")];
}

// ===========================================================================
// Top-level settings
// ===========================================================================
void Settings::setDefaults() {
  wifiCount = 0;
  for (uint8_t i = 0; i < MAX_WIFI_NETS; i++) {
    wifi[i].ssid = "";
    wifi[i].pass = "";
  }
  apSsid  = DEFAULT_AP_SSID;
  apPass  = DEFAULT_AP_PASS;
  // Unique per device so several SmallTVs on one network don't collide on
  // mDNS out of the box. A hostname saved in config.json overrides this.
  hostname = String(DEFAULT_HOSTNAME) + "-" + String(platformChipId() & 0xFFFF, HEX);

  mode = DEFAULT_MODE;
  themeId = "";
#if WITH_THEME
  themeRotation = ThemeRotation();
#endif
  carouselSec = DEFAULT_CAROUSEL_SEC;
#if WITH_MINER
  carouselMiner = false;
  minerIP[0] = 0;
  minerPoll = 15;
  minerAlerts = true;
#endif
  carouselTicker = carouselUsage = carouselRadar = carouselHa = true;
  carouselRain = false;    // opt in: fetches from a third-party service, nobody gets it from an upgrade
  carouselTheme = false;   // opt in: needs an installed theme, else the slot shows an error
  carouselCalendar = false;   // opt in: needs a feed address
  httpTimeout = DEFAULT_HTTP_TIMEOUT;

  brightness = DEFAULT_BRIGHTNESS;
  autoBrightness = false;
  backlightInverted = TFT_BL_DEFAULT_INVERTED;
  rotation = 0;

  ticker.setDefaults();
  usage.setDefaults();
  radar.setDefaults();
  rain.setDefaults();
  calendar.setDefaults();
  ha.setDefaults();
  clock.setDefaults();
  display.setDefaults();
  wg.setDefaults();
  auth.setDefaults();
  button.setDefaults();
}

// ---------------------------------------------------------------------------
bool settingsBegin() {
  if (LittleFS.begin()) return true;
  // First boot on a fresh chip: format then mount.
  if (LittleFS.format() && LittleFS.begin()) return true;
  return false;
}

bool loadSettings(Settings& s) {
  s.setDefaults();
  File f = LittleFS.open(CONFIG_PATH, "r");
  if (!f) return false;
  g_storedSize = f.size();

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err) return false;

  settingsApplyJson(s, doc.as<JsonObjectConst>());
#if WITH_THEME
  doc.clear();
  s.themeRotation.relocateIds();
#endif
  return true;
}

bool saveSettings(const Settings& s) {
  JsonDocument doc;
  JsonObject root = doc.to<JsonObject>();
  settingsToJson(s, root, /*includeSecrets=*/true);

  // Never truncate the working settings when a full disk or interrupted
  // save prevents writing the replacement.
  if (!saveJsonAtomically(LittleFS, doc, CONFIG_PATH, "/config.json.tmp")) return false;
  g_storedSize = measureJson(doc);   // saveJsonAtomically() wrote exactly this
  return true;
}

void factoryReset(Settings& s) {
  LittleFS.remove(CONFIG_PATH);
  // The rain map's box is centred on the old location (RainMap.h). Removed
  // in every build: a build without rain may follow one with it.
  LittleFS.remove(RAIN_MAP_PACK_PATH);
  LittleFS.remove(RAIN_MAP_STAGE_PATH);
  LittleFS.remove(RAIN_MAP_LAYER_PATH);
  LittleFS.remove(RADAR_MAP_LAYER_PATH);
  g_storedSize = 0;
  s.setDefaults();
}

size_t settingsStoredSize() { return g_storedSize; }

// ---------------------------------------------------------------------------
void settingsToJson(const Settings& s, JsonObject root, bool includeSecrets) {
  root["hostname"]   = s.hostname;

  // WiFi networks. Passwords only reach the config file, never the web API.
  JsonArray wf = root["wifi"].to<JsonArray>();
  for (uint8_t i = 0; i < s.wifiCount; i++) {
    JsonObject e = wf.add<JsonObject>();
    e["ssid"]    = s.wifi[i].ssid;
    e["passSet"] = s.wifi[i].pass.length() > 0;
    if (includeSecrets) e["pass"] = s.wifi[i].pass;
  }
  // Legacy mirror of the primary network, kept for one release so a firmware
  // downgrade still finds its WiFi in config.json.
  root["staSsid"]    = s.wifiCount ? s.wifi[0].ssid : "";
  root["staPassSet"] = s.wifiCount && s.wifi[0].pass.length() > 0;
  root["apSsid"]     = s.apSsid;
  root["apPassSet"]  = s.apPass.length() > 0;
  if (includeSecrets) {
    root["staPass"]  = s.wifiCount ? s.wifi[0].pass : "";
    root["apPass"]   = s.apPass;
  }

  // Mode + shared HTTP/display
  root["themeId"] = s.themeId;
#if WITH_THEME
  if (s.themeRotation.ids.length() || s.themeRotation.seconds != 60 || s.themeRotation.sync)
    s.themeRotation.write(root[F("themeRotation")].to<JsonObject>());
#endif
  root["mode"]              = (s.mode == MODE_THEME)    ? "theme"
                            : (s.mode == MODE_RAIN)     ? "rain"
                            : (s.mode == MODE_CALENDAR) ? "calendar"
                            : (s.mode == MODE_RADAR)    ? "radar"
                            : (s.mode == MODE_USAGE)    ? "usage"
                            : (s.mode == MODE_HA)       ? "ha"
                            : (s.mode == MODE_CAROUSEL) ? "carousel" : "stocks";
#if WITH_MINER
  if (s.mode == MODE_MINER) root["mode"] = "miner";
  root["carouselMiner"] = s.carouselMiner;
  root["minerIP"] = s.minerIP;
  root["minerPoll"] = s.minerPoll;
  root["minerAlerts"] = s.minerAlerts;
#endif
  root["carouselSec"]       = s.carouselSec;
  root["carouselTicker"]    = s.carouselTicker;
  root["carouselUsage"]     = s.carouselUsage;
  root["carouselRadar"]     = s.carouselRadar;
  root["carouselHa"]        = s.carouselHa;
  root["carouselTheme"]     = s.carouselTheme;
  root[F("carouselRain")]      = s.carouselRain;
  root[F("carouselCalendar")]  = s.carouselCalendar;
  root["httpTimeout"]       = s.httpTimeout;
  root["brightness"]        = s.brightness;
  root["autoBrightness"]    = s.autoBrightness;
  root["backlightInverted"] = s.backlightInverted;
  root["rotation"]          = s.rotation;

  // Feature slices
  s.ticker.toJson(root["ticker"].to<JsonObject>());
  s.usage.toJson(root["usage"].to<JsonObject>());
  s.radar.toJson(root["radar"].to<JsonObject>());
  s.rain.toJson(root["rain"].to<JsonObject>());
  s.calendar.toJson(root[F("calendar")].to<JsonObject>(), includeSecrets);
  s.ha.toJson(root["ha"].to<JsonObject>(), includeSecrets);
  s.clock.toJson(root["clock"].to<JsonObject>());
  s.display.toJson(root["display"].to<JsonObject>());
  s.wg.toJson(root["wg"].to<JsonObject>(), includeSecrets);
  s.auth.toJson(root["auth"].to<JsonObject>(), includeSecrets);
  s.button.toJson(root["button"].to<JsonObject>());
}

// Apply only the keys that are present (partial update friendly). Accepts both
// the nested layout and the legacy flat layout (feature keys at the top level).
void settingsApplyJson(Settings& s, JsonObjectConst root) {
  if (root["hostname"].is<const char*>()) s.hostname = root["hostname"].as<String>();

  if (root["wifi"].is<JsonArrayConst>()) {
    // The list is authoritative when present (order = try priority, missing
    // row = deletion). A blank password keeps the stored one, matched by SSID
    // so rows survive reordering.
    WifiCred old[MAX_WIFI_NETS];
    uint8_t oldCount = s.wifiCount;
    for (uint8_t i = 0; i < oldCount; i++) old[i] = s.wifi[i];

    s.wifiCount = 0;
    for (JsonObjectConst e : root["wifi"].as<JsonArrayConst>()) {
      if (s.wifiCount >= MAX_WIFI_NETS) break;
      const char* ssid = e["ssid"] | "";
      if (!ssid[0]) continue;                // skip blank rows
      WifiCred& dst = s.wifi[s.wifiCount];
      dst.ssid = ssid;
      const char* pass = e["pass"] | "";
      dst.pass = pass;
      if (!pass[0])
        for (uint8_t i = 0; i < oldCount; i++)
          if (old[i].ssid == dst.ssid) { dst.pass = old[i].pass; break; }
      s.wifiCount++;
    }
  } else if (root["staSsid"].is<const char*>()) {
    // Legacy single-network layout (pre-2.4 config.json or an old cached web
    // page): it becomes/updates the primary network, extras stay untouched.
    String ssid = root["staSsid"].as<String>();
    if (ssid.length()) {
      s.wifi[0].ssid = ssid;
      if (root["staPass"].is<const char*>()) {
        String p = root["staPass"].as<String>();
        if (p.length() > 0) s.wifi[0].pass = p;   // blank = keep
      }
      if (s.wifiCount < 1) s.wifiCount = 1;
    }
  }
  if (root["apSsid"].is<const char*>()) s.apSsid = root["apSsid"].as<String>();
  // AP password: apply as-is when present (empty allowed => open AP).
  if (root["apPass"].is<const char*>()) s.apPass = root["apPass"].as<String>();

  if (root["mode"].is<const char*>()) {
    String m = root["mode"].as<String>();
#if WITH_MINER
    if (m.equalsIgnoreCase("miner")) s.mode = MODE_MINER;
    else
#endif
    s.mode = m.equalsIgnoreCase("theme")    ? MODE_THEME
           : m.equalsIgnoreCase("rain")     ? MODE_RAIN
           : m.equalsIgnoreCase("calendar") ? MODE_CALENDAR
           : m.equalsIgnoreCase("radar")    ? MODE_RADAR
           : m.equalsIgnoreCase("usage")    ? MODE_USAGE
           : m.equalsIgnoreCase("ha")       ? MODE_HA
           : m.equalsIgnoreCase("carousel") ? MODE_CAROUSEL
           : m.equalsIgnoreCase("stocks")   ? MODE_STOCKS
           : s.mode;   // empty or unknown: a save that names no mode keeps the stored one
  }
#if WITH_THEME
  s.themeRotation.read(root[F("themeRotation")].as<JsonObjectConst>());
#endif
  if (root["themeId"].is<const char*>()) {
    String id = root["themeId"].as<String>();
    bool valid = id.length() <= 48;
    for (size_t i = 0; i < id.length(); ++i) {
      char c = id[i];
      if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) valid = false;
    }
    if (valid) s.themeId = id;
  }
#if WITH_MINER
  if (root["carouselMiner"].is<bool>()) s.carouselMiner = root["carouselMiner"];
  if (root["minerAlerts"].is<bool>()) s.minerAlerts = root["minerAlerts"];
  if (root["minerPoll"].is<int>()) s.minerPoll = constrain(root["minerPoll"].as<int>(), 10, 300);
  if (root["minerIP"].is<const char*>()) {
    const char* ip = root["minerIP"].as<const char*>();
    if (strlen(ip) < sizeof(s.minerIP)) strlcpy(s.minerIP, ip, sizeof(s.minerIP));
  }
#endif
  if (root["carouselSec"].is<int>())      s.carouselSec = constrain((int)root["carouselSec"], 5, 3600);
  if (root["carouselTicker"].is<bool>())  s.carouselTicker = root["carouselTicker"];
  if (root["carouselUsage"].is<bool>())   s.carouselUsage = root["carouselUsage"];
  if (root["carouselRadar"].is<bool>())   s.carouselRadar = root["carouselRadar"];
  if (root["carouselHa"].is<bool>())      s.carouselHa = root["carouselHa"];
  if (root["carouselTheme"].is<bool>())   s.carouselTheme = root["carouselTheme"];
  if (root[F("carouselRain")].is<bool>())    s.carouselRain = root[F("carouselRain")];
  if (root[F("carouselCalendar")].is<bool>()) s.carouselCalendar = root[F("carouselCalendar")];

  if (root["httpTimeout"].is<int>())        s.httpTimeout = constrain((int)root["httpTimeout"], 1000, 20000);
  if (root["brightness"].is<int>())         s.brightness = constrain((int)root["brightness"], 0, 100);
  if (root["autoBrightness"].is<bool>())    s.autoBrightness = root["autoBrightness"];
  if (root["backlightInverted"].is<bool>()) s.backlightInverted = root["backlightInverted"];
  if (root["rotation"].is<int>())           s.rotation = (uint8_t)(((int)root["rotation"]) & 3);

  // Feature slices: prefer the nested object; fall back to the top level so a
  // legacy flat config.json (or a legacy POST) still applies. The old shared
  // "pollSec" thus seeds both ticker and usage cadence on first upgrade.
  JsonObjectConst t = root["ticker"].is<JsonObjectConst>() ? root["ticker"].as<JsonObjectConst>() : root;
  s.ticker.fromJson(t);
  JsonObjectConst u = root["usage"].is<JsonObjectConst>() ? root["usage"].as<JsonObjectConst>() : root;
  s.usage.fromJson(u);
  // Radar has no legacy flat layout; only apply when its nested object is present.
  if (root["radar"].is<JsonObjectConst>()) s.radar.fromJson(root["radar"].as<JsonObjectConst>());
  if (root["rain"].is<JsonObjectConst>()) s.rain.fromJson(root["rain"].as<JsonObjectConst>());
  if (root[F("calendar")].is<JsonObjectConst>()) s.calendar.fromJson(root[F("calendar")].as<JsonObjectConst>());
  // HA has no legacy flat layout either; only apply when its object is present.
  if (root["ha"].is<JsonObjectConst>()) s.ha.fromJson(root["ha"].as<JsonObjectConst>());
  if (root["clock"].is<JsonObjectConst>()) s.clock.fromJson(root["clock"].as<JsonObjectConst>());
  if (root["display"].is<JsonObjectConst>()) s.display.fromJson(root["display"].as<JsonObjectConst>());
  if (root["wg"].is<JsonObjectConst>()) s.wg.fromJson(root["wg"].as<JsonObjectConst>());
  if (root["auth"].is<JsonObjectConst>()) s.auth.fromJson(root["auth"].as<JsonObjectConst>());
  if (root["button"].is<JsonObjectConst>()) s.button.fromJson(root["button"].as<JsonObjectConst>());

  // The sun schedule and the light sensor each pick the brightness alone: not
  // both. Whichever this save turned on wins; if both arrive on (or both were
  // already stored), the sun schedule wins.
  if (s.autoBrightness && s.clock.sunEnabled) {
    JsonObjectConst c = root["clock"].as<JsonObjectConst>();
    bool autoNew = root["autoBrightness"].is<bool>() && root["autoBrightness"].as<bool>();
    bool sunNew = c["sunEnabled"].is<bool>() && c["sunEnabled"].as<bool>();
    if (autoNew && !sunNew) s.clock.sunEnabled = false;
    else s.autoBrightness = false;
  }
}
