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

Open-source firmware for the GeekMagic SmallTV, a desk cube with a 1.54" colour screen, and five related devices. It replaces the stock apps with a stock ticker, a Claude usage meter, a plane radar and a rain radar, plus Home Assistant screens, theme clocks and notifications. You set it up in a built-in web UI, and it updates over WiFi.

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
  <img src="docs/public/assets/screen4.svg" alt="The rain radar scope: heavy rain over Brest in RainViewer's colours, range rings, the city as a green dot with its name, and the timeline" width="311" />
</p>

## Features

- [Stock and crypto ticker](https://giovi321.github.io/smalltv-mod/features/ticker/): price, change and a sparkline for up to 8 symbols, from Yahoo Finance, cash.ch or your own webhook, with an optional portfolio P/L page
- [Claude usage meter](https://giovi321.github.io/smalltv-mod/features/usage/): your 5-hour and 7-day usage with reset countdowns and an animated mascot, sent by [clawdmeter-daemon](https://github.com/giovi321/clawdmeter-daemon) on your PC
- [Plane radar](https://giovi321.github.io/smalltv-mod/features/radar/): nearby aircraft on a scope centred on you, from adsb.fi, adsb.lol, a local ADS-B receiver or a webhook. On the ESP8266 the public feeds need a [relay](https://giovi321.github.io/smalltv-mod/features/radar-relay/) ([#140](https://github.com/giovi321/smalltv-mod/issues/140)), and 3.14.1 or later
- [Rain radar](https://giovi321.github.io/smalltv-mod/features/rain/): the last 2 hours of rain around you from RainViewer, animated, with an optional wind arrow
- [Home Assistant screens](https://giovi321.github.io/smalltv-mod/features/ha/): a JSON draw list published over MQTT becomes a full screen
- [Theme clocks](https://giovi321.github.io/smalltv-mod/features/themes/): installable `.stheme` clock faces, designed in [SmallTV Studio](https://giovi321.github.io/smalltv-studio/)
- [Notifications](https://giovi321.github.io/smalltv-mod/features/notify/): one HTTP request puts a message on the screen for a few seconds
- [Sunrise and sunset brightness](https://giovi321.github.io/smalltv-mod/features/sun/), a night schedule (with an optional warm tint), an optional web password, and a [WireGuard tunnel](https://giovi321.github.io/smalltv-mod/features/wireguard/) on the ESP32 boards

Not every image has every feature. The lean ESP8266 image, for example, leaves out Home Assistant screens, the usage meter and theme clocks for more heap. See [Which release file to download](https://giovi321.github.io/smalltv-mod/reference/release-assets/).

## Supported devices

| Device | Chip | First install |
|---|---|---|
| SmallTV | ESP8266 | Upload `smalltv-mod-firmware.bin` on the stock web UI's update page |
| SmallTV-ultra | ESP8266 | Upload `smalltv-mod-loader.bin` first, then the firmware ([why](https://giovi321.github.io/smalltv-mod/getting-started/flashing/)) |
| SDPro Smart Weather Clock | ESP8266 | The loader renamed `SDP_loader.bin`, then the firmware ([#76](https://github.com/giovi321/smalltv-mod/issues/76)) |
| SmallTV, "smart weather clock" look | ESP32-C2 | `smalltv-mod-firmware-c2.factory.bin` over USB-C with esptool |
| NMMiner NM-TV-154 | ESP32 | `smalltv-mod-firmware-esp32.factory.bin` over USB with esptool ([#1](https://github.com/giovi321/smalltv-mod/issues/1)) |
| GeekMagic SmallTV Pro | ESP32, 8 MB | Upload `smalltv-mod-firmware-esp32-pro.bin` on the stock web UI's update page |

The binary and the install method differ per device, so check yours first: [Hardware and variants](https://giovi321.github.io/smalltv-mod/getting-started/hardware/) has photos, the tell-tale signs of each board and the pin maps. Back up the stock image before you flash; the [Flashing guide](https://giovi321.github.io/smalltv-mod/getting-started/flashing/) has the commands. After the first install, every device updates from the web UI's System tab.

## Get started

1. Download the image for your device from the [Releases](https://github.com/giovi321/smalltv-mod/releases) page and flash it as in the table above
2. On first boot, join the open `SmallTV-Setup` hotspot. If no page opens, browse to `http://192.168.4.1`
3. In the **WiFi** tab, pick your 2.4 GHz network and save. The device reboots and shows its address
4. Open that address and choose a mode

The [first-time setup guide](https://giovi321.github.io/smalltv-mod/getting-started/setup/) walks through every tab. If someone gave you a device that is already set up, start with the [user manual](https://giovi321.github.io/smalltv-mod/manual/quick-start/).

## Building from source

With [PlatformIO](https://platformio.org/), `pio run -e smalltv` builds the ESP8266 image. The other envs are `smalltv_lean`, `smalltv_c2`, `smalltv_esp32`, `smalltv_esp32_wg`, `smalltv_esp32_8mb` and `smalltv_loader`. CI builds every image on each push, so the latest build is also in the Actions tab. See [Building from source](https://giovi321.github.io/smalltv-mod/reference/building/) for the project layout and the build options for forks.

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
- Rain radar data by [RainViewer](https://www.rainviewer.com) ([personal use](https://www.rainviewer.com/api/weather-maps-api.html), attribution required). The city reference dots embed [GeoNames](https://www.geonames.org) `cities5000` ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)). The wind arrow uses [Open-Meteo](https://open-meteo.com) data ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/))
- The Claude usage mode reimplements [clawdmeter](https://github.com/HermannBjorgvin/Clawdmeter) for this hardware. The mascot frames come from [claudepix](https://claudepix.vercel.app)
- Libraries: [Arduino_GFX](https://github.com/moononournation/Arduino_GFX), [ArduinoJson](https://arduinojson.org/)

## Disclaimer

This firmware and the companion daemon are provided as-is, with no warranty of any kind. You flash and use them at your own risk, including the risk of bricking the device. You are responsible for checking that your use complies with the terms of any service it connects to, including Anthropic's terms for the Claude usage meter and the terms of the market and flight data feeds. Nothing in this repo is legal advice. This project is not affiliated with or endorsed by GeekMagic, Anthropic, or any data provider.

## License

[WTFPL](LICENSE). Do What The F*ck You Want To Public License.
