---
title: Building from source
description: Build any of the four board targets with PlatformIO, the lean ESP8266 and WireGuard ESP32 variants, and the ESP32 toolchain notes.
---

The four board targets share one codebase and build from [PlatformIO](https://platformio.org/). Pick the env that matches your board.

```bash
pio run -e smalltv                 # ESP8266
pio run -e smalltv_lean            # ESP8266, without HA screens, the usage meter or theme clocks
pio run -e smalltv_noupdate        # ESP8266, without the GitHub self-update (a fork's build option, see below)
pio run -e smalltv_c2              # ESP32-C2
pio run -e smalltv_c2_sdc2         # ESP32-C2, the SDC2 board (other display pins)
pio run -e smalltv_esp32           # NM-TV-154 (classic ESP32)
pio run -e smalltv_esp32_wg        # the same board, with the WireGuard client
pio run -e smalltv_esp32_8mb       # SmallTV Pro (classic ESP32, 8 MB flash)
pio run -e smalltv_c2 -t upload    # build + flash the C2 over USB-C
pio device monitor -e smalltv_c2   # serial logs @ 115200
pio run -e smalltv_loader          # ESP8266 loader for the SmallTV-ultra
```

There are nine envs: seven published images, the loader, and `smalltv_noupdate`, which CI builds but does not publish (see [Build options for forks](#build-options-for-forks)). Two boards get two images each: the ESP8266 (`smalltv` and `smalltv_lean`) and the NM-TV-154 (`smalltv_esp32` and `smalltv_esp32_wg`). Which file each env becomes is in [Which release file to download](/smalltv-mod/reference/release-assets/).

## The smalltv_lean env

`smalltv_lean` builds the same ESP8266 code as `smalltv` with Home Assistant screens, the Claude usage meter and theme clocks compiled out, to gain heap, and with the AxeOS miner page compiled in. It is published as `smalltv-mod-firmware-lean.bin`.

```bash
pio run -e smalltv_lean
```

The ESP8266 shares one 80 KB DRAM arena between static allocations and the heap, so a byte of static dropped is a byte the heap gains. Measured on 3.15.3 with the feature buffers below on the heap, and the ticker's prices (#204) and the notification items too:

| Build | Static RAM | Heap gained |
|-------|-----------|-------------|
| `smalltv` | 46,404 B | baseline |
| `smalltv_lean` | 38,744 B | 7,660 B |

CI fails when the static RAM of an ESP8266 image leaves less than 34,304 bytes of that arena (`python3 tools/ci_checks.py ram`, which also runs after a local build of the three ESP8266 images).

Since 3.5.0 the Home Assistant screen store (5,792 bytes) and the MQTT client with its 768-byte receive buffer are not static in either image. `haBoot()` (`src/features/ha/HaBoot.cpp`) takes them from the heap at boot, and only when a broker host is set, so a standard device with the host blank keeps that memory without the lean image. On the ESP8266 the screen store is given back while Home Assistant is neither the display mode nor ticked in the carousel, and taken again when it is (`haStoreSync()`); the MQTT client stays. From v3.27.1 an HTTPS fetch that is still short of memory after the theme is released also takes the store back, unless the Home Assistant page is on screen.

Five more buffers come from the heap only while their feature is used, so a standard image with the feature switched off keeps that memory too:

- the ticker's prices (2,752 B, 8 symbols of 344 B), while the ticker is the mode or ticked in the carousel, or is what runs (a saved mode the image does not have, or a carousel with no page ticked). `stocksInit()` takes the block at boot and at a settings save, and a save that switches the ticker off gives it back. If there is no room, the screen and `/api/status` say `ticker: no memory` and the ticker tries again once a second. Static RAM of `smalltv` fell from 49,344 B to 46,628 B with the prices alone, and to 46,404 B with the notification items below too
- the radar's aircraft list and TLS session (about 1 KB), while the radar is the mode or ticked in the carousel
- the MQTT `WiFiClient`, the broker snapshot and the topic buffers (672 B), together with the MQTT client above
- the usage mascot's 400-byte diff buffer, from the first time the mascot is drawn until a save switches the usage page off
- the notification items (the overlay on screen and the queue behind it, 234 B on the ESP8266), from the request that starts an overlay until the last one has expired. A request that finds no room answers HTTP 503

Both ESP8266 images keep Arduino_GFX's YCbCr lookup tables (6,804 bytes) in flash instead of DRAM. The library declares them as plain `static const` arrays, which the ESP8266 copies into DRAM, and its virtual `writeYCbCrPixels` keeps them although the firmware never calls it. `tools/patch_gfx_ycbcr.py`, a `pre:` script of the ESP8266 envs, patches the installed library before each build: the tables get `PROGMEM` and the function reads them with `pgm_read_word`. The script checks the hash of each file first and stops the build if the library is not the pinned 1.6.9, so a version bump needs the patch reviewed. CI checks that no table is left in DRAM (`python3 tools/ci_checks.py ycbcr`).

The free heap decides whether the HTTPS fetches run at all. The radar (`features/radar/RadarClient.cpp`) and a cash.ch quote (`features/ticker/StockClient.cpp`) skip their fetch unless a 16,000-byte contiguous block is available, which is what the BearSSL handshake allocates. A Yahoo quote, like every TLS handshake from v3.13.0 (`src/TlsGate.h`), skips its fetch unless the free heap covers its receive buffer plus 17,000 bytes for the handshake and 5,120 bytes kept for the WiFi SDK, and the largest block holds 6,900 bytes. All of them skip without an error instead of crashing, so a device below the threshold shows an empty scope or a blank ticker. On a busy LAN, or over a weak link where retransmissions keep the WiFi queues full, the standard build can drop below both thresholds.

A TLS connect that gets no answer after TCP connected (a route that drops the handshake) would cost about 1 KB for about 38 minutes each time: the ESP8266 core closes the connection instead of aborting it, and lwIP retransmits the unanswered handshake 12 times before it frees the connection. The firmware aborts such a connection itself (`src/TcpOrphans.h`), before every heap check of `src/TlsGate.h` and once a second.

Read the current figures from `/api/status`: `heap` is free bytes and `maxblk` is the largest contiguous block.

The env inherits `smalltv` through `extends` and interpolates its ESP8266 flags (`${env:smalltv.custom_esp8266_flags}`) before adding its own, so the board, flash layout, libraries and shared flags stay identical. It adds four flags: `-D WITH_HA=0`, `-D WITH_USAGE=0` and `-D WITH_THEME=0` drop the features, and `-D SMALLTV_LEAN` selects the matching `UPDATE_ASSET` in `src/config.h` so a lean device self-updates to the lean image.

### Your own combination

The nine `WITH_*` flags in `src/config.h` can be set to 0 or 1 in any env, or passed through `PLATFORMIO_BUILD_FLAGS`. Each defaults to 1 except `WITH_MINER`, which defaults to 1 in the lean ESP8266 image and the ESP32 images and to 0 in the other ESP8266 builds:

| Flag | Drops | Static RAM saved on the ESP8266 |
|------|-------|--------------------------------|
| `WITH_THEME=0` | Theme clocks | 5,340 B |
| `WITH_TICKER=0` | The stock and crypto ticker | 644 B |
| `WITH_HA=0` | Home Assistant screens over MQTT | 1,124 B |
| `WITH_RADAR=0` | The plane radar | 372 B |
| `WITH_USAGE=0` | The Claude usage meter and its mascot | 768 B |
| `WITH_NOTIFY=0` | Notification overlays | 824 B |
| `WITH_RAIN=0` | The rain radar | not measured |
| `WITH_CALENDAR=0` | The calendar screen | not measured |
| `WITH_MINER=0` | The AxeOS miner page | not measured |

Each figure is one flag measured on its own against the standard build of its time. The `WITH_TICKER=0` and `WITH_NOTIFY=0` figures were measured again on 3.15.3 with the ticker's prices and the notification items on the heap (46,404 B standard build against 45,756 B and 45,576 B). `WITH_TICKER=0` was 3,360 B with the prices still static (49,344 B against 45,984 B), and `WITH_NOTIFY=0` was 1,044 B with the items still static (49,344 B against 48,300 B). The other figures date from 3.12.0 (48,288 B standard build) and were not measured again. `WITH_RAIN=0` is what the `smalltv_esp32_wg` env sets; its RAM saving on the ESP8266 has not been measured. Combined flags do not add up exactly, because the features share some code and string data: on 3.12.0 the three flags of the lean image saved 7,232 B one by one, and lean saved 7,240 B (on 3.15.3 lean saves 7,660 B). The Home Assistant figure leaves out its screen store and MQTT client, which come from the heap at boot only when a broker host is set (see above).

Every feature is guarded at the module level, so dropping one removes its code, its settings handling and its web UI tab. The tab disappears because `/api/config` reports the compiled-in features and the UI hides what is missing, so a slim build needs no separate web UI.

If you publish your own combination, note two things. `UPDATE_ASSET` still points at whichever variant your flags select, so a build that is neither standard nor lean self-updates into one of the published images and gets back the features you removed. The mascot frame data lives in flash, so `WITH_USAGE=0` saves far more flash than heap.

## Build options for forks

Three build flags are for people who build and flash their own firmware, for example a fork that should not update itself from the original project's releases. The published images set none of them. They exist only at build time: the web UI and `/api/config` have no setting for them, and a device cannot change them after it is flashed.

Set them in an env's `build_flags` in `platformio.ini`, or pass them through `PLATFORMIO_BUILD_FLAGS`.

| Flag | Effect |
|------|--------|
| `-D FW_VERSION_SUFFIX=\"-fork\"` | The label the device shows becomes `3.7.0-fork` instead of `3.7.0`. |
| `-D FW_NO_GITHUB_UPDATE` | The GitHub self-update is left out of the image. |
| `-D THEME_MAX_LAYERS=<n>` | The most layers a theme may have. The default is 40, and without the flag the image is the same as the one with `=40`. `<n>` is a plain decimal number from 1 to 255, so it can raise the limit or lower it (see below). |

The version suffix is for display only. `FW_VERSION` in `src/config.h` stays the plain release number. The suffix goes into `FW_VERSION_FULL` (`src/BuildInfo.h`), which is shown in the `version` field of `/api/status`, on the serial line, on the boot screen and in the `ver` entry of the mDNS record (builds with the usage meter). The update check compares `FW_VERSION`, so the suffix never changes a version comparison, and the crash record keeps the plain number in its 16-byte field.

With `FW_NO_GITHUB_UPDATE` no download code is compiled in. `src/OtaUpdate.cpp` then holds only stubs that answer "no", and the update at boot and the download in the web loop are not built. The web API reports this:

- `/api/selfupdate` answers `403` with `{"ok":false,"error":"updates are off in this build"}`
- `/api/checkupdate` answers `200` with `"disabled":true` and the same error text. It does not contact GitHub
- `/api/status` gets `"githubUpdate":false` (the key is absent in a normal build), and the Update card in the System tab says that updates are off and points to the manual upload

The manual firmware upload in the System tab is not affected.

`smalltv_noupdate` is a ready-made env for the second flag: it extends `smalltv` and adds `-D FW_NO_GITHUB_UPDATE`. CI builds it on every run so the option keeps compiling, and `tests/buildflags/check_images.py` checks that its image holds none of the download code. It is not a release image and has no release asset. For your own fork, copy the pattern: an env that extends `smalltv` and interpolates `${env:smalltv.build_flags}` before adding the flags.

`THEME_MAX_LAYERS` sets the theme layer limit. Release images allow 40 layers (3.16.0 and before: 32), and a package with more layers does not load on them. The default is 40, and without the flag the image is the same as the one with `=40`. Write `<n>` as a plain decimal number, with no leading zero and no `0x`. The build refuses anything else (`=040` would be octal 32 to the compiler, and `=0x28` hex 40), and the packer's tools refuse it too. See [The layer limit](/smalltv-mod/features/themes/#the-layer-limit-build-flag) for the cost per layer and for `SMALLTV_THEME_MAX_LAYERS`, which tells the packer the limit of your build.

## The smalltv_loader env

`smalltv_loader` (source `src/loader.cpp`) builds a minimal ESP8266 image with only WiFi, a web OTA page at `/` (also at `/update`) and a fixed status screen. It exists for the two-step [SmallTV-ultra install](/smalltv-mod/getting-started/flashing/#smalltv-ultra-stock-updater-says-not-enough-space), where the stock Ultra layout rejects the full image. The loader fits that stock slot, and it uses this firmware's own 4m1m flash layout (`eagle.flash.4m1m.ld`), so its own `/update` slot is large enough for the full `smalltv-mod-firmware.bin`.

```bash
pio run -e smalltv_loader
```

By default the loader starts an open access point named `SmallTV-Loader` at `192.168.4.1`. To make it join an existing network instead, compile the credentials in by adding the two flags to the env's `build_flags` (or via `PLATFORMIO_BUILD_FLAGS`):

```
-DLOADER_SSID='"MyNet"' -DLOADER_PASS='"secret"'
```

Credentials are compile-time only and never live in the repo. The build output is published as the release asset `smalltv-mod-loader.bin`.

## How one codebase builds for all four

Chip differences are kept in a few files so the feature code is the same on every board:

- `src/Target.h` checks that the env selected exactly one chip and defines `SMALLTV_FAMILY_ESP32` (C2 and classic ESP32) or `SMALLTV_FAMILY_ESP8266`. Code that differs by chip family tests these two macros, and a build with no chip macro, or two, stops with an error
- `src/Platform.h` holds every chip-specific include, class alias and small shim. The WiFi stack, web server, HTTPS client, OTA and reset handling all resolve through it. The ESP32 targets share its Arduino core 3.x branch
- `src/board_esp8266.h`, `src/board_esp32c2.h`, `src/board_esp32.h` and `src/board_esp32_pro.h` hold the pin map and panel quirks for each board. `src/config.h` includes the right one for the build target
- The feature code, the web UI and the settings layer are shared by all targets. The images differ only in which features they compile in: `smalltv_lean` sets `WITH_HA=0`, `WITH_USAGE=0` and `WITH_THEME=0`, `smalltv_esp32_wg` sets `WITH_RAIN=0`, and only `smalltv_c2`, `smalltv_c2_sdc2`, `smalltv_esp32_8mb` and `smalltv_esp32_wg` set `SMALLTV_WIREGUARD=1`

The target is chosen by a build flag: `SMALLTV_ESP8266`, `SMALLTV_ESP32C2`, or `SMALLTV_ESP32`. The SmallTV Pro defines `SMALLTV_ESP32` (chip-family code paths) plus `SMALLTV_ESP32_PRO` (its pin map and update asset).

In `platformio.ini`, `[common]` holds the source include paths and the libraries every firmware env uses, and `[esp32_base]` holds the single ESP32 platform pin. Each env interpolates them, so a change there reaches every board.

## Project layout

```
src/                    shared core (device, net, web, settings)
  main.cpp              setup/loop and the mode registry
  loader.cpp            the standalone smalltv_loader image (built on its own)
  Target.h              chip check and the SMALLTV_FAMILY_* macros
  Platform.h            per-chip includes, aliases, and shims
  Mode.h                the DisplayMode interface every feature implements
  board_esp8266.h       ESP8266 pin map and panel quirks
  board_esp32c2.h       ESP32-C2 pin map and panel quirks
  board_esp32.h         NM-TV-154 (classic ESP32) pin map and panel quirks
  board_esp32_pro.h     SmallTV Pro (classic ESP32, 8 MB) pin map and panel quirks
  config.h              limits, feature flags, defaults, board selector
  BuildInfo.h           the fork build options: FW_VERSION_SUFFIX, FW_NO_GITHUB_UPDATE
  Settings.*            settings struct and LittleFS persistence
  Net.*                 WiFi station, fallback AP, captive portal, mDNS
  WebPortal.*           web server, REST API, OTA endpoint
  webui.h               the single-page UI (HTML/CSS/JS, served from flash)
  Gfx.*                 shared ST7789 core (Arduino_GFX), colour correction
  Clock.*               SNTP and the night-mode window
  WgClient.*            WireGuard tunnel (no-op stubs without SMALLTV_WIREGUARD)
  BearSslTuning.cpp     ESP8266 TLS cipher/curve pinning
  OtaUpdate.*           GitHub self-update (download in place on the ESP32, update at boot on the ESP8266)
  StatusJson.h          the /api/status reply, written in 128-byte pieces
  CrashRecord.h         the last-crash record kept in RTC memory (ESP8266)
  features/
    ticker/             TickerMode + StockClient
    usage/              UsageMode + UsageClient + Mascot
    radar/              RadarMode + RadarClient
    notify/             NotifyMode + its overlay frames (armed over HTTP, never persisted)
    ha/                 Home Assistant screens over MQTT
    rain/               RainMode + RainClient, the map file and its web handlers
    calendar/           the calendar screen, iCalendar and webhook readers
    miner/              MinerMode, the AxeOS miner page
    theme/              the .stheme clock-face engine and its web API
lib/ESP8266mDNS/        the ESP8266 core 3.1.2 mDNS library with two memory fixes (see below)
partitions/             ESP32 flash layouts (4 MB shared by C2 + NM-TV-154, 8 MB for the Pro)
n8n/                    webhook contract and importable workflows
extra_script.py         Windows-only SCons spawn workaround for the ESP8266 envs
```

## The mDNS library on the ESP8266

The ESP8266 envs build `lib/ESP8266mDNS/`, a copy of the ESP8266 core 3.1.2 mDNS library (LEAmDNS) with two changes, instead of the core's own. Both stop a busy network from exhausting the heap, where a failed allocation restarts the device:

- An answer record in a response from another device is handled when it is read, not after the whole packet (v3.6.0 or later)
- A known answer in a query is read whole only when the reply uses it. Any other is skipped after its header. This change is in v3.11.0 and later and comes from esphome-libs/arduino-esp8266#9

`lib/ESP8266mDNS/README-SMALLTV.md` describes both changes. `tools/check_mdns_copy.py` runs in CI and checks that the copy still matches the pinned core apart from them, and `tests/mdns/` tests them on the host. The ESP32 envs ignore the folder (`lib_ignore` in `[esp32_base]`) and use the ESP32 core's own mDNS.

## Windows builds

`extra_script.py` replaces SCons's process spawn on Windows. The default path sends build-tool command lines through `cmd.exe`, which can mis-tokenize the long quoted lines this project generates and fail a `.cpp` compile with "no such file or directory". The script tokenizes the line itself and starts the process directly, including the `\"`-escaped quotes in the ESP8266 `ARDUINO_BOARD_ID` define.

It is set in `[env:smalltv]` with `extra_scripts = pre:extra_script.py`, so `smalltv_lean` and `smalltv_noupdate` inherit it through `extends`. The override runs only when `os.name == "nt"` and does nothing on Linux or macOS, where SCons escapes for `sh` with single quotes that this tokenizer does not parse. The ESP32 envs do not use it.

## ESP32 toolchain notes

The ESP32 targets have a few requirements the ESP8266 does not.

### Platform

PlatformIO's official espressif32 does not support the C2 and is stuck on Arduino core 2.x. All ESP32 envs use the [pioarduino](https://github.com/pioarduino/platform-espressif32) fork, pinned to one release in `[esp32_base]`, which tracks Arduino core 3.x on ESP-IDF 5.x (`Platform.h`'s ESP32 branch needs core 3.x). The first build downloads a large toolchain and compiles the IDF from source, so it takes several minutes. Later builds are fast.

### Display driver

Both ESP32 chips use `Arduino_HWSPI` with explicit pins. The register-level `Arduino_ESP32SPI` hangs on the C2, and the library's software-SPI path does not cover it. `Arduino_HWSPI` uses the stock SPI driver and works.

### Flashing the C2

Uploads call the system esptool, because the one bundled with PlatformIO hangs entering download mode on that board. Install it with `pip install esptool`. The classic ESP32 flashes with either.

### Image size flags

The ESP32 envs build with `-D CORE_DEBUG_LEVEL=0 -fno-exceptions -fno-asynchronous-unwind-tables -fno-unwind-tables`. Without them the C2 and WireGuard images do not fit their 1,572,864-byte slot. The first flag also silences the Arduino core's own debug messages on the serial console. The firmware's serial output is unchanged.

### Partitions

The 4 MB layout in `partitions/smalltv_4mb_ota.csv` gives two OTA app slots plus about 0.9 MB for LittleFS, and is shared by the C2 and the NM-TV-154. The SmallTV Pro's 8 MB layout in `partitions/smalltv_8mb_ota.csv` has larger app slots, 0x220000 (2,228,224 bytes, 2.125 MB) each against 0x180000 (1,572,864 bytes) in the 4 MB layout, about 1.4 times the size, and gives about 3.7 MB of LittleFS, matching the stock firmware's table exactly.

## WireGuard

The optional WireGuard client is compiled into `smalltv_c2`, `smalltv_c2_sdc2`, `smalltv_esp32_8mb` and `smalltv_esp32_wg`. Its switches are in those envs in `platformio.ini`: `-D SMALLTV_WIREGUARD=1` plus `-D CONFIG_WIREGUARD_MAX_PEERS=1` and `-D CONFIG_WIREGUARD_MAX_SRC_IPS=5`, and `droscy/esp_wireguard @ 0.4.5` in `lib_deps`. They must be `build_flags`, not `build_src_flags`, because they must reach the library's own translation units. Without the flag `src/WgClient.cpp` compiles to no-op stubs, so every other env builds unchanged.

The two peer limits are compile-time because `esp_wireguard` allocates peers statically inside its device struct. Both default to 1, and `MAX_SRC_IPS` must cover every allowed-IPs entry plus the device's own address, which the component adds itself.

### The smalltv_esp32_wg env

`smalltv_esp32_wg` builds the same NM-TV-154 code as `smalltv_esp32` with the WireGuard client compiled in and the rain radar left out (`-D WITH_RAIN=0`), and is published as `smalltv-mod-firmware-esp32-wg.bin`. It exists because this board's image is the tightest fit of the ESP32 boards, and the client takes a large share of the free space:

| Build | `firmware.bin` | Of the 1,572,864 B slot | Free |
|-------|---------------|-------------------------|------|
| `smalltv_esp32` (v3.10.0) | 1,483,136 B | 94.3% | 89,728 B |
| `smalltv_esp32_wg` (v3.10.0) | 1,529,104 B | 97.2% | 43,760 B |
| `smalltv_esp32` (v3.14.0, with rain) | 1,549,680 B | 98.5% | 23,184 B |
| `smalltv_esp32_wg` (v3.14.0, without rain) | 1,541,888 B | 98.0% | 30,976 B |

Measured on the release assets, which CI builds. On v3.10.0, before the rain radar, the client cost 45,968 bytes, about half of the plain image's spare flash. Since the rain radar arrived in v3.12.0, an image with both the client and rain would leave about 4 KB of the slot (the note in `[env:smalltv_esp32_wg]` in `platformio.ini`), under the CI's 8,192-byte minimum, so the WireGuard image leaves rain out.

The alternative to the split is a larger slot, which a field device cannot get. Raising `app0` and `app1` in `partitions/smalltv_4mb_ota.csv` at the expense of `spiffs` (0xF0000 is generous for one `config.json`) is a partition-table change, and only `firmware.factory.bin` over USB can install that.

The env inherits `smalltv_esp32` through `extends` and interpolates that env's `build_flags` and `lib_deps` instead of restating them, so anything added to the base env reaches both images. It adds `-D SMALLTV_ESP32_WG`, which selects the matching `UPDATE_ASSET` and `FW_VARIANT` in `src/config.h`, so a tunnel device self-updates to the tunnel image and a plain one stays plain. Everything else, including the board pin map, still keys off `SMALLTV_ESP32`.

`custom_sdkconfig` is inherited unchanged, which keeps build times down: pioarduino keeps one `sdkconfig.defaults` per project and rebuilds the whole Arduino/IDF framework whenever its hash changes. The two envs hash the same, so building them one after the other costs one framework build.

## Footprint

Measured as the flashable `firmware.bin` of the v3.15.0 release assets, which CI builds, and which an OTA slot must hold:

| Build | `firmware.bin` | Slot | Used | Free |
|-------|---------------|------|------|------|
| `smalltv` | 955,888 B | 1,044,464 B | 91.5% | 88,576 B |
| `smalltv_lean` | 783,584 B | 1,044,464 B | 75.0% | 260,880 B |
| `smalltv_c2` | 1,564,592 B | 1,572,864 B | 99.5% | 8,272 B |
| `smalltv_esp32` | 1,552,736 B | 1,572,864 B | 98.7% | 20,128 B |
| `smalltv_esp32_wg` | 1,544,640 B | 1,572,864 B | 98.2% | 28,224 B |
| `smalltv_esp32_8mb` | 1,646,768 B | 2,228,224 B | 73.9% | 581,456 B |

The C2 image is within 80 bytes of the 8,192-byte floor below, so a change that adds code to it has to make room on the C2 first.

The loader, `smalltv-mod-loader.bin`, is 315,920 B.

The ESP8266 slot comes from `eagle.flash.4m1m.ld`, the 4 MB ESP32 slot from `partitions/smalltv_4mb_ota.csv` and the Pro's from `partitions/smalltv_8mb_ota.csv`. The mascot frame data lives in flash, not the heap.

CI checks every image against its slot on each build (`tools/ci_checks.py size`) and fails the build when an image has less than 8,192 bytes free, so no image that cannot be installed over the air is published. After a local `pio run`, `python tools/ci_checks.py size --min-free 8192 --allow-missing` runs the same check on the envs you built.

The PC-side usage daemon is a separate repo: [clawdmeter-daemon](https://github.com/giovi321/clawdmeter-daemon).
