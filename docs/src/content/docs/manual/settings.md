---
title: Settings explained
description: Every tab in the settings page, and every option in it, in plain language.
---

The settings page is a single page with tabs across the top: Status, WiFi, Display, Ticker, AxeOS, Clawdmeter, Radar, Rain, Calendar, Home Assistant, System. Not every device has all of them: the standard ESP8266 image has no AxeOS tab, the lean ESP8266 image has no Clawdmeter or Home Assistant tab, and the NM-TV-154's `-esp32-wg` image has no Rain tab. This page goes through each tab. For the technical reference (data source details, exact request formats) see [Data sources](/smalltv-mod/reference/data-sources/) and each mode's own page.

One button applies everything: **Save settings**, at the bottom of the page, under every tab. Nothing you type takes effect until you press it. If a save fails, a message on the page says why, and the device keeps its previous settings.

## Status

Read-only. It shows the firmware version, whether the device is online, its network name, IP address, signal strength, free memory, uptime since the last restart and the reason for the last restart. On a device with the WireGuard client, a VPN line says whether the tunnel is up. A Radar line says what the radar's last refresh did. A Home Assistant line appears when that feature is not running as set (for example "restart the device").

The live ticker values are at the top of the Ticker tab, next to the settings that produce them.

Free memory, "last reset" and, from v3.5.0, the **Last crash** line shown after a fault help when something is wrong. See [Troubleshooting](/smalltv-mod/manual/troubleshooting/).

## WiFi

**Saved networks**: up to four. Press **Scan networks** to see what is nearby, tap one to fill a row, then type its password. At every start the device joins the saved network with the strongest signal, and switches to another saved one if the connection drops. If you leave a password field blank when editing a saved network, the device keeps the stored password.

Networks must be 2.4 GHz. If your network is not in the scan, see [Troubleshooting](/smalltv-mod/manual/troubleshooting/#my-wifi-network-is-not-in-the-scan-list).

**Device name (hostname)**: the name used in `http://<name>.local`. Every device ships with a unique default like `smalltv-3fa2`, so several units can share a network. You can rename it to something easier to remember (`smalltv-kitchen`). Saving a new name restarts the device.

**WireGuard VPN**: only on devices whose firmware includes it (the ESP32-C2, the SmallTV Pro, and an NM-TV-154 running the `-esp32-wg` image). The tunnel lets you reach the settings page from outside your home network without opening a port to the internet. [WireGuard VPN](/smalltv-mod/features/wireguard/) has the full walkthrough. In short: generate a key pair, paste the private key here and the public key into your VPN server, then fill in the server's public key, its address and port, this device's address inside the tunnel, and the addresses to route through it. The line above the fields shows the tunnel state and names the likely cause when it is not up.

**Setup hotspot (AP)**: the name and password of the temporary network the device creates when it has no WiFi to join, or cannot reach any saved network. Change them if you want a different setup network name. Most people leave this section alone after the first setup.

## Display

**Mode**: which feature is on screen (Ticker, AxeOS, Clawdmeter, Radar, Rain, Calendar, Home Assistant or Theme clock), named after the tab that configures it. Or pick **Carousel** to rotate between the modes you tick below it, staying on each for the number of seconds you set (30 by default). **Theme clock**, **Rain**, **Calendar** and **AxeOS** start unticked in the carousel. Tick Theme clock once a theme is installed. Each mode has its own tab whether or not it is active, so you can set up the ticker and the radar first and switch to Carousel once both are ready.

**Theme clocks**: pick an installed clock face and press **Use theme**, remove one with **Remove**, or choose a `.stheme` file and press **Install .stheme** to add one. Themes are made in [SmallTV Studio](https://giovi321.github.io/smalltv-studio/), and the format is in [Theme clocks](/smalltv-mod/features/themes/). The lean ESP8266 image leaves this card out.

Enable **Rotate clock themes** to [cycle through selected faces](/smalltv-mod/features/theme-rotation/) in display order.

**Screen**:

- Brightness as a percentage (90 by default)
- "Auto-brightness", if your unit has a light sensor, makes the screen follow the room instead of a fixed level
- Orientation, if the device is mounted sideways or upside down
- "Backlight is active-low" fixes a dark screen with the backlight visibly on. It is on by default. Leave it on unless the screen looks wrong

**Colour**: the panels in these devices are not all the same part, so the same firmware can look warm on one unit and green on another. Turn a channel down with the Red, Green and Blue sliders until the screen looks right. 100 percent on all three is the untouched image, and "Reset to 100%" puts it back. Two more controls fix panels that are wired differently: "Colour order" swaps red and blue on a unit that shows them the wrong way round, and "Invert the panel" fixes a screen that looks like a photographic negative. Saving applies the change at once, so you can watch the screen while you adjust.

**Button**: only on the SmallTV Pro and the NM-TV-154, which have a touch button on top. Pick what a short tap and a long press do. A long press runs once the button has been held for a second, without waiting for the finger to lift. The choices: nothing, blank the screen for about a second, go to the first page, go to the next page (this pauses the carousel), show the network address, light the screen at its normal brightness for a few seconds (for example during the night schedule), or clear the notification on screen. The sensitivity is set in the same card.

**Clock & night mode**: pick your timezone by name (for example `Europe/Zurich`) from the dropdown. Daylight saving is applied automatically. **Clock language** (v3.4.0 or later; named Language before v3.18.0) sets the month and weekday names a spec 2 theme shows, and the text of a theme that has one per language. Russian dates need a theme with [an STF2 font containing the Cyrillic letters](/smalltv-mod/features/themes/#russian-dates). Missing names fall back to English. With Russian selected, the calendar screen stays in English. Spec 1 themes always use English. Turn on "Dim or blank the screen on a nightly schedule" to set a from-time, a to-time and a night brightness. A night brightness of 0 turns the backlight off, and any other value dims it. On the ESP8266 boards, "Warm colours at night (less blue)" also cuts the blue while night mode is active (off by default). Set the colour order and the inversion right first: if red and blue are swapped or the screen is a negative, the tint changes the wrong colour. The device needs the internet only at the times it checks the clock, and it stays reachable through the night either way. From v3.4.0 the same card can also make the brightness follow sunrise and sunset (set the device location first, see [Sunrise and sunset brightness](/smalltv-mod/features/sun/)). That schedule and auto-brightness never run together: switching auto-brightness on, for example from Home Assistant, switches the sun schedule off.

## Ticker

**Live data**: the current value the device holds for every ticker, with the ones whose last fetch failed in red and the wait before the next attempt next to them. "Refresh data now" makes the device fetch everything at once instead of waiting for the next scheduled poll.

**Rotation & data**: how long each symbol stays on screen, how often the device re-checks prices, the chart's timeframe (a day, a month, a year and so on), how many points the chart draws, and what the "change" and "% change" numbers measure: the whole chart's span (default) or the classic since-yesterday figure. [Stock and crypto ticker](/smalltv-mod/features/ticker/) explains that last option, with an example of when the two differ.

**Color scheme**: swap which colour means up and which means down, for people used to the reverse convention.

**What to show**: tick or untick each of the name, price, change line, chart, timeframe label, "updated N seconds ago" line, rotation dots and portfolio page. **Multi-ticker dashboard** (off by default) shows up to six symbols on one screen instead of one at a time, see [Multi-ticker dashboard](/smalltv-mod/features/ticker/#multi-ticker-dashboard).

**Tickers**: up to eight rows, each with a symbol, an optional display name, a data source, and an optional quantity and cost that turn it into a position (see [Everyday use](/smalltv-mod/manual/everyday/#the-portfolio-page)). Yahoo Finance is the default source and needs no other setup. [Data sources](/smalltv-mod/reference/data-sources/) covers the other sources and what their symbol field expects.

**cash.ch symbol finder**: paste a link from cash.ch, an ISIN or an instrument name, press Find, and click a result to add it as a ticker. The search runs from your browser, not from the device.

## AxeOS

The IPv4 address of an AxeOS-compatible miner on your network, the minimum refresh interval (10 to 300 seconds, 15 by default) and **Show new block alerts** (on by default). The tab is in the lean ESP8266 image and every ESP32 image, not in the standard ESP8266 image. [AxeOS miner](/smalltv-mod/features/miner/) has the details.

## Clawdmeter

Two fields: the address of the daemon on your PC (the small program that reads your Claude usage and sends it to the device), and how often the device re-checks it. Leave the address blank if that program pushes to the device. Fill in the PC's address if the device should pull from it.

**Hide the 5-hour usage card**: for plans without a 5-hour limit. The screen then shows only the 7-day usage, in a larger single-card layout with an even-pace marker. See [Hiding the 5-hour card](/smalltv-mod/features/usage/#hiding-the-5-hour-card). The PC program is a separate download from a separate project, and [Claude usage meter](/smalltv-mod/features/usage/) covers its setup.

## Radar

**Home location**: "Use the device location" (on by default) centres the radar on the location set in the Display tab's Clock & night mode card. Untick it to enter a latitude and longitude in decimal degrees for the radar only. Until a location is set, the radar screen shows "Set home location" instead of a scope.

**Range & data**: how far the scope reaches, in kilometres or miles, how often it refreshes, and the aircraft data source: the free adsb.lol or adsb.fi services (no setup needed) or your own webhook. [Plane radar](/smalltv-mod/features/radar/) explains all three sources. On the ESP8266 the two free services no longer work directly, so it needs the webhook and a [relay](/smalltv-mod/features/radar-relay/). On the ESP8266, 3.14.0 sends no radar request at all, the webhook's included, so every poll ends in `connect failed` with `http` -2. The fix ([#161](https://github.com/giovi321/smalltv-mod/pull/161)) is in 3.14.1. Firmware up to 3.13.1 is not affected.

**What to show**: the size of the markers and labels, the colours of the aircraft markers, radar lines, radar text and airports, a minimum altitude below which aircraft are hidden (to filter out ground traffic at a nearby airport), separate toggles for callsign/altitude labels, speed vectors and the rim dots for traffic beyond the outer ring, and on the SmallTV Pro the map under the scope (downloaded in the Rain tab).

**Airports**: up to six, each an ICAO code (for example `LSZH` for Zurich) with its own latitude and longitude, drawn as small markers on the scope.

## Rain

The rain radar: the last 2 hours of rain around a point, from RainViewer, looped as an animation. Not in the NM-TV-154's `-esp32-wg` image. [Rain radar](/smalltv-mod/features/rain/) has the details.

**Home location**: "Use the device location" (on by default) centres the radar on the location set in the Display tab's Clock & night mode card. Untick it to enter a latitude and longitude for the radar only. At 0/0 the screen asks you to set a location.

**Range & cadence**: the outer ring radius (10 to 100 km), kilometres or miles, how often the frames are fetched (900 seconds by default, 600 at least), and how long each frame stays on screen in the loop.

**What to show**: the size of the texts and city markers (Small, Medium or Large), the nearby cities as reference markers, and the wind arrow (off, at cloud level or at the ground) with its speed unit. The wind arrow makes one more request per refresh, to Open-Meteo. On the SmallTV Pro, **Download map for the radar location** puts land, sea, coastlines and borders under the rain and the plane radar. See [Map under the radar](/smalltv-mod/features/rain/#map-under-the-radar).

## Calendar

**Calendar feed**: the source (an iCalendar `.ics` link or a JSON webhook) and its address. The stored address is never shown again; leave the field blank to keep it, or tick "Clear the stored address".

**What to show**: how many days to look ahead, how often to refresh, all-day events and the location of the next event. [Calendar](/smalltv-mod/features/calendar/) has the details.

## Home Assistant

**MQTT**: the address and port of your MQTT broker (1883 by default), an optional username and password, and how many seconds each screen stays up (15 by default). Leave the address blank to switch the feature off. Switching it on or off takes effect after a restart (System tab, **Reboot**). Changing from one broker to another takes effect at once. **Clear screens** removes every screen from the device and from the broker. What to publish is in [Home Assistant screens](/smalltv-mod/features/ha/).

## System

**Notification animation**: install or remove the one custom `.sanim` animation a notification can play, see [Install a notification animation](/smalltv-mod/features/notification-packs/).

**Update from GitHub**: shows the installed version, and "Check for latest" compares it with the newest release. If a newer one exists, "Update now" downloads and installs it, restarting the device once or twice depending on the model.

**Manual update (OTA)**: upload a firmware file by hand, for when the device cannot reach GitHub or you built the firmware yourself.

**Settings backup**: "Export settings" downloads the device's whole configuration as a file. With a web password set (the Password card), the file holds the saved WiFi passwords, the WireGuard private key, the broker password and the calendar address in plain text, so store it as you would a password. Without a web password, anyone on the network could download it, so from v3.22.0 the file leaves those secrets out and the card says so in red. "Import" applies a previously exported file and restarts the device, for replacing a unit or copying one device's setup to another. A secret missing from the file keeps the value saved on the device; a WiFi network keeps its password when the device already knows that network.

**Password**: off by default, so anyone on your network can open the settings page. From v3.5.0 a saved password locks the page. Older firmware also needed a box ticked. Set a username and a password (type the password twice; if the two fields differ, nothing is saved) and save. From then on the browser asks for them before showing the page, the firmware upload and everything the page talks to. The one exception is the address the Clawdmeter program on your PC pushes to: that program cannot send a password, and it can only change the numbers on the screen. Leave both password fields blank on a later save to keep the stored password. While a password is set, a "Remove password" button appears, which unlocks the page after a confirmation. If older firmware saved a password with the old box unticked, the page is not locked after an update: that password was never in force, so it is dropped.

A forgotten password cannot be recovered. The only way back into a locked device is to reinstall the firmware over a cable, so write the password down before you save. Any number of clients can stay logged in at once on the ESP8266 boards from v3.14.2 and on the ESP32 boards from v3.16.0; on older firmware only one client at a time does. See [Troubleshooting](/smalltv-mod/manual/troubleshooting/#the-settings-page-asks-for-the-password-again).

**Maintenance**: "Reboot" restarts the device without changing anything. "Factory reset" erases every saved setting, WiFi networks included, and puts the device back into first-time SETUP MODE. It does not remove or downgrade the firmware. Installed themes stay, but each one that sends the device location asks again: the permission you gave it is gone.
