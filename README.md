<p align="center">
  <img src="docs/src/assets/logo.svg" alt="smalltv-mod" width="96" />
</p>

<h1 align="center">smalltv-mod</h1>

<p align="center">
  <a href="https://github.com/giovi321/smalltv-mod/actions/workflows/build.yml"><img src="https://github.com/giovi321/smalltv-mod/actions/workflows/build.yml/badge.svg?branch=main&amp;event=push" alt="Build"></a>
  <a href="https://github.com/giovi321/smalltv-mod/actions/workflows/docs.yml"><img src="https://github.com/giovi321/smalltv-mod/actions/workflows/docs.yml/badge.svg?branch=main&amp;event=push" alt="Docs"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-PolyForm%20Noncommercial%201.0.0-blue.svg" alt="License: PolyForm Noncommercial 1.0.0"></a>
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

Open-source firmware for the GeekMagic SmallTV, a desk cube with a 1.54" colour screen, and six related devices. It replaces the stock apps with a stock ticker, a Claude usage meter, a plane radar and a rain radar, plus Home Assistant screens, theme clocks and notifications. You set it up in a built-in web UI, and it updates over WiFi.

<p align="center">
  <img src="docs/public/assets/screen.svg" alt="The SmallTV showing the stock ticker, the Claude usage meter and the plane radar" width="900" />
</p>

<p align="center">
  <img src="docs/public/assets/screen2.svg" alt="A Home Assistant screen pushed over MQTT, a notification overlay, and the Pixel Room theme clock" width="900" />
</p>

<p align="center">
  <img src="docs/public/assets/screen3.svg" alt="A portfolio summary, the Claude usage meter in its 7-day-only layout, and the first-boot setup screen" width="900" />
</p>

<p align="center">
  <img src="docs/public/assets/screen5.svg" alt="The calendar with the event running now and the next two, the AxeOS miner page with hashrate, temperatures, power, ping and rejected shares, and the rain radar scope over Brest" width="900" />
</p>

## Features

### Screens

<table>
  <tr>
    <td width="33%" valign="top"><a href="https://giovi321.github.io/smalltv-mod/features/ticker/"><img src="docs/public/assets/features/ticker.svg" alt="Sparkline icon" width="48" align="left"></a><b><a href="https://giovi321.github.io/smalltv-mod/features/ticker/">Stock and crypto ticker</a></b><br>
      Price, change and a sparkline for up to 8 symbols, from Yahoo Finance, cash.ch or your own webhook. An optional portfolio P/L page and a six-symbol dashboard</td>
    <td width="33%" valign="top"><a href="https://giovi321.github.io/smalltv-mod/features/usage/"><img src="docs/public/assets/features/usage.svg" alt="Mascot icon" width="48" align="left"></a><b><a href="https://giovi321.github.io/smalltv-mod/features/usage/">Claude usage meter</a></b><br>
      Your 5-hour and 7-day usage with reset countdowns and an animated mascot, sent by <a href="https://github.com/giovi321/clawdmeter-daemon">clawdmeter-daemon</a> on your PC</td>
    <td width="33%" valign="top"><a href="https://giovi321.github.io/smalltv-mod/features/miner/"><img src="docs/public/assets/features/miner.svg" alt="Coin icon" width="48" align="left"></a><b><a href="https://giovi321.github.io/smalltv-mod/features/miner/">AxeOS miner</a></b><br>
      The 10-minute hashrate, temperatures, power, pool latency and rejected share percentage from a local AxeOS-compatible miner. In the lean ESP8266 image and every ESP32 image</td>
  </tr>
  <tr>
    <td width="33%" valign="top"><a href="https://giovi321.github.io/smalltv-mod/features/radar/"><img src="docs/public/assets/features/radar.svg" alt="Radar scope icon" width="48" align="left"></a><b><a href="https://giovi321.github.io/smalltv-mod/features/radar/">Plane radar</a></b><br>
      Nearby aircraft on a scope centred on you, from adsb.fi, adsb.lol, a local ADS-B receiver or a webhook. On the ESP8266 the public feeds need a <a href="https://giovi321.github.io/smalltv-mod/features/radar-relay/">relay</a> (<a href="https://github.com/giovi321/smalltv-mod/issues/140">#140</a>), and 3.14.1 or later</td>
    <td width="33%" valign="top"><a href="https://giovi321.github.io/smalltv-mod/features/rain/"><img src="docs/public/assets/features/rain.svg" alt="Rain radar icon" width="48" align="left"></a><b><a href="https://giovi321.github.io/smalltv-mod/features/rain/">Rain radar</a></b><br>
      The last 2 hours of rain around you from RainViewer, animated, with an optional wind arrow. Not in the NM-TV-154's <code>-esp32-wg</code> image</td>
    <td width="33%" valign="top"><a href="https://giovi321.github.io/smalltv-mod/features/calendar/"><img src="docs/public/assets/features/calendar.svg" alt="Calendar icon" width="48" align="left"></a><b><a href="https://giovi321.github.io/smalltv-mod/features/calendar/">Calendar</a></b><br>
      The next event with a countdown, and the two after it, from a Google, iCloud, Nextcloud or Outlook iCal link or a JSON webhook. On the ESP8266 an HTTPS feed needs a <a href="https://github.com/giovi321/smalltv-mod/tree/main/tools/calendar-relay">relay</a></td>
  </tr>
</table>

### Pushed screens and clock faces

<table>
  <tr>
    <td width="33%" valign="top"><a href="https://giovi321.github.io/smalltv-mod/features/ha/"><img src="docs/public/assets/features/ha.svg" alt="House icon" width="48" align="left"></a><b><a href="https://giovi321.github.io/smalltv-mod/features/ha/">Home Assistant screens</a></b><br>
      A JSON draw list published over MQTT becomes a full screen</td>
    <td width="33%" valign="top"><a href="https://giovi321.github.io/smalltv-mod/features/notify/"><img src="docs/public/assets/features/notify.svg" alt="Warning sign icon" width="48" align="left"></a><b><a href="https://giovi321.github.io/smalltv-mod/features/notify/">Notifications</a></b><br>
      One HTTP request puts a message on the screen for a few seconds</td>
    <td width="33%" valign="top"><a href="https://giovi321.github.io/smalltv-mod/features/notification-packs/"><img src="docs/public/assets/features/notify-anim.svg" alt="Pixel sparks icon" width="48" align="left"></a><b><a href="https://giovi321.github.io/smalltv-mod/features/notification-packs/">Notification animation</a></b><br>
      Install a custom pixel or ASCII effect and pick it with <code>POST /api/notify</code></td>
  </tr>
  <tr>
    <td width="33%" valign="top"><a href="https://giovi321.github.io/smalltv-mod/features/themes/"><img src="docs/public/assets/features/themes.svg" alt="Clock face icon" width="48" align="left"></a><b><a href="https://giovi321.github.io/smalltv-mod/features/themes/">Theme clocks</a></b><br>
      Installable <code>.stheme</code> clock faces with background art, sprites and live values</td>
    <td width="33%" valign="top"><a href="https://giovi321.github.io/smalltv-mod/features/theme-rotation/"><img src="docs/public/assets/features/theme-rotation.svg" alt="Rotating clocks icon" width="48" align="left"></a><b><a href="https://giovi321.github.io/smalltv-mod/features/theme-rotation/">Clock theme rotation</a></b><br>
      Switch between installed faces on a timer or in sync with local time</td>
    <td width="33%" valign="top"><a href="https://giovi321.github.io/smalltv-studio/"><img src="docs/public/assets/features/studio.svg" alt="Editor icon" width="48" align="left"></a><b><a href="https://giovi321.github.io/smalltv-studio/">SmallTV Studio</a></b><br>
      The browser editor where theme clocks are designed, with nothing to install</td>
  </tr>
</table>

### Device

<table>
  <tr>
    <td width="33%" valign="top"><a href="https://giovi321.github.io/smalltv-mod/features/sun/"><img src="docs/public/assets/features/sun.svg" alt="Sun and moon icon" width="48" align="left"></a><b><a href="https://giovi321.github.io/smalltv-mod/features/sun/">Brightness and night</a></b><br>
      Brightness that follows sunrise and sunset, and a night schedule that dims or blanks the screen, with an optional warm tint on the ESP8266</td>
    <td width="33%" valign="top"><a href="https://giovi321.github.io/smalltv-mod/manual/settings/#system"><img src="docs/public/assets/features/password.svg" alt="Padlock icon" width="48" align="left"></a><b><a href="https://giovi321.github.io/smalltv-mod/manual/settings/#system">Web password</a></b><br>
      An optional username and password for the settings page, off by default</td>
    <td width="33%" valign="top"><a href="https://giovi321.github.io/smalltv-mod/features/wireguard/"><img src="docs/public/assets/features/wireguard.svg" alt="Tunnel icon" width="48" align="left"></a><b><a href="https://giovi321.github.io/smalltv-mod/features/wireguard/">WireGuard tunnel</a></b><br>
      Reach the device from outside your network without opening a port, on the ESP32 boards</td>
  </tr>
</table>

Not every image has every feature. The lean ESP8266 image, for example, leaves out Home Assistant screens, the usage meter and theme clocks for more heap. See [Which release file to download](https://giovi321.github.io/smalltv-mod/reference/release-assets/).

## Supported devices

| | SmallTV (ESP8266) | SmallTV-ultra | SDPro Smart Weather Clock | SmallTV (ESP32-C2) | SmallTV (ESP8684, SDC2 board) | NM-TV-154 (ESP32) | SmallTV Pro (ESP32) |
|---|---|---|---|---|---|---|---|
| Photo | <img src="docs/public/assets/product-8266.png" alt="The SmallTV (ESP8266)" width="240"> | <img src="docs/public/assets/product-ultra.png" alt="The SmallTV-ultra" width="240"> | <img src="docs/public/assets/product-sdpro.png" alt="The SDPro Smart Weather Clock" width="240"> | <img src="docs/public/assets/product-c2.png" alt="The SmallTV (ESP32-C2)" width="240"> | <img src="docs/public/assets/product-sdc2.jpg" alt="The SmallTV SDC2 board running smalltv-mod" width="240"> | <img src="docs/public/assets/product-esp32.png" alt="The NM-TV-154 (ESP32)" width="240"> | <img src="docs/public/assets/product-pro.png" alt="The GeekMagic SmallTV Pro" width="240"> |
| MCU | ESP-12F (ESP8266), 4 MB flash | same ESP-12F (ESP8266), 4 MB flash | ESP-12 (ESP8266), 4 MB flash | ESP32-C2 / ESP8684, 4 MB flash | ESP8684H (ESP32-C2), 4 MB flash, 26 MHz crystal | ESP32-WROOM-32E, 4 MB flash | classic ESP32, 8 MB flash |
| Build env | `smalltv`, or `smalltv_lean` | `smalltv` (same image, `smalltv_loader` to install) | `smalltv` (same image, `smalltv_loader` to install) | `smalltv_c2` | `smalltv_c2_sdc2` | `smalltv_esp32`, or `smalltv_esp32_wg` | `smalltv_esp32_8mb` |
| Display | 1.54" 240×240 IPS ST7789 | same panel | same panel and pin map | same panel, RGB order | same panel, other pins | same panel | same panel |
| Flashing | OTA from the stock web UI, or UART header | two-step [loader](https://giovi321.github.io/smalltv-mod/getting-started/flashing/) then OTA, or UART | the same two steps with the loader renamed to `SDP…`, or UART | USB-C via the onboard CH340C (esptool) | over the air through the [CAW Clock installer](https://giovi321.github.io/smalltv-mod/getting-started/flashing/#the-sdc2-board), or the serial pads | USB via esptool | OTA from the stock web UI, or UART header |
| WireGuard VPN | no, the chip has neither the flash nor the heap | no, same chip | no, same chip | yes | yes | yes, in the separate `-esp32-wg` image; the default image leaves it out to keep flash headroom | yes, the 8 MB layout has room to spare |
| Tell-tale | ESP8266 module, no USB-serial chip | stock firmware branded "Ultra", OTA of this image fails with "Not Enough Space" | stock firmware `SDPro_V1.x`, whose update page refuses a file name not starting with `SDP`; USB-C is power only | CH340C chip next to the USB-C port | no USB-serial chip; the stock update page only takes `SDC2…` files | PCB reads "NM-TV-Miner" | sold as "SmallTV Pro", touch button on top |

The binary and the install method differ per device, so check yours first: [Hardware and variants](https://giovi321.github.io/smalltv-mod/getting-started/hardware/) has photos, the tell-tale signs of each board and the pin maps. Back up the stock image before you flash; the [Flashing guide](https://giovi321.github.io/smalltv-mod/getting-started/flashing/) has the commands. After the first install, every device updates from the web UI's System tab.

## Get started

1. Download the image for your device from the [Releases](https://github.com/giovi321/smalltv-mod/releases) page and flash it as in the table above
2. On first boot, join the open `SmallTV-Setup` hotspot. If no page opens, browse to `http://192.168.4.1`
3. In the **WiFi** tab, pick your 2.4 GHz network and save. The device reboots and shows its address
4. Open that address and choose a mode

The [first-time setup guide](https://giovi321.github.io/smalltv-mod/getting-started/setup/) walks through every tab. If someone gave you a device that is already set up, start with the [user manual](https://giovi321.github.io/smalltv-mod/manual/quick-start/).

## Building from source

With [PlatformIO](https://platformio.org/), `pio run -e smalltv` builds the ESP8266 image. The other envs are `smalltv_lean`, `smalltv_c2`, `smalltv_c2_sdc2`, `smalltv_esp32`, `smalltv_esp32_wg`, `smalltv_esp32_8mb` and `smalltv_loader`. CI builds every image on each push, so the latest build is also in the Actions tab. See [Building from source](https://giovi321.github.io/smalltv-mod/reference/building/) for the project layout and the build options for forks.

A flat desk case with a stand is in [case/](case/), as an STL ready to slice.

## Related projects

[SmallTV Pomodoro](https://github.com/davicorrea0/smalltv-pomodoro) is a separate firmware for the SmallTV-ultra, built around a Pomodoro timer. A device runs one or the other. Theme spec 2 was designed with that project ([#31](https://github.com/giovi321/smalltv-mod/issues/31)), so a clock face made in SmallTV Studio runs on both.

## Credits and references

- GeekMagic SmallTV and SmallTV-Pro, the original product and stock firmware ([GeekMagicClock/smalltv-pro](https://github.com/GeekMagicClock/smalltv-pro))
- Pin maps and hardware notes from the ESPHome and Tasmota communities:
  - [ViToni/esphome-geekmagic-smalltv](https://github.com/ViToni/esphome-geekmagic-smalltv)
  - [Installing ESPHome on a new smart weather clock (HA community)](https://community.home-assistant.io/t/installing-esphome-on-new-smart-weather-clock-wifi-weather-station-display/1006172), which documented the ESP32-C2 pin map
  - [Puddle of Code, My Own GeekMagic SmallTV](https://puddleofcode.com/story/my-own-geekmagic-smalltv/)
  - [NMMiner's NM-TV-154 custom firmware guide](https://www.nmminer.com/2026/03/02/how-to-develop-nm-tv-custom-firmware/), which documents the NM-TV-154 pin map
- The plane radar's look reimplements [MatixYo/ESP32-Plane-Radar](https://github.com/MatixYo/ESP32-Plane-Radar): heading triangles, speed vectors, callsign and altitude tags, and rim dots for out-of-range traffic
- Rain radar data by [RainViewer](https://www.rainviewer.com) ([personal use](https://www.rainviewer.com/api/weather-maps-api.html), attribution required). The city reference dots embed [GeoNames](https://www.geonames.org) `cities5000` ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)). The wind arrow uses [Open-Meteo](https://open-meteo.com) data ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)). The map under the radars is made in the browser from [Natural Earth](https://www.naturalearthdata.com) data (public domain)
- The Claude usage mode reimplements [clawdmeter](https://github.com/HermannBjorgvin/Clawdmeter) for this hardware. The mascot frames come from [claudepix](https://claudepix.vercel.app)
- Libraries: [Arduino_GFX](https://github.com/moononournation/Arduino_GFX), [ArduinoJson](https://arduinojson.org/)

## Disclaimer

This firmware and the companion daemon are provided as-is, with no warranty of any kind. You flash and use them at your own risk, including the risk of bricking the device. You are responsible for checking that your use complies with the terms of any service it connects to, including Anthropic's terms for the Claude usage meter and the terms of the market and flight data feeds. Nothing in this repo is legal advice. This project is not affiliated with or endorsed by GeekMagic, Anthropic, or any data provider.

## License

[PolyForm Noncommercial 1.0.0](LICENSE), from release v3.20.0. The firmware is free for personal use, hobby projects, learning, research and non-profit organisations: you can read, change, build and share it for any of those. Commercial use, for example selling devices with this firmware pre-installed or bundling it into a paid product, needs a separate license; open an issue to ask.

- Releases up to and including v3.19.1 stay under the WTFPL. Nothing already published is taken back
- A commercial license never covers a contributor's code without that contributor's written agreement
- Third-party code and data keep their own licenses

The change was announced in [smalltv-mod #200](https://github.com/giovi321/smalltv-mod/issues/200).
