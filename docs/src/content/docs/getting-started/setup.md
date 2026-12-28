---
title: First-time setup
description: Join WiFi, reach the web UI, and configure what the SmallTV shows.
---

On first boot the device has no WiFi saved, so it starts its own hotspot and waits for you to give it your network. Everything after that happens in the web UI.

## Join WiFi

1. On first boot the screen shows **SETUP MODE** and the device creates an open hotspot named `SmallTV-Setup`
2. Join it from your phone or PC. A captive portal should open by itself. If it does not, browse to `http://192.168.4.1`
3. Open the **WiFi** tab, press **Scan**, pick your 2.4 GHz network, enter the password and press **Save and connect**. The device reboots and joins your network. You can save up to 4 networks, and at boot the device joins the strongest one it can see
4. At boot the screen shows the joined network, the IP and the `http://<hostname>.local` address. Browse to either address. New devices get a unique default hostname like `smalltv-3fa2`, so several SmallTVs can share a network. You can rename it in the WiFi tab

The ESP8266 is 2.4 GHz only. A hotspot (AP) password needs at least 8 characters. Leave it blank for an open hotspot.

## Add something to show

Open the **Ticker** tab and add a few tickers, for example `AAPL`, `NESN.SW` or `BTC-USD`. Each ticker has its own data source. The default is Yahoo Finance, so prices appear within a few seconds with no server to set up. Swiss instruments that Yahoo lacks can use cash.ch, and a custom webhook lets you run your own source. [Data sources](/smalltv-mod/reference/data-sources/) lists them all.

## Web UI reference

The UI is a single page served by the device. Saving applies most changes at once. Changing the WiFi network reboots the device. The header shows a chip naming the board the firmware targets (ESP8266, ESP32-C2 or ESP32). [Settings explained](/smalltv-mod/manual/settings/) describes every option in plain language.

### Status

Live device info: mode, IP, signal, free heap and the largest free block, uptime, the last reset reason, the radar's last poll and, where the firmware has the WireGuard client, the tunnel state. After a crash it also shows a **Last crash** line (v3.5.0 or later). A Home Assistant line appears when that feature is not running as set. `GET /api/status` returns the same values, see [HTTP API](/smalltv-mod/reference/http-api/).

### WiFi

Scan and save up to 4 networks. The device joins the strongest visible one at boot and switches to the others if the connection drops. The tab also sets the device hostname (its `.local` mDNS name), the setup hotspot name and password, and, on builds that have it, the [WireGuard tunnel](/smalltv-mod/features/wireguard/).

### Display

- The mode selector lists each feature under the name of its tab (Ticker, AxeOS, Clawdmeter, Radar, Rain, Calendar, Home Assistant, Theme clock), plus Carousel, which rotates through the ticked features on a timer. A build without a feature leaves it out of the list
- Brightness with optional auto-brightness, orientation and backlight polarity
- The **Theme clocks** card installs, selects and removes `.stheme` packages (see [Theme clocks](/smalltv-mod/features/themes/))
- On the SmallTV Pro and the NM-TV-154, a **Button** card sets what a short tap and a long press of the touch button do, and the button's sensitivity

#### Colour

Red, Green and Blue gain per channel (50 to 150 percent, 100 being the untouched image), a colour-order switch for panels that show red and blue swapped, and an invert toggle for panels that look like a negative. The units do not all have the same panel, so two devices on this firmware side by side can show the same colour visibly differently. Changes apply as soon as you save.

#### Clock and night mode

The "Clock & night mode" card sets a timezone by IANA name (`Europe/Rome`, `Europe/Zurich`, `America/New_York` and so on) from a dropdown. DST is handled automatically. Enabling the nightly window adds a From and To time (HH:MM) and a night brightness. 0 turns the backlight off, and any other value dims it. Night mode is off by default. The device keeps rendering behind the dimmed or dark backlight without sleeping, so WiFi, the web UI and usage push stay up.

Night mode switches on only once NTP has confirmed the clock within the last few minutes. If NTP cannot be reached, the screen stays on and the device keeps retrying until it syncs or the window ends in the morning, so a device that never reaches NTP is never left dark. NTP runs only when something needs it: night mode, the sunrise and sunset schedule, a theme clock on screen or in the carousel, or a WireGuard tunnel, which cannot handshake without a correct clock. On an ESP8266 with cash.ch tickers, the NTP client can leave too little heap for the cash.ch TLS handshake. See [A ticker stopped working after I turned on night mode](/smalltv-mod/manual/troubleshooting/#a-ticker-stopped-working-after-i-turned-on-night-mode) for the fixes.

### Ticker

The live value of every ticker is at the top, with a "Refresh data now" button that forces a poll. Below it are up to 8 tickers, each with its own data source (Yahoo Finance, cash.ch, GitHub or your webhook).

- `symbol` depends on the source: a Yahoo ticker (`AAPL`, `NESN.SW`, `BTC-USD`, `EURUSD=X`), a cash.ch listing key for cash.ch or GitHub (the built-in finder turns a cash.ch link or ISIN into one), or whatever your webhook expects
- `name` is an optional label that overrides the source's own name
- Optional `qty` and per-unit `cost` turn a ticker into a position: its page gains a P/L line and a portfolio summary page joins the rotation

The tab also sets the chart timeframe and point count, the rotation and refresh intervals, the colour scheme and which fields to draw.

### Home Assistant

The MQTT card: broker host, port, an optional username and password, and how long each screen stays up. A blank host switches the feature off, and switching it on or off takes effect after a restart. **Clear screens** wipes every screen from the device and the broker's retained copies. See [Home Assistant screens](/smalltv-mod/features/ha/). The lean ESP8266 image has no Home Assistant tab.

### System

Check for and install the newest GitHub release (every board fetches its own image), upload a firmware file by hand, export or import the full device configuration as a JSON file, put the page behind a password, reboot, or factory reset. With a web password set, the exported file contains the WiFi passwords and the WireGuard private key in clear text, so treat it like a password. Without one (from v3.22.0) the export leaves the secrets out.

## Modes

Each mode has its own page:

- [Stock and crypto ticker](/smalltv-mod/features/ticker/)
- [AxeOS miner](/smalltv-mod/features/miner/) (not in the standard ESP8266 image)
- [Claude usage meter](/smalltv-mod/features/usage/)
- [Plane radar](/smalltv-mod/features/radar/)
- [Rain radar](/smalltv-mod/features/rain/)
- [Calendar](/smalltv-mod/features/calendar/)
- [Home Assistant screens](/smalltv-mod/features/ha/)
- [Theme clocks](/smalltv-mod/features/themes/)

Remote access over a tunnel is not a mode, and has its own page: [WireGuard VPN](/smalltv-mod/features/wireguard/).
