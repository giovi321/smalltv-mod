// config.h — compile-time constants for smalltv-mod
//
// Hardware: three board variants, all a 1.54" 240x240 ST7789 IPS panel:
//   - Original GeekMagic SmallTV: ESP-12F (ESP8266)      [board_esp8266.h]
//   - Knockoff SmallTV:           ESP32-C2 / ESP8684      [board_esp32c2.h]
//   - NMMiner NM-TV-154:          classic ESP32 (WROOM-32E) [board_esp32.h]
// The board-specific pin map + panel quirks live in the board headers, selected
// below by the build-time target macro. Everything else here is shared.
#pragma once
#include "Target.h"

// ---------------------------------------------------------------------------
// Firmware identity
// ---------------------------------------------------------------------------
#define FW_NAME     "smalltv-mod"
#define FW_VERSION  "3.26.1"
// The standard ESP8266 image has limited flash headroom.
#ifndef WITH_MINER
#if defined(SMALLTV_LEAN) || defined(SMALLTV_FAMILY_ESP32)
#define WITH_MINER 1
#else
#define WITH_MINER 0
#endif
#endif

// Project / update references (shown in the web UI; used by the GitHub self-update)
#define REPO_URL      "https://github.com/giovi321/smalltv-mod"
#define REPO_OWNER    "giovi321"
#define REPO_NAME     "smalltv-mod"
// Release asset the GitHub self-updater pulls, and the short variant name shown
// in the web UI. One app image per target, plus a second one for the two boards
// that ship a stripped or extended build of the same hardware: the ESP8266
// (standard and lean) and the NM-TV-154 (with and without the WireGuard
// client). The two ESP8684 boards wire the display differently, so each has
// its own image as well (c2 and c2-sdc2). A device keeps its own variant
// across a self-update instead of silently gaining or losing features, or
// losing its screen.
//
// Order matters: this is an #if defined() chain. SMALLTV_C2_SDC2 is defined
// alongside SMALLTV_ESP32C2, and SMALLTV_ESP32_PRO and SMALLTV_ESP32_WG
// alongside SMALLTV_ESP32, rather than instead of them, so they have to be
// tested first or they fall into the plain case and the device self-updates
// itself onto the wrong image.
#if defined(SMALLTV_C2_SDC2)
  #define UPDATE_ASSET "smalltv-mod-firmware-c2-sdc2.bin"
  #define FW_VARIANT   "c2-sdc2"
#elif defined(SMALLTV_ESP32C2)
  #define UPDATE_ASSET "smalltv-mod-firmware-c2.bin"
  #define FW_VARIANT   "c2"
#elif defined(SMALLTV_ESP32_PRO)
  #define UPDATE_ASSET "smalltv-mod-firmware-esp32-pro.bin"
  #define FW_VARIANT   "esp32-pro"
#elif defined(SMALLTV_ESP32_WG)
  #define UPDATE_ASSET "smalltv-mod-firmware-esp32-wg.bin"
  #define FW_VARIANT   "esp32-wg"
#elif defined(SMALLTV_ESP32)
  #define UPDATE_ASSET "smalltv-mod-firmware-esp32.bin"
  #define FW_VARIANT   "esp32"
#elif defined(SMALLTV_LEAN)
  #define UPDATE_ASSET "smalltv-mod-firmware-lean.bin"
  #define FW_VARIANT   "esp8266-lean"
#else
  #define UPDATE_ASSET "smalltv-mod-firmware.bin"
  #define FW_VARIANT   "esp8266"
#endif
#define GH_API_HOST   "api.github.com"
#define DAEMON_URL    "https://github.com/giovi321/clawdmeter-daemon"

// ---------------------------------------------------------------------------
// Display wiring + panel quirks — board-specific, pulled from the right header.
// Provides TFT_SCLK/MOSI/DC/RST/CS/BL, TFT_BGR, TFT_BL_DEFAULT_INVERTED,
// HAS_LDR/LDR_PIN/ADC_MAX. Both panels are 1.54" 240x240 ST7789 IPS.
// ---------------------------------------------------------------------------
#if defined(SMALLTV_ESP32C2)
  #include "board_esp32c2.h"
#elif defined(SMALLTV_ESP32_PRO)
  #include "board_esp32_pro.h"
#elif defined(SMALLTV_ESP32)
  #include "board_esp32.h"
#else
  #include "board_esp8266.h"
#endif

#define TFT_WIDTH  240
#define TFT_HEIGHT 240

// Panel RAM offsets per rotation pair (Arduino_GFX: offset1 -> rotation 0/1,
// offset2 -> rotation 2/3). The ST7789(V) is a 240x320 controller but the
// 1.54" glass only wires RAM rows 0-239, leaving an 80-row dead band. With
// the MADCTL MY bit set (rotation 2/3) the scan direction reverses into that
// dead band, so the row offset must jump to 80 or the image slides 80 px off
// the glass (content pushed to the top at 180°). #ifndef so a board header
// can override if a variant turns up with a 240x280 panel (would need 40).
#ifndef TFT_COL_OFFSET1
#define TFT_COL_OFFSET1 0
#endif
#ifndef TFT_ROW_OFFSET1
#define TFT_ROW_OFFSET1 0
#endif
#ifndef TFT_COL_OFFSET2
#define TFT_COL_OFFSET2 0
#endif
#ifndef TFT_ROW_OFFSET2
#define TFT_ROW_OFFSET2 80
#endif

// ---------------------------------------------------------------------------
// Limits (bound RAM usage on the ESP8266)
// ---------------------------------------------------------------------------
#define MAX_SYMBOLS       8    // max tickers in the rotation
#define MAX_SYMBOL_LEN   24    // e.g. "BTC-USD", cash.ch key "123456789-246-333"
#define MAX_WIFI_NETS     4    // saved WiFi networks; strongest visible wins at boot
#define MAX_NAME_LEN     20    // friendly name shown on screen
#define MAX_SPARK_POINTS 60    // sparkline samples kept per symbol
#define MAX_URL_LEN     200    // webhook base URL

// ---------------------------------------------------------------------------
// Web UI password (off by default). Digest auth, so the password itself is
// never sent over the wire even though the UI is plain HTTP.
// ---------------------------------------------------------------------------
#define MAX_AUTH_USER_LEN 32
#define MAX_AUTH_PASS_LEN 64
#define DEFAULT_AUTH_USER "admin"
#define AUTH_REALM        "SmallTV"

// ---------------------------------------------------------------------------
// WireGuard client. Compiled only where the image has room for it: see
// SMALLTV_WIREGUARD in platformio.ini, which sets it for the ESP32-C2, the 8 MB
// SmallTV Pro, and smalltv_esp32_wg, the second NM-TV-154 image. Reaches the
// device from outside the LAN without forwarding its plain-HTTP port to the
// internet. The ESP8266 has neither the flash nor the heap for it.
//
// The field sizes below are compiled unconditionally, and Settings still reads
// and writes the wg block whether or not the client is in the image. That is
// deliberate: it lets an NM-TV-154 move between the esp32 and esp32-wg images
// without losing a tunnel configuration it already had.
// ---------------------------------------------------------------------------
#define MAX_WG_KEY_LEN    48   // base64 x25519 key is 44 chars + NUL, with headroom
#define MAX_WG_HOST_LEN   64   // endpoint hostname or IP
#define MAX_WG_ADDR_LEN   24   // tunnel address without the prefix
#define MAX_WG_ALLOWED_LEN 80  // comma-separated allowed-IPs list
#define DEFAULT_WG_PORT        51820
#define DEFAULT_WG_KEEPALIVE      25   // seconds; 0 = off. 25 survives most NATs

// ---------------------------------------------------------------------------
// Display mode — what the device shows
//   0 = stock / crypto ticker (per-symbol source, see SRC_* below)
//   1 = Claude usage meter (mascot + 5h/7d usage bars, fed by the daemon/)
//   2 = plane radar
//   3 = carousel: rotate through the ticked features on a timer
// ---------------------------------------------------------------------------
#define MODE_STOCKS    0
#define MODE_USAGE     1
#define MODE_RADAR     2
#define MODE_CAROUSEL  3
#define MODE_NOTIFY    4             // transient overlay: armed over HTTP, never persisted
#define MODE_THEME     6             // declarative installed clock faces
#define MODE_HA        5             // Home Assistant screens pushed over MQTT
#define MODE_RAIN      7             // live rain radar (RainViewer)
#define MODE_MINER     9             // local AxeOS miner statistics and block alerts
#define MODE_CALENDAR  8             // next events of an iCalendar feed or webhook
#define DEFAULT_MODE MODE_STOCKS
#define DEFAULT_CAROUSEL_SEC 30      // per-mode dwell in carousel

// ---------------------------------------------------------------------------
// Physical button (boards that define BTN_PIN). Short and long press each run
// a configurable action, and the touch sensitivity is adjustable in the web UI.
// The values here are the first-boot defaults.
// ---------------------------------------------------------------------------
#define BTN_ACT_NONE       0   // do nothing
#define BTN_ACT_SCREEN_OFF 1   // blink the backlight off for ~1 s
#define BTN_ACT_HOME       2   // jump to the first page and resume the carousel
#define BTN_ACT_NEXT       3   // next page, and pause the carousel auto-rotation
#define BTN_ACT_NETINFO    4   // show the network / IP screen briefly
#define BTN_ACT_WAKE       5   // wake the screen to normal brightness briefly (e.g. from night mode)
#define BTN_ACT_ACK        6   // acknowledge the active notification (expire it now)
#define BTN_ACT_MAX        BTN_ACT_ACK

#define BTN_LONG_MS       1000 // held this long: a long press, run then, while still held
#define BTN_INFO_MS       4000 // how long the network-info screen stays up
#define BTN_WAKE_MS       5000 // how long a wake press keeps the screen lit
#define BTN_CONFIRM          3 // consecutive agreeing samples required to flip state
#define BTN_SAMPLE_MS       30 // the button task reads the pad this often (one read: see ButtonDebounce.h)
#define BTN_QUEUE_LEN        4 // presses waiting for the loop to run their actions
#define BTN_TASK_STACK    2048 // bytes
#define BTN_TASK_PRIO        2 // above the Arduino loop task (1)

#ifdef BTN_TOUCH_RATIO
#define DEFAULT_BTN_SENS   BTN_TOUCH_RATIO  // press when touchRead < baseline * sens/100
#else
#define DEFAULT_BTN_SENS   85
#endif
#define DEFAULT_BTN_SHORT  BTN_ACT_NEXT
#define DEFAULT_BTN_LONG   BTN_ACT_NETINFO

// Full-screen attention overlay (POST /api/notify), in seconds.
#define NOTIFY_TTL_DEFAULT_SEC  20
#define NOTIFY_TTL_MIN_SEC       2
#define NOTIFY_TTL_MAX_SEC     120

// Pending overlays wait in a fixed-size queue rather than overwriting each other,
// so a burst shows every event in turn instead of only the last one. Depth and
// label length are the whole RAM cost of the feature and the ESP8266 pays for
// them out of the same 80 KB arena as the heap, so it gets the smaller pair:
// 2 x 64 B of label against 4 x 112 B here.
#if defined(SMALLTV_FAMILY_ESP32)
#define NOTIFY_QUEUE_DEPTH       4
#define NOTIFY_LABEL_MAX        96
#else
#define NOTIFY_QUEUE_DEPTH       2
#define NOTIFY_LABEL_MAX        48
#endif
#define NOTIFY_TITLE_MAX        20   // the word above the label, one panel line

// Priority decides queue order and pre-emption: a strictly higher one jumps the
// queue and takes the panel from whatever is on it. Values are what the API's
// "priority" field accepts, so they are part of the contract.
#define NOTIFY_PRIO_LOW          0
#define NOTIFY_PRIO_MED          1
#define NOTIFY_PRIO_HIGH         2
#define NOTIFY_PRIO_MAX          3

// Marquee for labels wider than the panel: pixels per step and step interval.
// A character is GFX_FONT_W * NOTIFY_LABEL_SIZE = 12 px wide, so 4 px every
// 40 ms is 100 px/s, or 120 ms per character. At that speed a 90-character
// label (1108 px including the gap) takes about 11 s for one pass, so the
// default 20 s hold shows it just under twice. Half this speed did not finish a
// single pass within the default hold. The step is what changed, not the
// interval: the band is redrawn at the same 25 Hz as before.
#define NOTIFY_SCROLL_STEP_PX    4
#define NOTIFY_SCROLL_MS        40
#define NOTIFY_SCROLL_GAP_PX    28   // blank run between the end and the repeat
#define NOTIFY_SCROLL_PAUSE_MS 900   // hold at the start before scrolling begins

// ---------------------------------------------------------------------------
// Home Assistant screens (MODE_HA, features/ha): full screens pushed over MQTT
// as retained JSON draw lists, one per slot, on smalltv/<hostname>/screen/<slot>.
// The C2 counts as an ESP32 here (the docs group them); the ESP8266 column of
// the limits table is for the original GeekMagic unit only, where heap is the
// binding constraint. MQTT_MAX_PACKET_SIZE is NOT set here: it has to reach
// PubSubClient's own translation units, so it is a -D in each env's
// build_flags in platformio.ini (2048 on the ESP32 family, 768 on ESP8266).
// ---------------------------------------------------------------------------
#if defined(SMALLTV_FAMILY_ESP32)
  #define HA_MAX_SCREENS   8      // slots kept; carousel order = slot name order
  #define HA_MAX_PRIMS     48     // draw primitives kept per screen
  #define HA_TEXT_POOL     2048   // per-screen pool backing the text primitives
  #define HA_BITMAP_POOL   2048   // per-screen pool of decoded 1-bit bitmap bytes
  #define HA_BITMAP_MAX_DIM 48    // bitmap w/h cap: one bitmap is <= 288 B
#else
  #define HA_MAX_SCREENS   4
  #define HA_MAX_PRIMS     24
  #define HA_TEXT_POOL     512    // the 768 B MQTT payload bounds text anyway
  #define HA_BITMAP_POOL   512
  #define HA_BITMAP_MAX_DIM 32    // one bitmap is <= 128 B (256 hex chars)
#endif
#define HA_MAX_TEXT        65     // one text value: 64 chars + NUL
#define HA_SLOT_LEN        25     // slot (topic suffix) cap: 24 chars + NUL
#define HA_TTL_MAX_SEC     604800UL  // ttl clamp: 7 days (keeps millis() math sane)
#define HA_PERSIST_DEBOUNCE_MS 2000UL  // /ha_screens.json write delay after a change

// Broker settings slice (Settings.h): field caps + defaults.
#define MAX_HA_HOST_LEN        64
#define MAX_HA_USER_LEN        32
#define MAX_HA_PASS_LEN        32
#define DEFAULT_HA_BROKER_PORT 1883
#define DEFAULT_HA_DWELL_SEC   15
#define HA_DWELL_MIN_SEC        3
#define HA_DWELL_MAX_SEC      300

// ---------------------------------------------------------------------------
// Compile-time feature toggles. All shipping features are on by default; a lean
// build drops one by setting e.g. -D WITH_RADAR=0 in a PlatformIO env, which
// omits that feature's module from the registry and its web UI section.
// (WITH_RADAR ships off until the radar module lands.)
// ---------------------------------------------------------------------------
#ifndef WITH_TICKER
#define WITH_TICKER 1
#endif
#ifndef WITH_USAGE
#define WITH_USAGE 1
#endif
#ifndef WITH_RADAR
#define WITH_RADAR 1
#endif
#ifndef WITH_NOTIFY
#define WITH_NOTIFY 1
#endif
#ifndef WITH_HA
#define WITH_HA 1
#endif
#ifndef WITH_RAIN
#define WITH_RAIN 1
#endif
#ifndef WITH_CALENDAR
#define WITH_CALENDAR 1
#endif

// Claude usage mode: once data stops arriving for this long (PC asleep, daemon
// stopped, network down) the screen switches from the stats to the idle mascot
// animation. Effective timeout also scales with the poll period (see main.cpp).
#define USAGE_STALE_GRACE_MS  20000UL

// Prompt activity indicator (POST /api/activity): how long "running" holds
// without a new event, and how long the DONE badge stays up.
#define USAGE_ACT_RUNNING_MS  (30UL * 60UL * 1000UL)
#define USAGE_ACT_DONE_MS     (10UL * 60UL * 1000UL)

// ---------------------------------------------------------------------------
// Data source (stock mode)
//   0 = custom webhook (n8n / Node-RED / your own HTTP endpoint)
//   1 = Yahoo Finance, fetched directly by the device (no backend needed)
//   2 = cash.ch, fetched directly by the device (Swiss instruments, incl.
//       off-exchange structured products that Yahoo doesn't carry)
// ---------------------------------------------------------------------------
#define SRC_WEBHOOK  0
#define SRC_YAHOO    1
#define SRC_CASH     2
#define SRC_GHUB     3   // static JSON read from a repo's data branch (see below)
#define DEFAULT_SOURCE  SRC_YAHOO            // works out of the box, no server

// Yahoo Finance public chart endpoint. A browser-like User-Agent is required —
// requests with an empty UA are rejected with HTTP 429. TLS records from Yahoo
// are <=~1.3 KB, so the 4 KB BearSSL receive buffer in StockClient is plenty.
// query1/query2 are interchangeable mirrors; we fall back to the second on a
// transient failure (a single back-to-back HTTPS fetch occasionally drops).
#define YAHOO_CHART_HOST1 "query1.finance.yahoo.com"
#define YAHOO_CHART_HOST2 "query2.finance.yahoo.com"
#define YAHOO_CHART_PATH  "/v8/finance/chart/"
#define YAHOO_USER_AGENT  "Mozilla/5.0 (SmallTV)"

// cash.ch public GraphQL endpoint. The device sends one small hand-written
// GraphQL query per symbol as a plain GET (?query=...): the quote and, for the
// sparkline, a slim daily-close series. No API key, no cookies, no
// required headers. The symbol is the cash.ch listing key
// `valor-marketId-currencyId` (see the docs for how to find it).
// cash.ch's CDN requires ECDHE. The ESP32 targets (mbedTLS) do this easily. The
// ESP8266 (BearSSL) can too, but the handshake is memory-tight, so the cash
// path is shaped to fit: only cash.ch and Yahoo are offered ECDHE (the GitHub
// source is pinned to the cheap static-RSA suites), the connection uses 512 B
// buffers + TLS session resumption, and StockClient skips a fetch unless a
// large enough contiguous heap block is free. The GitHub source below is a
// zero-crash fallback if a device ever proves too tight for the direct path.

// GitHub source (SRC_GHUB): static quote JSON published to a git repo's `data`
// branch and read from raw.githubusercontent.com, which — unlike cash.ch —
// still accepts the ESP8266's static-RSA handshake (the same one GitHub
// self-update uses; Yahoo stopped accepting it in December 2026, #239). The file is the same JSON the webhook parser
// accepts, and the symbol is the cash.ch listing key. You publish the files
// yourself from a fork: .github/scripts/fetch-quotes.mjs + quotes-config.json
// are the example fetcher and symbol list, and the docs
// (reference/data-sources) show an example scheduled workflow that pushes them
// to a `data` branch — point REPO_OWNER/REPO_NAME at that fork. raw sends a
// ~4 KB certificate record and does not negotiate MFLN, so this path uses a
// larger TLS buffer.
#define GH_QUOTES_BASE "https://raw.githubusercontent.com/" REPO_OWNER "/" REPO_NAME "/data/quotes/"
#define GH_QUOTES_RXBUF 5120
#define CASH_GQL_HOST   "www.cash.ch"
#define CASH_GQL_PATH   "/_/api/graphql/prod"
#define CASH_USER_AGENT "Mozilla/5.0 (SmallTV)"

// ---------------------------------------------------------------------------
// Plane radar (MODE_RADAR)
//   Data source (radar's own selector, independent of the stock one):
//     0 = adsb.fi opendata, fetched directly by the device over HTTPS (no key)
//     1 = custom URL (a LAN proxy or a local receiver aircraft.json)
//     2 = adsb.lol opendata, same JSON shape, also direct over HTTPS (no key)
// ---------------------------------------------------------------------------
#define RADAR_SRC_ADSBFI   0
#define RADAR_SRC_WEBHOOK  1
#define RADAR_SRC_ADSBLOL  2

// Both free open-data feeds return the same {"ac":[...]} shape and take the
// same lat/lon/dist-in-nautical-miles path; only host and prefix differ.
//   adsb.fi:  /api/v3/lat/{lat}/lon/{lon}/dist/{nm}
//   adsb.lol: /v2/lat/{lat}/lon/{lon}/dist/{nm}
// Public rate limit is ~1 req/s on both; neither needs an API key.
#define ADSB_FI_HOST     "opendata.adsb.fi"
#define ADSB_FI_PATH     "/api/v3/lat/"
#define ADSB_LOL_HOST    "api.adsb.lol"
#define ADSB_LOL_PATH    "/v2/lat/"
#define ADSB_USER_AGENT  "Mozilla/5.0 (SmallTV)"

// Default source selectors: adsb.lol on ESP8266, adsb.fi on ESP32.
// An ESP8266 direct feed is polled only when its server negotiates MFLN;
// otherwise use a plain-HTTP LAN receiver or proxy.
#if defined(SMALLTV_FAMILY_ESP8266)
  #define DEFAULT_RADAR_SRC  RADAR_SRC_ADSBLOL
#else
  #define DEFAULT_RADAR_SRC  RADAR_SRC_ADSBFI
#endif

// Bound RAM: nearest N aircraft kept/drawn, and a few home-area airports.
#define MAX_AIRCRAFT     24
#define MAX_AIRPORTS      6
#define MAX_ICAO_LEN      8      // ICAO ident + NUL (e.g. "LSZH")

// Defaults (lat/lon 0,0 is the "not set yet" sentinel -> shows a prompt).
#define DEFAULT_RADAR_LAT       0.0f
#define DEFAULT_RADAR_LON       0.0f
#define DEFAULT_RADAR_RANGE_KM  20
#define DEFAULT_RADAR_POLL_SEC  10     // seconds; minimum 3 s stays below the ~1 req/s public limit

// ---------------------------------------------------------------------------
// Rain radar (MODE_RAIN)
//   RainViewer public API (v2): past 2h of radar frames, 10-minute steps, no
//   API key. Fetched over plain HTTP — tilecache answers unencrypted, so the
//   ESP8266 skips the BearSSL handshake entirely. The radar data is served
//   at zoom 7 only (z>=8 returns map tiles, verified); the nowcast (future)
//   frames were discontinued on 2026-01-01 and the code tolerates an empty
//   array. Frames arrive as 256px RGBA PNGs with filter "None" on every row,
//   decoded by the custom decoder in features/rain/RainPng.cpp.
// ---------------------------------------------------------------------------
#define RAIN_API_HOST      "api.rainviewer.com"
#define RAIN_API_PATH      "/public/weather-maps.json"
#define RAIN_USE_HTTPS     0               // 1 = https:// (RainViewer may force it one day)
#define RAIN_TILE_DOMAIN   "rainviewer.com"   // tile host from the JSON must be <name>.rainviewer.com
#define RAIN_PATH_MAX      64              // frame path from the JSON: '/' then [A-Za-z0-9/_-], at most this long
#define RAIN_ZOOM          7               // the only zoom serving radar data
#define RAIN_TILE_SIZE     256
#define RAIN_COLOR_SCHEME  2               // Universal Blue (blue -> purple ramp)
#define RAIN_USER_AGENT    "Mozilla/5.0 (SmallTV)"
// The tile URL goes out over plain HTTP, so it carries the home position
// rounded to 2 decimals (~1 km), not the stored one. The field moves by at
// most ~0.5 km: under one source pixel (zoom 7, ~0.8 km/px), a few screen
// pixels at the shortest ranges where the crop is enlarged most.
#define RAIN_COORD_DECIMALS 2
// Frames older than the refresh period plus this margin are not shown: the
// screen says the data is unavailable instead (the provider may change or
// stop the free API). RainViewer's newest frame normally lags 10-20 min.
#define RAIN_STALE_SEC     3600
// The decoder yields to WiFi/TCP only with at least this much heap free
// (ESP8266); below, it feeds the watchdog instead, so the network stack never
// allocates at the decoder's heap peak.
#define RAIN_YIELD_MIN_HEAP 5120
// A tile decode never takes free heap under this floor: once the decoder's
// buffers are allocated, and at every output row, free heap under it stops
// the decode. The 8 KB window pass then retries in the small-memory mode
// (6 KB less); under the floor there too, the tile is skipped, the frame set
// is kept as it is, and the next poll tries again. The Wi-Fi SDK crashes at
// ~1.1 KB free (memcpy to NULL in ieee80211_setup_ratetable, issues #132 and
// #134). To be replaced by the shared Wi-Fi reserve once #134 sizes it.
#define RAIN_DECODE_MIN_HEAP 4096
// Time budget of one decode pass. Real tiles take ~3 s with the 8 KB window
// and 14-35 s in the small-memory mode (ESP8266 standard image); a hostile
// tile of short copies that alternate between two stored segments reopens a
// LittleFS file for each of them, for minutes. Past the budget the tile is
// skipped, and later polls skip it without a request (the newer frames still
// come); it leaves with the 2-hour window.
#define RAIN_DECODE_MAX_MS 60000UL

// Max frames kept in LittleFS (2h of past = 13). 8-bit frames = 57,600 B each
// (64 KB on disk with 8 KB blocks): a full set takes ~800 KB of the ~1 MB
// filesystem, which also holds config.json and /themes.
#define MAX_RAIN_FRAMES    13
#define RAIN_DIR           "/rain"
#define RAIN_FRAME_BYTES   57600           // 240 x 240 palette indices
// A tile is only downloaded when the filesystem has room for what the
// fetch writes (the tile PNG at its Content-Length, the frame, the
// small-memory history, meta.json; each rounded up to whole blocks) AND
// still leaves RAIN_FS_KEEP_FREE to the rest of the firmware: a settings
// save never finds the disk filled by radar frames (a theme install deletes
// them first: rainRemoveAll() in ThemeWeb.cpp).
// Short of room, the OLDEST frames of the set are deleted to make room for
// the newer one (the screen keeps "now", over a shorter loop); only when
// that cannot help does the fetch stop with "storage full". Turning rain off
// deletes /rain.
#define RAIN_FS_KEEP_FREE  49152
// The map under the radars (RainMap.h), outside RAIN_DIR because that folder
// holds only the frame set. factoryReset() removes all four: the map's box
// gives away the location it was made for.
#define RAIN_MAP_PACK_PATH    "/rainmap.dat"   // the uploaded map file
#define RAIN_MAP_STAGE_PATH   "/rainmap.tmp"   // an upload in progress
#define RAIN_MAP_LAYER_PATH   "/rainmap.bin"   // the rain screen's layer
#define RADAR_MAP_LAYER_PATH  "/radarmap.bin"  // the plane radar's layer
#define RAIN_MAP_RETRY_MS     600000UL         // a failed layer build waits this long (unless its key changes)
#define RAIN_PNG_SIZE_GUESS 32768          // when the server sends no Content-Length
                                           // (the download then stops at this size)
#define RAIN_PNG_MAX       262144          // a tile announced larger is refused
// Every HTTP body is read under an overall deadline, counted from the end of
// GET() (the headers): the per-byte timeout (httpTimeout) alone let a server
// that trickles bytes just under it hold the main loop for minutes. Past the
// deadline the read stops and the status says "server too slow"; the frames
// on screen and the last good wind stay. Real bodies arrive in well under 1 s.
#define RAIN_BODY_DEADLINE_MS 15000        // frame list and wind answer
#define RAIN_TILE_DEADLINE_MS 30000        // one tile download (3-12 KB)
#define RAIN_LIST_MAX_BYTES   8192         // frame list (~0.8 KB today): read up to this, refused if announced larger

// Wind arrow (opt in, rain.wind): the current wind at the home position from
// Open-Meteo (no API key, CC BY 4.0), over plain HTTP like the radar (no TLS
// heap peak), one request per poll, position rounded as for the tiles. The
// answer (~0.5 KB, no Content-Length over HTTP/1.0) is read at most up to
// RAIN_WIND_MAX_BYTES. No arrow under RAIN_WIND_MIN_KMH (a direction without
// meaning), nor once the last good answer is older than the refresh period
// plus RAIN_STALE_SEC.
#define RAIN_WIND_HOST      "api.open-meteo.com"
#define RAIN_WIND_PATH      "/v1/forecast"
#define RAIN_WIND_MAX_BYTES 1024
#define RAIN_WIND_MIN_KMH   2.0f

// Defaults (lat/lon 0,0 is the "not set yet" sentinel -> shows a prompt).
#define DEFAULT_RAIN_LAT       0.0f
#define DEFAULT_RAIN_LON       0.0f
#define DEFAULT_RAIN_RANGE_KM  50
#define DEFAULT_RAIN_POLL_SEC  900
#define DEFAULT_RAIN_ANIM_SEC  8

// Calendar (MODE_CALENDAR)
//   The next events of an iCalendar feed (the "secret address in iCal format"
//   of Google Calendar, a public iCloud calendar, Nextcloud...) or of a JSON
//   webhook. The feed is read as it streams (IcsParser.h): it is never held,
//   whatever its size, and the screen and web server stay live meanwhile
//   (at most CAL_READ_PER_STEP bytes per loop tick).
//   An HTTPS feed needs a TLS receive buffer of a full record (16 KB: Google
//   and iCloud do not negotiate a smaller one), out of reach of the ESP8266
//   heap: there it goes through a plain-HTTP relay (tools/calendar-relay).
#define CAL_SOURCE_ICS        0
#define CAL_SOURCE_WEBHOOK    1
#define CAL_SHOWN             3            // events on screen: the next one + two
#define CAL_READ_PER_STEP     1536         // feed bytes read per loop tick
#define CAL_BODY_DEADLINE_MS  120000UL     // one whole feed download
#define CAL_MAX_BYTES         (4UL * 1024UL * 1024UL)   // a feed is cut here (status: truncated)
#define CAL_WEBHOOK_MAX_BYTES 4096         // JSON webhook answer
#define CAL_WEBHOOK_DEADLINE_MS 5000UL     // its body, from the end of the headers
#define CAL_CLOSE_GRACE_MS      500UL      // a close believed after this long with nothing to read
#ifndef CAL_WEBHOOK_FILTER
// Parse the webhook through an ArduinoJson filter: less heap, ~1.4 KB more
// flash. On by default where heap is short (ESP8266), off elsewhere.
#if defined(SMALLTV_FAMILY_ESP8266)
#define CAL_WEBHOOK_FILTER 1
#else
#define CAL_WEBHOOK_FILTER 0
#endif
#endif
#define CAL_URL_MAX           512
#define CAL_USER_AGENT        "Mozilla/5.0 (SmallTV)"
#define CAL_RETRY_SEC         300          // after a failed fetch
#define DEFAULT_CAL_POLL_SEC  900
#define DEFAULT_CAL_DAYS      14           // look this many days ahead

// ---------------------------------------------------------------------------
// Defaults (used on first boot / factory reset)
// ---------------------------------------------------------------------------
#define DEFAULT_AP_SSID      "SmallTV-Setup"
#define DEFAULT_AP_PASS      ""              // empty => open AP
#define DEFAULT_HOSTNAME     "smalltv"
#define DEFAULT_POLL_SEC      120            // how often to refresh data
// Per-symbol retry after a failed or skipped fetch: the first retry comes after
// TICKER_RETRY_SEC and then doubles (12s, 24s, 48s, 96s) for TICKER_RETRY_MAX
// steps, after which the symbol settles at the poll interval and keeps retrying
// there. A retry is never scheduled further out than the poll interval.
#define TICKER_RETRY_SEC       12
#define TICKER_RETRY_MAX        4
#define DEFAULT_ROTATE_SEC    10             // how long each symbol is shown
#define DEFAULT_RANGE        "1d"            // chart timeframe (e.g. 1d/5d/1mo/1y)
#define DEFAULT_POINTS        48             // sparkline points requested
#define DEFAULT_BRIGHTNESS    90             // 0..100 %
#define DEFAULT_HTTP_TIMEOUT  8000           // ms per request

// --- Panel colour correction (device-wide) ---
// Panels differ between (and within) the SmallTV variants: white balance drifts
// and some controllers have red and blue swapped. AUTO keeps the board header's
// TFT_BGR default; RGB/BGR force the MADCTL colour-order bit either way.
#define COLOR_ORDER_AUTO   0
#define COLOR_ORDER_RGB    1
#define COLOR_ORDER_BGR    2
#define DEFAULT_COLOR_ORDER  COLOR_ORDER_AUTO
#define DEFAULT_COLOR_INVERT false
#define DEFAULT_COLOR_GAIN   100     // percent per channel; 50..150 accepted
#define MIN_COLOR_GAIN        50
#define MAX_COLOR_GAIN       150

// --- Clock / night mode (device-wide) ---
#define NTP_SERVER1             "pool.ntp.org"
#define NTP_SERVER2             "time.nist.gov"
#define DEFAULT_TZ_NAME         ""        // IANA display name; empty = UTC
#define DEFAULT_TZ_POSIX        "UTC0"    // POSIX TZ rule the device feeds SNTP
#define DEFAULT_NIGHT_ENABLED   false
#define DEFAULT_NIGHT_START_MIN 1320      // 22:00
#define DEFAULT_NIGHT_END_MIN   420       // 07:00
#define DEFAULT_NIGHT_LEVEL     0         // 0..100, 0 = backlight fully off

// Night-mode NTP trust: only ENTER night mode when the clock was confirmed by a
// successful NTP sync within NIGHT_NTP_TRUST_MS (else we assume the clock may be
// wrong and keep the screen on). While inside the window but unconfirmed, re-arm
// SNTP every NIGHT_NTP_RESYNC_MS until a fresh sync lands or the window ends
// (morning). Once night mode has switched on, it stays on until the window ends.
#define NIGHT_NTP_TRUST_MS      300000UL  // 5 min: max age of the sync that unlocks night
#define NIGHT_NTP_RESYNC_MS      30000UL  // re-sync attempt cadence while held off

// Theme packages are supported on every display target except the lean
// ESP8266 image, which opts out explicitly (see [env:smalltv_lean] in
// platformio.ini) to keep the heap headroom it exists to protect.
#ifndef WITH_THEME
#define WITH_THEME 1
#endif
