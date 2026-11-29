<p align="center">
  <img src="docs/src/assets/logo.svg" alt="smalltv-mod" width="96" />
</p>

<h1 align="center">smalltv-mod</h1>

<p align="center">
  <a href="https://github.com/giovi321/smalltv-mod/actions/workflows/build.yml"><img src="https://github.com/giovi321/smalltv-mod/actions/workflows/build.yml/badge.svg?branch=main&amp;event=push" alt="Build"></a>
  <a href="https://github.com/giovi321/smalltv-mod/actions/workflows/docs.yml"><img src="https://github.com/giovi321/smalltv-mod/actions/workflows/docs.yml/badge.svg?branch=main&amp;event=push" alt="Docs"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-WTFPL-blue.svg" alt="License: WTFPL"></a>
  <img src="https://img.shields.io/badge/platform-ESP8266%20%7C%20ESP32--C2%20%7C%20ESP32-informational" alt="ESP8266, ESP32-C2, and ESP32">
</p>

<p align="center">
  <a href="https://giovi321.github.io/smalltv-mod/"><img src="https://img.shields.io/badge/Read_the_docs-2563eb?style=for-the-badge&logo=readthedocs&logoColor=white" alt="Read the documentation"></a>
</p>

<p align="center"><b>Related projects</b></p>

<div align="center">
<table>
  <tr>
    <td align="center"><a href="https://giovi321.github.io/smalltv-studio/"><img src="https://img.shields.io/badge/SmallTV_Studio-1f2937?style=for-the-badge&amp;logo=data%3Aimage%2Fsvg%2Bxml%3Bbase64%2CPHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHZpZXdCb3g9IjAgLTYgNzAgNzAiIHJvbGU9ImltZyIgYXJpYS1sYWJlbD0ic21hbGx0di1zdHVkaW8iPgogIDxyZWN0IHg9IjciIHk9IjEzIiB3aWR0aD0iNTAiIGhlaWdodD0iMzgiIHJ4PSI2IiBmaWxsPSJub25lIiBzdHJva2U9IiMyMmM1NWUiIHN0cm9rZS13aWR0aD0iMyIvPgogIDxwb2x5bGluZSBwb2ludHM9IjE1LDM4IDIzLDMwIDMwLDM0IDM3LDIyIDQ0LDI4IDUwLDIwIiBmaWxsPSJub25lIiBzdHJva2U9IiMyMmM1NWUiIHN0cm9rZS13aWR0aD0iMyIgc3Ryb2tlLWxpbmVjYXA9InJvdW5kIiBzdHJva2UtbGluZWpvaW49InJvdW5kIi8%2BCiAgPHBhdGggZD0iTTI0IDUxIEwyNCA1NyBNNDAgNTEgTDQwIDU3IiBzdHJva2U9IiMyMmM1NWUiIHN0cm9rZS13aWR0aD0iMyIgc3Ryb2tlLWxpbmVjYXA9InJvdW5kIi8%2BCiAgPHBhdGggZD0iTTIwIDU3IEwyOCA1NyBNMzYgNTcgTDQ0IDU3IiBzdHJva2U9IiMyMmM1NWUiIHN0cm9rZS13aWR0aD0iMyIgc3Ryb2tlLWxpbmVjYXA9InJvdW5kIi8%2BCiAgPHBvbHlnb24gcG9pbnRzPSI1MCwyMCA1OC4xMywxOC4yMyA1MS43NywxMS44NyIgZmlsbD0iI2Y1Yzc4ZSIvPgogIDxwb2x5Z29uIHBvaW50cz0iNTAsMjAgNTMuNDksMTkuMjQgNTAuNzYsMTYuNTEiIGZpbGw9IiMyMmM1NWUiLz4KICA8cG9seWdvbiBwb2ludHM9IjU4LjEzLDE4LjIzIDYzLjc5LDEyLjU4IDU3LjQyLDYuMjEgNTEuNzcsMTEuODciIGZpbGw9IiNmNTllMGIiLz4KICA8cG9seWdvbiBwb2ludHM9IjYzLjc5LDEyLjU4IDY1LjkxLDEwLjQ1IDU5LjU1LDQuMDkgNTcuNDIsNi4yMSIgZmlsbD0iIzk0YTNiOCIvPgogIDxwb2x5Z29uIHBvaW50cz0iNjUuOTEsMTAuNDUgNjguNzQsNy42MyA2Mi4zNywxLjI2IDU5LjU1LDQuMDkiIGZpbGw9IiNmNDcyYjYiLz4KPC9zdmc%2BCg%3D%3D" alt="SmallTV Studio"></a><br><sub>Browser editor for theme clocks</sub></td>
    <td align="center"><a href="https://github.com/giovi321/clawdmeter-daemon"><img src="https://img.shields.io/badge/clawdmeter--daemon-1f2937?style=for-the-badge&amp;logo=claude&amp;logoColor=d97757" alt="clawdmeter-daemon"></a><br><sub>Sends your Claude usage to the device</sub></td>
  </tr>
</table>
</div>

> Not affiliated with GeekMagic or Anthropic. This firmware replaces the stock firmware entirely.

The GeekMagic SmallTV is a cheap desk cube with a 1.54" colour screen, an ESP chip and a USB-C port. This firmware replaces the stock apps. It shows a stock and crypto ticker with prices, change and a sparkline, a Claude usage meter with an animated mascot and your 5-hour and 7-day usage bars, a live plane radar centred on your location, and a rain radar of the last 2 hours around you. You switch between them, and the Home Assistant screens and theme clocks below, in a built-in web UI, and the device updates over WiFi. Not every image has every feature: see [Get the firmware](#get-the-firmware).

One codebase builds for four board targets, as six firmware images covering six devices:

- The original SmallTV runs an ESP8266
- The SmallTV-ultra has the same ESP-12F hardware and screen, but its stock "Ultra" firmware and flash partitions block a normal OTA of this image, so it takes a two-step loader install (see [Flashing](#flashing))
- The SDPro Smart Weather Clock is an unbranded SmallTV-ultra clone sold on AliExpress and Temu with `SDPro_V1.x` firmware. It is the same ESP8266 hardware and installs the same way. A community tester confirmed it works in [issue #76](https://github.com/giovi321/smalltv-mod/issues/76)
- A second version with the same "smart weather clock" look uses an ESP32-C2 (ESP8684)
- The NMMiner NM-TV-154 (PCB marked "NM-TV-Miner") is a classic-ESP32 BTC lottery miner in the same cube with the same screen. A community tester confirmed it works in [issue #1](https://github.com/giovi321/smalltv-mod/issues/1)
- The GeekMagic SmallTV Pro is a classic ESP32 with 8 MB flash and a touch button, confirmed working on hardware

Find yours in the table below.

<p align="center">
  <img src="docs/public/assets/screen.svg" alt="The SmallTV running its three modes: stock ticker, Claude usage, and plane radar" width="900" />
</p>

<p align="center">
  <img src="docs/public/assets/screen2.svg" alt="Three more SmallTV screens: a Home Assistant screen pushed over MQTT, a notification overlay, and the Pixel Room theme clock" width="900" />
</p>

<p align="center">
  <img src="docs/public/assets/screen3.svg" alt="Three more SmallTV screens: a portfolio summary with per-position P/L and a total, the Claude usage meter in its 7-day-only layout with an even-pace marker, and the first-boot setup screen telling you to join the SmallTV-Setup hotspot" width="900" />
</p>

<p align="center">
  <img src="docs/public/assets/screen4.svg" alt="The rain radar scope: heavy rain over Brest in RainViewer's colours, range rings and crosshair, the city as a green dot with its name, and the timeline" width="311" />
</p>

## Which one do I have

Check the board before you build, because the variants flash differently.

| | SmallTV (ESP8266) | SmallTV-ultra | SDPro Smart Weather Clock | SmallTV (ESP32-C2) | NM-TV-154 (ESP32) | SmallTV Pro (ESP32) |
|---|---|---|---|---|---|---|
| Photo | <img src="docs/public/assets/product-8266.png" alt="The SmallTV (ESP8266)" width="240"> | <img src="docs/public/assets/product-ultra.png" alt="The SmallTV-ultra" width="240"> | <img src="docs/public/assets/product-sdpro.png" alt="The SDPro Smart Weather Clock" width="240"> | <img src="docs/public/assets/product-c2.png" alt="The SmallTV (ESP32-C2)" width="240"> | <img src="docs/public/assets/product-esp32.png" alt="The NM-TV-154 (ESP32)" width="240"> | <img src="docs/public/assets/product-pro.png" alt="The GeekMagic SmallTV Pro" width="240"> |
| MCU | ESP-12F (ESP8266), 4 MB flash | same ESP-12F (ESP8266), 4 MB flash | ESP-12 (ESP8266), 4 MB flash | ESP32-C2 / ESP8684, 4 MB flash | ESP32-WROOM-32E, 4 MB flash | classic ESP32, 8 MB flash |
| Build env | `smalltv`, or `smalltv_lean` | `smalltv` (same image, `smalltv_loader` to install) | `smalltv` (same image, `smalltv_loader` to install) | `smalltv_c2` | `smalltv_esp32`, or `smalltv_esp32_wg` | `smalltv_esp32_8mb` |
| Display | 1.54" 240×240 IPS ST7789 | same panel | same panel and pin map | same panel, RGB order | same panel | same panel |
| Flashing | OTA from the stock web UI, or UART header | two-step [loader](#flashing) then OTA, or UART | the same two steps with the loader renamed to `SDP…`, or UART | USB-C via the onboard CH340C (esptool) | USB via esptool | OTA from the stock web UI, or UART header |
| WireGuard VPN | no, the chip has neither the flash nor the heap | no, same chip | no, same chip | yes | yes, in the separate `-esp32-wg` image; the default image leaves it out to keep flash headroom | yes, the 8 MB layout has room to spare |
| Tell-tale | ESP8266 module, no USB-serial chip | stock firmware branded "Ultra", OTA of this image fails with "Not Enough Space" | stock firmware `SDPro_V1.x`, whose update page refuses a file name not starting with `SDP`; USB-C is power only | CH340C chip next to the USB-C port | PCB reads "NM-TV-Miner" | sold as "SmallTV Pro", touch button on top |

The photos show each unit's stock firmware, and the screens differ by model and firmware version (the ultra ships as a weather clock, the original as a ticker, and so on). Use the screen as a first clue, then confirm with the tell-tale row, because the binary and the install method differ per model. A CH340C chip beside the USB-C port and a main chip marked ESP8684 mean the ESP32-C2 model. Teardown photos and pin maps are in [Hardware and variants](https://giovi321.github.io/smalltv-mod/getting-started/hardware/).

## What it does

### Stock and crypto ticker

Price, absolute change, percent change with an up or down arrow, and a sparkline. Up to 8 symbols rotate on a timer. Data comes from Yahoo Finance over HTTPS with no backend, from cash.ch for Swiss instruments Yahoo does not carry (structured products, AMCs, tracker certificates), or from your own webhook. Stocks, ETFs, Swiss equities (`NESN.SW`), crypto (`BTC-USD`) and FX (`EURUSD=X`) all work. Add a quantity and cost basis to a ticker and it shows your P/L, with a portfolio summary page in the rotation.

### Claude usage meter

An animated pixel mascot plus your 5-hour and 7-day usage as large percentages with fill bars and reset countdowns. It needs the [clawdmeter-daemon](https://github.com/giovi321/clawdmeter-daemon) running on your PC, which reads the usage and sends it over WiFi. Without data, the mascot plays an idle animation until data comes back. Plans without a 5-hour limit can hide that card in the web UI and get a single 7-day layout with an even-pace marker. With several devices, the daemon finds them over mDNS and pushes to all of them.

### Plane radar

A scope centred on your location shows nearby aircraft as heading triangles, speed vectors and callsign or altitude labels, from the free [adsb.lol](https://adsb.lol) or [adsb.fi](https://adsb.fi) APIs or a LAN webhook. Marker size, an altitude filter, label decluttering and [the radar colours](https://giovi321.github.io/smalltv-mod/features/radar/#display-options) are configurable. The default colours match the original palette. On the ESP8266 neither public feed works directly since November 2026 ([#140](https://github.com/giovi321/smalltv-mod/issues/140)), so it needs a [relay](https://giovi321.github.io/smalltv-mod/features/radar-relay/) on your network. On the ESP8266, 3.14.0 sends no radar request at all, the webhook's included, so every poll ends in `connect failed` with `http` -2. The fix ([#161](https://github.com/giovi321/smalltv-mod/pull/161)) is in 3.14.1. Firmware up to 3.13.1 is not affected.

### Rain radar

The last 2 hours of rain around your location as a RainToday-style scope: range rings, crosshair, north, nearby cities as reference dots, the rain in RainViewer's own colours, a timeline at the bottom, and an optional wind arrow showing where the rain is heading. Rain data comes from [RainViewer](https://www.rainviewer.com) (no API key), refreshed every 15 minutes and animated between refreshes. Wind data comes from [Open-Meteo](https://open-meteo.com). Every image has it, the ESP8266 lean and standard ones included, except the NM-TV-154's `-esp32-wg`, whose slot has no room for it next to WireGuard. On the standard ESP8266 image it works on devices without a heavy theme: the decode stops rather than take the heap under 4 KB.

### Home Assistant screens over MQTT

Publish a small JSON draw list to a LAN broker and the device shows it as a full 240×240 screen. Each carousel slot gets one retained message, and the device rotates through them. The lean ESP8266 image leaves this out. See [Home Assistant screens](https://giovi321.github.io/smalltv-mod/features/ha/).

### Custom theme clocks

Install declarative `.stheme` packages from the Display tab: background images, animated sprites, clock and date text, scrolling text, simple and rounded shapes, and bounded JSON data fields such as `{weather.temp}`. Spec 2 themes add packaged antialiased fonts, list elements, the age of fetched data, `show` rules that hide or rotate layers by value or by the clock, and animation frames picked by a value. Themes live in storage, so a new theme needs no firmware rebuild. Notifications draw on top of them. The lean ESP8266 image leaves themes out. Design your own in [SmallTV Studio](https://giovi321.github.io/smalltv-studio/), a browser editor with nothing to install, or start from [Pixel Room](examples/themes/pixel-room.stheme). See the [theme authoring guide](https://giovi321.github.io/smalltv-mod/features/themes/).

### Notifications over HTTP

One `POST /api/notify` from any script takes over the screen with an animation and a message for a few seconds, then puts back what was showing. There are five presets (info, warning, alert, done, waiting), a priority queue and scrolling labels. See [Notifications](https://giovi321.github.io/smalltv-mod/features/notify/).

### Brightness that follows the sun

Give the device a location and it computes sunrise and sunset itself, then fades the screen down at sunset and back up at sunrise. You set the lowest level and both fade lengths in the web UI, and choose which wins when the schedule overlaps night mode. Nothing is fetched for it, but it needs the clock (NTP). See [Sunrise and sunset brightness](https://giovi321.github.io/smalltv-mod/features/sun/).

### Web UI

Join WiFi (up to 4 saved networks), pick a mode or a carousel that rotates through them, manage the symbol list, set brightness, orientation and the panel's colour balance, set an NTP timezone and a nightly dimming schedule (night brightness, 0 = screen off), and back up or restore the whole configuration as a file. First boot creates a `SmallTV-Setup` hotspot with a captive portal.

### WireGuard VPN

On the ESP32-C2, the SmallTV Pro and the NM-TV-154, a built-in tunnel lets you reach the device from outside your LAN without forwarding its plain-HTTP port to the internet. You configure it in the WiFi tab: private key, peer public key, endpoint, tunnel address, allowed IPs. After three crash reboots in a row the tunnel stays down at the next boot, so a bad tunnel config cannot lock you out of the settings page. The ESP8266 boards cannot run it. The NM-TV-154 image is the tightest fit of the three ESP32 boards, so there it ships as a second image. See [WireGuard VPN](https://giovi321.github.io/smalltv-mod/features/wireguard/) for the numbers.

### Touch button

The classic-ESP32 boards (SmallTV Pro and NM-TV-154) have a capacitive button (GPIO32, touch channel T9). It reads as pressed when its `touchRead()` value drops below a share of an idle baseline calibrated at boot, so no fixed threshold is hard-coded. A median-of-three read, hysteresis and a debounce reject touch glitches. A short tap and a long press (held ≥ 600 ms) each run an action you choose in the Button card of the web UI:

- Do nothing
- Blink the screen off for ~1 s
- Home: jump to the first page and resume the carousel
- Next: go to the next page and pause the carousel on it
- Show the network and IP screen briefly
- Wake the screen to full brightness for a few seconds, lifting the nightly dimming
- Acknowledge the active notification overlay so it clears at once

The touch sensitivity (50 to 99 % of the baseline) is set in the same card. The card appears only on a board that wires a button.

### Optional password on the web UI

Off by default. Set a password in the System tab (typed twice) and the settings page, the API and the firmware upload sit behind HTTP digest auth, which keeps the password off the wire on a plain-HTTP LAN. The clawdmeter push endpoint stays open, since the daemon cannot send credentials and can only change what the screen shows. A "Remove password" button turns the password off while you can still log in. The only recovery from a forgotten password is reflashing over a cable.

### Updates over WiFi

Every board can pull the newest release from GitHub from the web UI's System tab, or take a firmware upload from the browser. On the ESP8266 the download runs at boot, and the device reboots twice.

ESP8266 devices on firmware 2.6.1 or older cannot self-update: the updater in those versions is broken and fails with "connection failed". Update them once by hand: upload `smalltv-mod-firmware.bin` from the [Releases page](https://github.com/giovi321/smalltv-mod/releases) in the System tab. From 2.7.0 on, self-update works on every board.

## Design your own clock face

[SmallTV Studio](https://github.com/giovi321/smalltv-studio) is a visual editor for theme clocks. [Open it in your browser](https://giovi321.github.io/smalltv-studio/). There is nothing to install, and nothing leaves your machine except what you send to your own SmallTV. Stack text, image, animation and shape layers on a 240×240 canvas, preview the clock at any simulated time, bind fields to JSON data sources, then export a `.stheme` package or send it to the device over WiFi. Pixel Room, Terminal Ops and Live Status are included as starting examples.

<p align="center">
  <a href="https://giovi321.github.io/smalltv-studio/"><img src="docs/public/assets/studio.png" alt="SmallTV Studio editing the Pixel Room theme: layer list, live 240×240 canvas, and the clock layer's inspector" width="900" /></a>
</p>

<p align="center">
  <a href="https://giovi321.github.io/smalltv-studio/"><img src="https://img.shields.io/badge/Open_SmallTV_Studio-22c55e?style=for-the-badge&logoColor=white" alt="Open SmallTV Studio"></a>
</p>

## Get the firmware

You do not need a toolchain. GitHub Actions builds the images for all the boards:

- For every push, open the **Actions** tab, pick the latest `build` run and download the firmware artifact
- Tagged releases (`vX.Y.Z`) have the images attached on the [Releases](../../releases) page

Each release has eleven files. Pick by board first, then by first install or update:

| File | Board | Use it for |
|------|-------|-----------|
| `smalltv-mod-firmware.bin` | SmallTV, SmallTV-ultra, SDPro (ESP8266) | The normal install and every later update |
| `smalltv-mod-firmware-lean.bin` | Same ESP8266 boards | The same device when it needs more heap. HA screens, the usage meter and theme clocks are compiled out |
| `smalltv-mod-loader.bin` | SmallTV-ultra, SDPro (ESP8266) | One-time first install when the stock updater rejects the full image |
| `smalltv-mod-firmware-c2.bin` | SmallTV (ESP32-C2) | Updates |
| `smalltv-mod-firmware-c2.factory.bin` | SmallTV (ESP32-C2) | First install over USB-C |
| `smalltv-mod-firmware-esp32.bin` | NM-TV-154 (ESP32) | Updates |
| `smalltv-mod-firmware-esp32.factory.bin` | NM-TV-154 (ESP32) | First install over USB |
| `smalltv-mod-firmware-esp32-wg.bin` | NM-TV-154 (ESP32) | The same board when you want the WireGuard tunnel. Updates |
| `smalltv-mod-firmware-esp32-wg.factory.bin` | NM-TV-154 (ESP32) | The same, first install over USB |
| `smalltv-mod-firmware-esp32-pro.bin` | SmallTV Pro (ESP32, 8 MB) | First install over the stock web UI, and every later update |
| `smalltv-mod-firmware-esp32-pro.factory.bin` | SmallTV Pro (ESP32, 8 MB) | Direct install or recovery over the UART header |

The names follow one pattern, `smalltv-mod-<image>[-<target>][.factory].bin`. No target suffix means the original ESP8266; `-lean`, `-c2`, `-esp32`, `-esp32-wg`, and `-esp32-pro` name the others. A `.factory` image is the merged bootloader, partition table and app, written at offset `0x0` over a cable. A file without `.factory` is an app image sized for an OTA slot. The System tab shows which variant a device runs, and self-update keeps it on that variant. Details are in [Which release file to download](https://giovi321.github.io/smalltv-mod/reference/release-assets/).

Or [build it yourself](#building-from-source).

## Flashing

The method depends on your board. These are the short steps. The [Flashing guide](https://giovi321.github.io/smalltv-mod/getting-started/flashing/) covers recovery, backups and troubleshooting.

### SmallTV (ESP8266)

The stock firmware has an OTA updater, so you can install without opening the device. Find its IP, browse to `http://<device-ip>/update`, and upload `smalltv-mod-firmware.bin`. Or upload `smalltv-mod-firmware-lean.bin`, which drops Home Assistant screens, the usage meter and theme clocks for about 7 KB more heap. Back up the stock image first if you might want it back.

### SmallTV-ultra

Same ESP8266 hardware, but the stock "Ultra" firmware reserves most of the flash for image storage. Its OTA slot is too small for `smalltv-mod-firmware.bin` and rejects it with `Not Enough Space`. Install in two steps, without soldering:

1. Flash `smalltv-mod-loader.bin` at `http://<device-ip>/update` (it fits the small slot)
2. Join the open `SmallTV-Loader` AP it starts at `192.168.4.1`, then upload `smalltv-mod-firmware.bin` at `http://192.168.4.1/update`

UART is the fallback (`esptool write_flash 0x0 smalltv-mod-firmware.bin`).

### SDPro Smart Weather Clock

Confirmed working in [issue #76](https://github.com/giovi321/smalltv-mod/issues/76). Its stock update page checks only, in the browser, that the file name starts with `SDP`. It takes at most about 550 KB, so the full image does not fit. Rename `smalltv-mod-loader.bin` to `SDP_loader.bin`, upload it through the stock update page, then continue at `http://192.168.4.1/update` as for the SmallTV-ultra. The USB-C port is power only and the unit has no button, so the only recovery from a failed flash is over the ESP-12 UART pads. Before you start, find them and back up the stock image (`esptool read_flash 0x0 0x400000 stock-backup.bin`).

### SmallTV (ESP32-C2)

Flash over the USB-C cable with esptool, which talks to the onboard CH340C. Auto-reset works, so you do not need a button. Back up the stock image first, then write `smalltv-mod-firmware-c2.factory.bin` from the [Releases](../../releases) page:

```bash
# back up the original 4 MB image first
python -m esptool --chip esp32c2 --port COM3 read_flash 0x0 0x400000 stock-backup.bin

# write this firmware (merged image at 0x0)
python -m esptool --chip esp32c2 --port COM3 --baud 921600 write_flash 0x0 smalltv-mod-firmware-c2.factory.bin
```

### NM-TV-154 (ESP32)

Flash over USB with esptool as for the C2, with `--chip esp32` and `smalltv-mod-firmware-esp32.factory.bin` from the [Releases](../../releases) page (or a local `pio run -e smalltv_esp32` build). Back up the stock image first (`read_flash 0x0 0x400000 stock-backup.bin`).

### SmallTV Pro (ESP32, 8 MB)

The board has no USB-serial chip, and the USB-C port is power only. Install over the air from the stock web UI: browse to `http://<device-ip>/update` and upload `smalltv-mod-firmware-esp32-pro.bin`. This firmware's partition layout matches stock, so the stock updater takes it directly. To back up the stock image first, or to recover, open the case and wire a 3.3 V USB-UART adapter to the internal header. The backup is `read_flash 0x0 0x800000 stock-backup.bin`, and a direct install is `write_flash 0x0 smalltv-mod-firmware-esp32-pro.factory.bin`. The backup is recommended because the stock image is not published anywhere.

After the first flash, every board updates from the browser under the web UI's System tab.

## First-time setup

1. On first boot the device shows **SETUP MODE** and creates an open `SmallTV-Setup` hotspot
2. Join it. A captive portal should open. If it does not, browse to `http://192.168.4.1`
3. Open **WiFi**, scan, pick your 2.4 GHz network, enter the password and save. The device reboots and joins the network
4. The screen shows the network, the IP and the `http://<hostname>.local` address. Browse to either address
5. Add a few tickers under **Ticker** (for example `AAPL`, `NESN.SW`, `BTC-USD`). Each ticker has its own source. Yahoo Finance is the default, so it works immediately

The [First-time setup guide](https://giovi321.github.io/smalltv-mod/getting-started/setup/) walks through the web UI tab by tab.

## Documentation

The full docs are at [giovi321.github.io/smalltv-mod](https://giovi321.github.io/smalltv-mod/):

- If you received a device that is already set up, start at the [user manual](https://giovi321.github.io/smalltv-mod/manual/quick-start/). It assumes no technical background
- [Hardware and variants](https://giovi321.github.io/smalltv-mod/getting-started/hardware/) with pin maps for every board
- [Flashing](https://giovi321.github.io/smalltv-mod/getting-started/flashing/) and [first-time setup](https://giovi321.github.io/smalltv-mod/getting-started/setup/)
- The modes: [ticker](https://giovi321.github.io/smalltv-mod/features/ticker/), [Claude usage](https://giovi321.github.io/smalltv-mod/features/usage/), [plane radar](https://giovi321.github.io/smalltv-mod/features/radar/) with its [relay for the ESP8266](https://giovi321.github.io/smalltv-mod/features/radar-relay/), [rain radar](https://giovi321.github.io/smalltv-mod/features/rain/)
- [WireGuard VPN](https://giovi321.github.io/smalltv-mod/features/wireguard/) for reaching the device from outside your network, and [Notifications](https://giovi321.github.io/smalltv-mod/features/notify/) for pushing an alert to the screen
- [Theme clocks](https://giovi321.github.io/smalltv-mod/features/themes/), designed in [SmallTV Studio](https://giovi321.github.io/smalltv-studio/)
- [Home Assistant screens](https://giovi321.github.io/smalltv-mod/features/ha/) and [sunrise and sunset brightness](https://giovi321.github.io/smalltv-mod/features/sun/)
- [Data sources](https://giovi321.github.io/smalltv-mod/reference/data-sources/), [the HTTP API](https://giovi321.github.io/smalltv-mod/reference/http-api/), [building from source](https://giovi321.github.io/smalltv-mod/reference/building/), and [recovery](https://giovi321.github.io/smalltv-mod/reference/recovery/)

## 3D-printed case

A flat desk case with a stand lives in [case/](case/): an STL ready to slice, plus a preview render.

## Building from source

Requires [PlatformIO](https://platformio.org/). Pick the env for your board:

```bash
pio run -e smalltv                 # ESP8266
pio run -e smalltv_lean            # ESP8266, without HA screens, the usage meter or theme clocks
pio run -e smalltv_c2              # ESP32-C2
pio run -e smalltv_esp32           # NM-TV-154 (classic ESP32)
pio run -e smalltv_esp32_wg        # the same, with the WireGuard client
pio run -e smalltv_esp32_8mb       # SmallTV Pro (classic ESP32, 8 MB)
pio run -e smalltv_loader          # ESP8266 loader for the SmallTV-ultra and SDPro
pio run -e smalltv_c2 -t upload    # build + flash the C2 over USB-C
pio device monitor -e smalltv_c2   # serial logs @ 115200
```

The six images and the loader build from one codebase. Two build flags let a fork add a version suffix or leave out the GitHub self-update: see [Build options for forks](https://giovi321.github.io/smalltv-mod/reference/building/#build-options-for-forks). Chip differences live in `src/Platform.h` and the per-board pin headers (`src/board_esp8266.h`, `src/board_esp32c2.h`, `src/board_esp32.h`, `src/board_esp32_pro.h`). The feature code and the web UI are shared by all of them, but the images differ in which features they compile in: the lean ESP8266 image leaves out Home Assistant screens, the usage meter and theme clocks, only the ESP32-C2, SmallTV Pro and `-esp32-wg` images have the WireGuard client, and the `-esp32-wg` image leaves out the rain radar. The web UI hides the tabs of the features an image lacks. `src/Target.h` checks that each env selects exactly one chip, and CI fails any image left with less than 8 KB free in its update slot. See [Building from source](https://giovi321.github.io/smalltv-mod/reference/building/) for the project layout and the ESP32 toolchain notes.

The PC-side usage daemon lives in its own repo: [clawdmeter-daemon](https://github.com/giovi321/clawdmeter-daemon).

## Related projects

[SmallTV Pomodoro](https://github.com/davicorrea0/smalltv-pomodoro) is a separate alternative firmware for the SmallTV-ultra (ESP8266): a Pomodoro timer with a pixel-art tomato, installable clock faces, a weather forecast, a photo and GIF album, and a web panel in English, Portuguese, and Spanish. It replaces the stock firmware as this one does, so a device runs one or the other. Theme spec 2 was worked out with that project in [#31](https://github.com/giovi321/smalltv-mod/issues/31) (closed in November 2026, every item on `main`), with the aim that a clock face designed in [SmallTV Studio](https://giovi321.github.io/smalltv-studio/) runs on both. SmallTV Pomodoro is GPL-3.0 licensed.

## Credits and references

- GeekMagic SmallTV and SmallTV-Pro, the original product and stock firmware ([GeekMagicClock/smalltv-pro](https://github.com/GeekMagicClock/smalltv-pro))
- Pin maps and hardware notes from the ESPHome and Tasmota communities:
  - [ViToni/esphome-geekmagic-smalltv](https://github.com/ViToni/esphome-geekmagic-smalltv)
  - [Installing ESPHome on a new smart weather clock (HA community)](https://community.home-assistant.io/t/installing-esphome-on-new-smart-weather-clock-wifi-weather-station-display/1006172), which documented the ESP32-C2 pin map
  - [Puddle of Code, My Own GeekMagic SmallTV](https://puddleofcode.com/story/my-own-geekmagic-smalltv/)
  - [NMMiner's NM-TV-154 custom firmware guide](https://www.nmminer.com/2026/03/02/how-to-develop-nm-tv-custom-firmware/), which documents the NM-TV-154 pin map
- The plane radar's look reimplements [MatixYo/ESP32-Plane-Radar](https://github.com/MatixYo/ESP32-Plane-Radar), a sonar-style ADS-B radar for a 1.28" round display. The heading triangles, speed vectors, callsign and altitude tags, and rim dots for out-of-range traffic come from that design
- Rain radar data by [RainViewer](https://www.rainviewer.com) ([personal use](https://www.rainviewer.com/api/weather-maps-api.html), attribution required, no API key). The city reference dots embed [GeoNames](https://www.geonames.org) `cities5000` ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)), generated by `tools/make_rain_cities.py`. The optional wind arrow uses [Open-Meteo](https://open-meteo.com) data ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), no API key)
- The Claude usage mode reimplements [clawdmeter](https://github.com/HermannBjorgvin/Clawdmeter) for this hardware. The mascot frames come from [claudepix](https://claudepix.vercel.app)
- Libraries: [Arduino_GFX](https://github.com/moononournation/Arduino_GFX), [ArduinoJson](https://arduinojson.org/)

## Disclaimer

This firmware and the companion daemon are provided as-is, with no warranty of any kind. You flash and use them at your own risk, including the risk of bricking the device. You are responsible for checking that your use complies with the terms of any service it connects to, including Anthropic's terms for the Claude usage meter and the terms of the market and flight data feeds. Nothing in this repo is legal advice. This project is not affiliated with or endorsed by GeekMagic, Anthropic, or any data provider.

## License

[WTFPL](LICENSE). Do What The F*ck You Want To Public License.
