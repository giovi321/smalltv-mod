// Settings.h — persisted configuration (LittleFS /config.json)
//
// Layout is segmented per feature: shared device/network fields live at the top
// level, and each feature owns a nested settings slice (ticker / usage / radar).
// config.json mirrors this: { ..shared.., "ticker":{...}, "usage":{...} }.
// The JSON reader also still accepts the old flat layout, so a device upgrading
// from the pre-segmentation firmware keeps its WiFi + symbols; the next save
// rewrites it nested.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include "config.h"
#if WITH_THEME
#include "features/theme/ThemeRotation.h"
#endif

struct SymbolCfg {
  char    symbol[MAX_SYMBOL_LEN];
  char    name[MAX_NAME_LEN];
  uint8_t source;     // SRC_* per ticker (see config.h)
  float   qty;        // position size; 0 = not a position
  float   cost;       // cost basis per unit, in the instrument's currency
};

// A home-area airport marker (radar feature), configured in the web UI.
struct Airport {
  char  icao[MAX_ICAO_LEN];
  float lat, lon;
};

// One saved WiFi station network. The device keeps up to MAX_WIFI_NETS and
// joins the strongest visible one at boot (hidden SSIDs are tried last).
struct WifiCred {
  String ssid;
  String pass;
};

// ---- Ticker (stock/crypto) feature slice ----------------------------------
// The data source is per symbol (SymbolCfg.source); webhookUrl is shared by
// every symbol whose source is SRC_WEBHOOK.
struct TickerSettings {
  String   webhookUrl;    // custom webhook base URL (used by webhook symbols)
  String   range;         // chart timeframe token (e.g. "1d", "5d", "1mo", "1y")
  uint16_t points;        // sparkline points requested
  uint16_t pollSec;       // refresh period
  uint16_t rotateSec;     // per-symbol on-screen time
  bool     colorInverted; // false: up=green/down=red ; true: swapped
  bool     changeOnRange; // true: change/% over the chart timeframe; false: provider's 1-day change

  // What to show
  bool showName;
  bool showPrice;
  bool showChange;
  bool showChart;
  bool showRangeLabel;
  bool showUpdatedAgo;
  bool dashboard;
  bool showPageDots;
  bool showPortfolio;   // P/L line on position tickers + portfolio summary page

  SymbolCfg symbols[MAX_SYMBOLS];
  uint8_t   symbolCount;

  void setDefaults();
  void toJson(JsonObject o) const;
  void fromJson(JsonObjectConst o);   // applies only the keys present
};

// ---- Claude usage feature slice -------------------------------------------
struct UsageSettings {
  String   usageUrl;      // daemon HTTP endpoint, e.g. http://192.168.1.10:8787/
  uint16_t pollSec;       // refresh period
  bool     hide5h;        // drop the 5-hour card, show only the 7-day one

  void setDefaults();
  void toJson(JsonObject o) const;
  void fromJson(JsonObjectConst o);
};

// ---- Clock / night mode slice (device-wide) --------------------------------
struct ClockSettings {
  String   tz;            // IANA display name, e.g. "Europe/Rome" (UI round-trip)
  String   tzPosix;       // POSIX TZ rule the device feeds SNTP
  String   lang;          // device language code (en, pt, es, fr, de, it); picks the names theme clocks show
  bool     nightEnabled;  // dim/blank on a nightly schedule
  uint16_t nightStartMin; // minutes since local midnight (0..1439)
  uint16_t nightEndMin;
  uint8_t  nightLevel;    // 0..100, 0 = backlight off
  bool     nightWarm;     // warm tint while night mode is active (WarmGamma.h)
  // Device-wide location (0,0 = not set). The sun schedule and, by default,
  // the radar use it.
  float    lat, lon;
  // Brightness that follows sunrise and sunset (see SunTimes.h)
  bool     sunEnabled;
  uint8_t  sunLow;        // 0..100 %, brightness at night (0 = off)
  uint8_t  sunRise;       // sunrise fade, 0..120 minutes
  uint8_t  sunSet;        // sunset fade, 0..120 minutes
  uint8_t  sunOverlap;    // with night mode: 0 night first, 1 sun first, 2 darker

  void setDefaults();
  void toJson(JsonObject o) const;
  void fromJson(JsonObjectConst o);
};

// ---- Web UI password slice (device-wide) -----------------------------------
// Off by default: the settings page is open on the LAN, as it always was.
// A stored password is what locks it: every page and every API endpoint is then
// behind HTTP digest auth, with the exceptions listed in WebPortal.cpp. There is
// no separate on/off switch. Like the other secrets here, the password reaches
// the config file and the settings export, never the web API.
struct AuthSettings {
  String user;
  String pass;

  void setDefaults();
  void toJson(JsonObject o, bool includeSecrets) const;
  void fromJson(JsonObjectConst o);
};

// ---- WireGuard slice (device-wide) -----------------------------------------
// One tunnel, one peer. Only reaches the wire on builds that compile the client
// in (the ESP32-C2); elsewhere the settings persist but nothing uses them.
// Unlike the other slices this one owns a secret, so toJson takes the same
// includeSecrets flag the top level uses.
struct WgSettings {
  bool     enabled;
  String   privateKey;      // this device's key, never leaves the config file
  String   peerPublicKey;   // the server's public key
  String   endpointHost;    // hostname or IP of the peer
  uint16_t endpointPort;
  String   address;         // this device inside the tunnel, e.g. "10.6.0.12/32"
  String   allowedIps;      // what to route into the tunnel, e.g. "10.6.0.0/24"
  uint16_t keepalive;       // seconds between keepalives; 0 = off

  void setDefaults();
  void toJson(JsonObject o, bool includeSecrets) const;
  void fromJson(JsonObjectConst o);
};

// ---- Panel colour slice (device-wide) --------------------------------------
// Same firmware, different panels: the SmallTV variants and even units of one
// variant render the same RGB565 value differently, and a few have red and blue
// swapped in the controller. These settings correct that per device.
struct DisplaySettings {
  uint8_t colorOrder;   // COLOR_ORDER_AUTO / _RGB / _BGR (auto = board default)
  bool    invert;       // flip the panel's inversion bit (washed-out / negative panels)
  uint8_t rGain;        // per-channel gain in percent, 50..150, 100 = untouched
  uint8_t gGain;
  uint8_t bGain;

  void setDefaults();
  void toJson(JsonObject o) const;
  void fromJson(JsonObjectConst o);
};

// ---- Home Assistant / MQTT feature slice -----------------------------------
// The LAN broker the device connects to for HA screens (features/ha). Plain
// TCP, no TLS. brokerPass follows the same rule as the other secrets here: it
// reaches the config file and the settings export, never the web API.
struct HaSettings {
  String   brokerHost;    // MQTT broker hostname or IP; empty = feature off
  uint16_t brokerPort;
  String   brokerUser;    // optional
  String   brokerPass;    // optional secret
  uint16_t dwellSec;      // per-screen time in the HA rotation
  bool     carouselScreens; // MODE_CAROUSEL: each live screen gets its own carousel slice

  void setDefaults();
  void toJson(JsonObject o, bool includeSecrets) const;
  void fromJson(JsonObjectConst o);
};

// ---- Plane radar feature slice --------------------------------------------
struct RadarSettings {
  float    lat;           // home latitude  (0,0 = not set yet)
  float    lon;           // home longitude
  bool     useDevice;     // true: use the device location (clock settings)
  uint8_t  source;        // RADAR_SRC_ADSBFI, RADAR_SRC_ADSBLOL or RADAR_SRC_WEBHOOK
  String   webhookUrl;    // LAN proxy base URL (when source=webhook)
  uint16_t rangeKm;       // outer ring radius
  uint16_t pollSec;       // refresh period
  bool     unitsMi;       // show distances in miles instead of km

  bool     showLabels;    // callsign + altitude next to each aircraft
  bool     showVectors;   // speed/heading vector line
  bool     showRimDots;   // aircraft beyond the ring as bearing dots on the rim
  bool     showMap;       // the rain map file under the radar (ESP32, map uploaded from the Rain tab)
  uint8_t  uiScale;       // marker/text size: 0 = small, 1 = medium, 2 = large
  uint16_t minAltFt;      // hide aircraft below this altitude (ft); 0 = show all
  uint32_t markerColor;   // RGB888 color for aircraft symbols and rim dots
  uint32_t lineColor;     // RGB888 color for rings and crosshairs
  uint32_t textColor;     // RGB888 color for aircraft info, compass, and corner labels
  uint32_t airportColor;  // RGB888 color for airport names and diamonds

  Airport airports[MAX_AIRPORTS];
  uint8_t airportCount;

  void setDefaults();
  void toJson(JsonObject o) const;
  void fromJson(JsonObjectConst o);
};

// ---- Rain radar feature slice ----------------------------------------------
struct RainSettings {
  float    lat;           // home latitude  (0,0 = not set yet)
  float    lon;           // home longitude
  bool     useDevice;     // true: use the device location (clock settings)
  uint16_t rangeKm;       // outer ring radius
  uint16_t pollSec;       // refresh period (frame set download)
  uint16_t animSec;       // per-frame on-screen time in the loop
  bool     unitsMi;       // show distances in miles instead of km
  bool     showCities;    // nearby cities as reference dots
  bool     showMap;       // land, sea, coast and borders under the radar (map file uploaded from the Rain tab)
  uint8_t  uiScale;       // text/city marker size: 0 = small, 1 = medium, 2 = large
  uint8_t  wind;          // wind arrow: RAIN_WIND_OFF, _CLOUDS (850 hPa) or _GROUND (10 m)
  uint8_t  windUnit;      // wind speed unit: RAIN_WUNIT_AUTO (follows unitsMi), _KMH, _MPH, _KN, _MS

  void setDefaults();
  void toJson(JsonObject o) const;
  void fromJson(JsonObjectConst o);
};

// ---- Calendar feature slice ------------------------------------------------
// The feed address is a secret (a Google "secret address" reads the whole
// calendar): like the passwords it reaches the config file only; the web API
// gets urlSet and urlHost. A blank url in a save keeps the stored one;
// urlClear removes it.
struct CalSettings {
  uint8_t  source;        // CAL_SOURCE_ICS or CAL_SOURCE_WEBHOOK
  String   url;           // feed or webhook address (http(s):// or webcal://)
  uint16_t pollSec;       // refresh period
  uint8_t  days;          // look this many days ahead (1..60)
  bool     showAllDay;    // all-day events (holidays, birthdays) count too
  bool     showLocation;  // the next event's LOCATION under its time

  void setDefaults();
  void toJson(JsonObject o, bool includeSecrets) const;
  void fromJson(JsonObjectConst o);
};

// ---- Physical button slice (device-wide) -----------------------------------
// Only acted on where BTN_PIN exists, but the fields persist everywhere so a
// config export/import round-trips across boards. sensitivity is the touch press
// threshold as a percent of the idle baseline; shortAction/longAction are BTN_ACT_*.
struct ButtonSettings {
  uint8_t sensitivity;   // press when touchRead < baseline * sensitivity/100 (50..99)
  uint8_t shortAction;   // BTN_ACT_*
  uint8_t longAction;    // BTN_ACT_*

  void setDefaults();
  void toJson(JsonObject o) const;
  void fromJson(JsonObjectConst o);
};

// ---- Top-level settings ----------------------------------------------------
struct Settings {
  // --- WiFi station networks (the device joins one of these) ---
  WifiCred wifi[MAX_WIFI_NETS];
  uint8_t  wifiCount;

  // --- Access point (config / fallback hotspot) ---
  String apSsid;
  String apPass;        // empty => open network
  String hostname;      // mDNS name => http://<hostname>.local

  // --- Active feature ---
#if WITH_THEME
  ThemeRotation themeRotation;
#endif
  String themeId;       // installed .stheme ID; empty until selected
  uint8_t mode;         // MODE_STOCKS / MODE_USAGE / MODE_RADAR / MODE_CAROUSEL / MODE_HA

  // --- Carousel (mode == MODE_CAROUSEL): dwell + which features rotate ---
  uint16_t carouselSec;
#if WITH_MINER
  bool carouselMiner;
  char minerIP[16];
  uint16_t minerPoll;
  bool minerAlerts;
#endif
  bool carouselTicker, carouselUsage, carouselRadar, carouselHa, carouselTheme, carouselRain, carouselCalendar;

  // --- Shared HTTP / display ---
  uint16_t httpTimeout; // ms
  uint8_t  brightness;        // 0..100 %
  bool     autoBrightness;    // use LDR on A0
  bool     backlightInverted; // active-low backlight
  uint8_t  rotation;          // 0..3 screen orientation

  // --- Feature slices ---
  TickerSettings  ticker;
  UsageSettings   usage;
  RadarSettings   radar;
  RainSettings    rain;
  CalSettings     calendar;
  HaSettings      ha;        // MQTT broker for HA screens
  ClockSettings   clock;
  DisplaySettings display;   // panel colour correction
  WgSettings      wg;        // WireGuard tunnel (ESP32 targets)
  AuthSettings    auth;      // optional web UI password
  ButtonSettings  button;    // physical button behaviour (boards with BTN_PIN)

  void setDefaults();
};

// The radar's home: the device location unless the radar has its own.
inline float radarLat(const Settings& s) { return s.radar.useDevice ? s.clock.lat : s.radar.lat; }
inline float radarLon(const Settings& s) { return s.radar.useDevice ? s.clock.lon : s.radar.lon; }
inline float rainLat(const Settings& s) { return s.rain.useDevice ? s.clock.lat : s.rain.lat; }
inline float rainLon(const Settings& s) { return s.rain.useDevice ? s.clock.lon : s.rain.lon; }

// Persistence
bool settingsBegin();                       // mount LittleFS
bool loadSettings(Settings& s);             // false => defaults applied
bool saveSettings(const Settings& s);
void factoryReset(Settings& s);             // wipe file + defaults
size_t settingsStoredSize();                // bytes of the last load or save

// JSON <-> struct. `includeSecrets=false` masks passwords for the web API.
void settingsToJson(const Settings& s, JsonObject root, bool includeSecrets);
void settingsApplyJson(Settings& s, JsonObjectConst root); // partial update allowed
