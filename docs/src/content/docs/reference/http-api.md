---
title: HTTP API
description: Every route the device's web server answers, and the fields of the status reply.
---

The settings page talks to the device through a small JSON API over plain HTTP, and scripts can use the same routes. The routes are registered in `src/WebPortal.cpp`, and the theme routes in `src/features/theme/ThemeWeb.cpp`.

## Access rules

- With a web UI password set, every route needs HTTP digest auth (`curl --digest -u <user>:<password>`). The exceptions are the captive-portal probes and `POST /api/usage`, which the usage daemon calls without credentials and which only writes the numbers on the screen. On firmware before v3.14.2 (ESP8266) or v3.16.0 (ESP32) only one client at a time stays logged in, see [Troubleshooting](/smalltv-mod/manual/troubleshooting/#the-settings-page-asks-for-the-password-again)
- The device answers `403 Forbidden` to a request whose `Host` header is not its IP address or hostname, and to a browser request from another site's page. Scripts and curl send no `Origin` header and are not affected. See [Troubleshooting](/smalltv-mod/manual/troubleshooting/#the-web-ui-answers-forbidden)
- The Home Assistant, notification and theme routes exist only in builds with that feature, and answer `404` elsewhere. In a build without the usage meter, `/api/usage` and `/api/activity` answer `400`

## Routes

| Method and route | What it does |
|---|---|
| `GET /` | The settings page |
| `GET /api/config` | The settings as JSON, without passwords or the WireGuard private key, plus `features` (which of `ticker`, `usage`, `radar`, `rain`, `miner`, `calendar`, `ha`, `theme`, `wireguard`, `warm` (the warm night tint) and `button` the build has), `chip` (`esp8266`, `esp32c2` or `esp32`) and, in builds with notifications, `notifyAnimation` (the name of the installed animation, empty when there is none). `503` with `not enough memory` when the device cannot build the whole reply; try again |
| `POST /api/config` | Applies the settings in the JSON body and saves them. Answers `{"ok":true,"reboot":<bool>}`; `reboot` is true when the WiFi list or the hostname changed, and the device then restarts. An `ha` member says that Home Assistant needs a restart. `400` for a body that is not JSON, `503` with `not enough memory` when the device has no heap for the save, which keeps the old settings |
| `GET /api/status` | Live device state, see [below](#the-status-reply) |
| `GET /api/scan` | A WiFi scan: a list of up to 25 `{"ssid","rssi","enc"}` |
| `POST /api/refresh` | Fetches every ticker now, and the rain radar and the calendar when they are not already fetching |
| `POST /api/reboot` | Restarts the device |
| `GET /api/rain/map` | The map under the radars: `supported` (true on the SmallTV Pro only), `present`, and with a map `bytes`, `points`, `rings`, `id`, `box` (`[lat0,lon0,lat1,lon1]`), `homeInside` (the rain radar's location), `radarInside` (the plane radar's whole screen); `buildMs` and `radarBuildMs`, the last draw of each layer. Builds with rain only. See [Map under the radar](/smalltv-mod/features/rain/#map-under-the-radar) |
| `POST /api/rain/map` | Installs a map file, one multipart file in the field `map` (the layout is in `src/features/rain/RainMapPack.h`). The whole file is checked before it replaces the map, and both layers are drawn: `400` with `{"error":...}` otherwise (no file, larger than the limit, an invalid file, not enough storage), else the same reply as the `GET`, plus `rainBuilt` and `radarBuilt` (each layer drawn), and `rainError` or `radarError` when a layer could not be drawn (not enough memory or storage on the device, or a map file it cannot read): the map stays installed and the device tries that layer again later. A screen the map does not cover is not drawn, with no error. The login is checked once, when the upload starts |
| `DELETE /api/rain/map` | Removes the map |
| `GET /rainmap.js` | The page's map builder (`src/rainmap.js`), gzipped. Only on a board with the map, as are `POST` and `DELETE /api/rain/map` |
| `POST /api/factory` | Erases every setting, switches off every theme's permission to send the device location (the installed themes stay), and restarts in SETUP MODE |
| `POST /api/crash/clear` | Clears the last-crash record (v3.5.0 or later) |
| `GET /api/export` | Downloads the settings as `smalltv-config.json`. With a web password set: the saved `config.json`, with the WiFi passwords, the WireGuard private key and the other secrets in clear text. Without one (v3.22.0 or later): the settings as `GET /api/config` gives them, without the secrets, `features`, `chip` or `notifyAnimation`; `503` with `not enough memory` as for `GET /api/config` |
| `POST /api/import` | Applies a `config.json` from the body, saves it and restarts. A secret missing or blank in the file keeps the saved one |
| `GET /api/checkupdate` | Compares the running version with the newest GitHub release: `current`, `ok`, `latest`, `newer`, and `error` when the check failed |
| `POST /api/selfupdate` | Starts the GitHub self-update |
| `POST /update` | Manual firmware upload, one multipart file. Answers `OK` and restarts, or a plain-text error. On the ESP8266 an upload that cannot get its 4 KB buffer is refused at the start (v3.6.0 or later) |
| `POST /api/usage` | The usage daemon's push: `{"s":29,"sr":142,"w":4,"wr":9876,"st":"normal","ok":true}`, session and weekly percent and minutes to each reset. See [Claude usage meter](/smalltv-mod/features/usage/) |
| `POST /api/activity?state=running\|done\|idle` | The Claude Code prompt state on the usage screen (v3.4.0 or later) |
| `POST /api/notify` | A notification overlay, see [Notifications](/smalltv-mod/features/notify/). Answers 400 for a bad request, 429 for a full queue, and 503 (`notify: no memory`) when the device had no heap for the overlay: send it again |
| `POST /api/notify/install` | Installs a custom notification animation (v3.27.0 or later): one multipart `.sanim` file in the field `file`. `201` with the name, `400` for an invalid file, `409` when an animation is already installed or a notification is on screen, `413` over the size budget, `503` for low memory, `507` for full storage. See [Install a notification animation](/smalltv-mod/features/notification-packs/) |
| `POST /api/notify/remove` | Removes the installed animation. `404` when there is none, `409` while a notification is on screen |
| `POST /api/ha/clear` | Wipes every Home Assistant screen from the device and deletes the broker's retained copies: `{"ok":true,"cleared":N,"broker":<bool>}` |
| `GET /api/themes`, `POST /api/themes/install`, `/select`, `/delete`, `/location` | Theme packages, see [Theme clocks](/smalltv-mod/features/themes/#http-api) |

## Clock rotation settings

On builds with theme support, send a partial update to `POST /api/config`.
For example, after installing both packages, this sets a 30-second
[rotation](/smalltv-mod/features/theme-rotation/) aligned to local time.

```json
{"themeRotation":{"enabled":true,"ids":"pixel-room,terminal-ops","seconds":30,"sync":true}}
```

The `ids` string lists up to 16 distinct package IDs in display order,
separated by commas. Rotation requires at least two IDs. Use an integer
from 10 to 3600 for `seconds` and booleans for `enabled` and `sync`.
Invalid rotation settings return HTTP 400 with an `error` message and
leave the settings unchanged. The same validation applies to imports.

## The status reply

`GET /api/status` is written in 128-byte pieces as the values are read, so it goes out chunked. An HTTP/1.0 client gets plain JSON that ends when the connection closes. A client that stops reading has its connection dropped (v3.10.0 or later). Members marked "when set" are left out otherwise.

| Member | Meaning |
|---|---|
| `fw`, `version`, `variant`, `repo` | Firmware name, version (with a fork's suffix, see [Build options for forks](/smalltv-mod/reference/building/#build-options-for-forks)), the release variant such as `esp8266-lean`, and the repository URL |
| `updateMsg` | When set: the state or result of a GitHub update |
| `githubUpdate` | Only `false`, and only in a build without the GitHub self-update |
| `mode`, `connected`, `ssid`, `ip`, `rssi` | `sta` or `ap`, and the WiFi link |
| `wifiFail` | When set: why the last join failed |
| `wifiDrop` | When set (v3.17.0 or later): how often the joined network dropped since boot, and for the last drop how many seconds the link was down, how many reconnects it took and the driver's reason code. The loop records it, so an outage during which the loop itself is stalled leaves no entry |
| `heap`, `maxblk`, `contstk` | Free heap, the largest free block, and the free loop stack on the ESP8266, in bytes |
| `uptime`, `reset` | Seconds since boot, and the reason for the last reset |
| `synced`, `time`, `tz`, `clockFresh` | Whether NTP ever set the clock, the local time when known, the timezone, and whether the last sync is recent |
| `night`, `nightHeld` | Night mode dims the screen now; the night window is active but waits for a fresh NTP sync |
| `sun`, `bl` | Today's sunrise and sunset when the sun schedule runs, and the backlight level 0 to 255. See [Sunrise and sunset brightness](/smalltv-mod/features/sun/#seeing-what-it-does) |
| `ha` | When set: why Home Assistant is not running as set, `memory`, `safe` or `reboot`. See [Home Assistant screens](/smalltv-mod/features/ha/#switching-it-on-and-off-needs-a-restart) |
| `themeError` | When set: a theme was refused for lack of memory, or the save of a picked theme failed |
| `miner` | Builds with the AxeOS page, after the first poll: `attempts`, `successes`, the last `http` code, `bytes`, `ms`, `heapBefore`, `ageSec` since the last good poll (when there was one) and `error`. See [AxeOS miner](/smalltv-mod/features/miner/) |
| `tickerError` | When set: `ticker: no memory`. The ticker is in use but the block that holds its prices could not be taken from the heap. It tries again on every tick, and the member goes away once the block is taken or the ticker is switched off. See [Timing and data](/smalltv-mod/features/ticker/#timing-and-data) |
| `wg` | The tunnel: `compiledIn`, `enabled`, `up`, `held`, `badConfig`, and in a build with the client `stage`, `attempts`, `endpointIp` and `lastHandshake` (Unix time) |
| `lastCrash` | When a record exists (ESP8266, v3.5.0 or later): `reason`, `fw`, the registers `exccause`, `epc` and `addr` when the chip recorded them, and `uptime` in seconds. From v3.13.0 also `heap`, `maxBlock`, `failSize`, `failAddr`, `lowHeap`, `lowBlk`, `trace` and `more`, each left out when not measured. From v3.26.0 also `stage`, the part of the main loop that was running, and `mode` when `stage` is `mode`; the reason `Loop stalled` means the main loop made no pass for 60 seconds, and `Low memory` that the free heap stayed under 4,096 bytes for 120 seconds. The ESP32 models report these two records too. See [Troubleshooting](/smalltv-mod/manual/troubleshooting/#the-screen-shows-crash) |
| `fetchRefused`, `fetchLast` | Builds with theme clocks, once a theme data fetch has ended: fetches refused for memory since boot, and how the last one ended (`ok`, `refused`, `failed`, `nolocation` or `noconsent`) |
| `tlsGate` | Once an HTTPS fetch has checked the heap (ticker, Claude usage, GitHub update): `free` and `block`, the free heap and largest block that check saw, and `skipped`, the fetches it skipped for memory since boot. A fetch starts only when the free heap covers its receive buffer, 17,000 bytes for the handshake and 5,120 bytes left for the WiFi SDK, and the largest block holds 6,900 bytes (16,000 for cash.ch) |
| `iramHeap`, `iramBlk` | Not in the release images since 3.26.1 (#285). An ESP8266 image built with the second heap and Home Assistant on: the free bytes and the largest block of the second heap in instruction RAM, which holds the Home Assistant screens, the MQTT client and, in what they leave (about 12 KB), the HTTPS record buffers. Left out when Home Assistant was off at boot, which makes no second heap. `heap` and `maxblk` count data RAM only |
| `lowHeap`, `lowBlk` | ESP8266 only: the lowest free heap and the lowest largest block since boot or the last `POST /api/crash/clear`, the same values a crash record would hold, but live. Reading the status does not reset them. A key is left out until it has a sample |
| `uploadHeap`, `uploadBlk` | ESP8266 builds with themes, once an install has reached validation: the free heap and the largest block at the start of the package's validation, after the running theme was released. Any install that reaches validation sets them, a rejected one included (the reading is taken before the package is checked); a request that staged no package leaves them as they were |
| `tickers` | One entry per ticker: `symbol`, `valid`, `error`, `retryIn` (seconds to the next attempt) after a failure, `reason` (`not enough memory for HTTPS`) when the failure is a skip for memory, and `price`, `changePct` and `basis` (`range` or `day`) once there is data |
| `radar` | The radar's last poll: `count`, `error`, `stage`, `seenAc`, and when known `http`, `tlsRx`, `triedAgo`, `okAgo` and `url`, plus `parseError` when JSON parsing fails. See [Plane radar](/smalltv-mod/features/radar/#when-the-scope-stays-empty-on-an-esp8266) |
| `rain` | Builds with the rain radar: `frames`, `error`, `stale` and `stage`, and when known `http`, `cropK`, `generated`, `triedAgo`, `okAgo`, `url`, the timings `drawMs`, `blitMs`, `citiesMs`, `decodeMs` with `smallMem`, the memory lows `minHeap`, `minBlk`, `minWhere`, `fsFree`, and a `wind` object once the wind arrow has fetched. See [Rain radar](/smalltv-mod/features/rain/#status) |
| `calendar` | Builds with the calendar: `stage`, `error`, `shown`, and when known `http`, `bytes`, `fetchMs`, `events`, `unsupported`, `triedAgo`, `okAgo`. Never the feed address. See [Calendar](/smalltv-mod/features/calendar/#status) |
