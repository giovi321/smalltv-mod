---
title: Troubleshooting
description: Fixes for the problems a non-technical user is most likely to run into.
---

Common problems and their fixes. For flashing and recovery problems (the device stuck after installing the firmware, or going back to the original software), see [Flashing](/smalltv-mod/getting-started/flashing/) and [Recovery and credits](/smalltv-mod/reference/recovery/).

## I can't find the settings page anymore

Unplug the device and plug it back in. For a few seconds after it reconnects, the screen shows one of these:

- a green **CONNECTED** screen with its IP address and a `.local` name address, if it already knows a WiFi network
- a yellow **SETUP MODE** screen with a hotspot name and `http://192.168.4.1`, if it does not (see [Quick start](/smalltv-mod/manual/quick-start/))

Either screen tells you where to browse. Your phone or computer must be on the same WiFi network as the device. This does not work over mobile data.

If the `.local` address does not open, try the plain IP address. Some networks and browsers handle `.local` names badly.

## My WiFi network is not in the scan list

- The device sees only **2.4 GHz** networks. If your router shows separate `_2.4G` and `_5G` names, connect to the 2.4 GHz one. If it shows one combined name for both bands, most routers still let 2.4 GHz devices join through it, but a few do not. Check your router's WiFi settings for a way to split the bands temporarily
- Move the device closer to the router for the scan, then move it back if needed. A saved network with a weak signal still works, but it must be visible to appear in the scan list
- Hidden networks (ones that do not broadcast their name) never appear in a scan. Skip the scan and type the name into a WiFi row, then enter the password
- Press **Scan networks** again. A first scan sometimes misses a network that a second one finds

## A symbol shows "fetch error" or stays on "loading"

- Check the spelling. Yahoo Finance symbols are usually written in capitals: `AAPL`, not `apple`. Swiss and European stocks need their exchange suffix: `NESN.SW`, not `NESN`
- A new symbol takes a few seconds to resolve after you save it. Give it one full refresh cycle before assuming it is wrong
- The device retries a failed symbol by itself after 12 seconds, then 24, 48 and 96, and from there at the normal refresh interval for as long as it keeps failing. The other symbols keep their usual schedule. The Ticker tab's **Live data** card shows which symbols are failing and how long until the next attempt
- Press **Refresh data now** in the Ticker tab to retry at once instead of waiting for that countdown
- A cash.ch symbol needs the exact listing key format, not a plain ticker. Use the **cash.ch symbol finder** in the Ticker tab to generate it instead of typing one by hand
- If every symbol shows the error at once, the device has probably lost its connection. Check whether the Status tab still shows it as connected, and see the WiFi sections below
- "not enough memory for HTTPS" (`"reason"` in the symbol's `/api/status` row) means the fetch was skipped for memory. A secure connection starts only when the device can keep a reserve free for its WiFi code, so the device skips the fetch instead of restarting. Turning off a feature you do not use (Home Assistant, the usage page, the radar), or the lean image, leaves more room. `GET /api/status` then shows `tlsGate`, with the free heap and largest block at the last check and how many fetches were skipped since boot. A theme in the carousel is unloaded for the fetch and loads again when its page comes back

## The device shows the wrong time, or night mode isn't dimming the screen

The device gets the time from the internet, and checks it only when something needs it: night mode, the sunrise and sunset schedule, a theme clock on screen or in the carousel, or a WireGuard tunnel on the models that have one. The clock line in the Display tab reports on night mode only, so on a device that uses the clock only for a tunnel or a theme it reads as though NTP were idle. None of this affects the ticker or the radar.

- Give it a minute after saving. The first check happens shortly after you enable night mode
- Confirm that the timezone in the Clock & night mode card matches where you are. A correct clock in the wrong timezone dims at the wrong local time
- If the device cannot reach the internet at all, it leaves the screen on and keeps retrying until it succeeds or the night window ends for the day, so it never gets stuck dark
- Right after a restart, the screen may show full brightness for a few seconds inside the night window, until the next time check completes

## The radar scope is empty, or a ticker is blank, with no error shown

The original ESP8266 model is short of memory. Both features check that enough memory is free before opening an HTTPS connection. When it is not, they skip the attempt instead of crashing, so nothing on screen explains it. The radar and a cash.ch ticker need a 16,000-byte contiguous block for the TLS handshake. A Yahoo Finance ticker needs, from v3.13.0, free heap for its receive buffer plus 17,000 bytes for the handshake and 5,120 bytes kept for the WiFi code, and a 6,900-byte block.

Since 2.12.1 the Status tab has a **Radar** line naming the last poll's outcome, and `skipped, low heap` is this case. The largest free block is shown next to Free heap on the same page. When the block is under 16,000, memory is the cause, and changing the data source will not help because the device never gets as far as sending a request.

Try these fixes in order:

1. If you do not use Home Assistant screens, leave **Broker host** blank in the Home Assistant tab and restart the device. From v3.5.0 the standard image then never takes the memory for the screen store and the MQTT client, about 6.5 KB
2. Install `smalltv-mod-firmware-lean.bin` from the [Releases page](https://github.com/giovi321/smalltv-mod/releases). It is the same code with Home Assistant screens, the usage meter and theme clocks compiled out, which leaves about 8 KB more heap than the standard image with Home Assistant off. Upload it in the System tab like any other update. Your settings carry over. See [Which release file to download](/smalltv-mod/reference/release-assets/)
3. Improve the WiFi signal. A weak link means constant retransmissions, and the queues holding them use the same memory. A device at -75 dBm has noticeably less free heap than the same device close to the access point
4. Switch the radar to a **Custom webhook** over plain HTTP. The memory check guards only the HTTPS path, so a LAN proxy avoids it. [Plane radar relay](/smalltv-mod/features/radar-relay/) has the setups. On the ESP8266, 3.14.0 sends no radar request at all, the webhook's included, so every poll ends in `connect failed` with `http` -2. The fix ([#161](https://github.com/giovi321/smalltv-mod/pull/161)) is in 3.14.1. Firmware up to 3.13.1 is not affected.

A busy office or lab network makes this worse than a quiet home one. The device buffers all broadcast and multicast traffic, so the same firmware on the same hardware can work on one network and go quiet on another.

If the Radar line reads `server needs 16 KB TLS records`, or `connect failed` with `http` -4 on every poll on older firmware, memory is not the cause. The direct feed no longer negotiates the small TLS records the ESP8266 needs: neither adsb.lol nor adsb.fi does since November 2026. Switch the radar to a **Custom webhook** and a [relay](/smalltv-mod/features/radar-relay/), as in [Plane radar](/smalltv-mod/features/radar/#which-direct-feed-to-pick).

If every poll ends in `connect failed` with `http` -2 on 3.14.0, the webhook included, the firmware is the cause: 3.14.0 sends no radar request at all on the ESP8266. The fix ([#161](https://github.com/giovi321/smalltv-mod/pull/161)) is in 3.14.1.

The ESP32 models have several times the RAM and manage their TLS buffers dynamically, so none of this applies to them.

## A ticker stopped working after I turned on night mode

This affects only the original ESP8266 model with cash.ch tickers. Night mode's clock check and a cash.ch fetch both need part of the device's limited memory at the same time. On this older chip that can be too much, and the cash.ch ticker starts failing. Either fix works:

- Switch that ticker's source from **cash.ch** to **GitHub** in the Ticker tab. It fetches the same instrument through a route that uses less memory (you publish the quote files yourself from a fork, see [Data sources](/smalltv-mod/reference/data-sources/))
- Turn night mode off on that device

The ESP32-based models have more memory and are not affected.

## It saves my WiFi, restarts, and comes back to SETUP MODE

The device tried the saved network for 30 seconds and gave up. The red line under the SETUP MODE title names the network and the reason, and the System tab shows the same text as "Last join failure":

- "wrong password?" means the router rejected the password. Retype it in the WiFi tab, watching for spaces and capital letters
- "auth timed out" means the router did not finish checking the password in time. A wrong password can cause it, and so can a weak signal or a busy hotspot. Retype the password, then move the device closer
- "network not found" means the network was not in range on 2.4 GHz. The device has no 5 GHz radio, and a router on channel 12, 13 or 14 can be invisible to it
- "security mode?" means the router asks for a security mode the device does not offer. Set the 2.4 GHz network to WPA2-PSK (AES), or to WPA2/WPA3 mixed mode without "PMF required"
- "no IP (DHCP)" means the device joined but the router handed out no address. Check the router's DHCP pool and any MAC filter
- "timed out" means the router never answered within 30 seconds. Move the device closer, and check that the router's 2.4 GHz radio is on a channel from 1 to 11

The number in brackets is the WiFi driver's reason code. Quote it in an issue. While the hotspot is up and nobody is connected to it, the device retries the saved networks every 90 seconds and restarts by itself once one works.

## I forgot my WiFi password and need to move the device

You do not need the old password to add a new network. Open the WiFi tab, scan, tap the new network, enter its password and save. Up to four networks can be saved at once, so you do not need to remove the old one first.

If the device cannot reach any saved network (after a house move, for example), it falls back to its own SETUP MODE hotspot, and you start over from [Quick start](/smalltv-mod/manual/quick-start/).

## The settings page asks for the password again

**ESP8266 boards, firmware from v3.14.2:** any number of browsers, phones and scripts can stay logged in at the same time. The device does not remember who is logged in. Each login challenge is signed with a key the device makes at every start (and again every 49.7 days, when the device's clock starts over), and it is good for 5 minutes. When a challenge has run out, or the device has restarted since, the device answers with `stale=true`: the browser (or `curl --digest`) then retries with the same password on its own and no password box appears. If the box does appear, or a script gets a 401, the user name or the password is wrong. A login with the wrong password is never told that it was "almost" right.

Two things on those boards can keep a correct login out:
- A reverse proxy that rewrites the path (for example `/smalltv/api/status` outside and `/api/status` on the device) is refused. The login is made for the path the client asked for, and the device checks it against the path it sees. Let the proxy keep the same path on both sides, or use the device's own address.
- A user name with a backslash (`\`) cannot log in. Firefox escapes the backslash in the login, and the device refuses a login that holds one. Use a user name without it.

**ESP32 boards, firmware from v3.16.0:** any number of clients can stay logged in at the same time. The board core no longer replaces one client's login challenge with the next one's (espressif/arduino-esp32#12947, in core 3.3.13).

**ESP32 firmware up to v3.15.3, and ESP8266 firmware up to v3.14.1:** only one browser, phone or script stays logged in at a time. The web server library keeps a single login challenge for the whole server, and every new login prompt replaces it. When a second client opens the page or calls the API, the first one is asked for the password again. Two clients that log in at the same moment can keep pushing each other out.

Use one client at a time on those builds while a password is set. A script that calls the API on a schedule (for example with `curl --digest`) counts as a client too. The cause is in the board cores: the ESP8266 core (esp8266/Arduino#9349), and the ESP32 core before 3.3.13 (espressif/arduino-esp32#12947). Updating the firmware removes it.

## The WireGuard tunnel will not come up

The ESP32-C2, the SmallTV Pro and an NM-TV-154 flashed with the `-esp32-wg` image have the client. The ESP8266 boards and an NM-TV-154 on the plain image have no WireGuard card in the settings page. If the card is missing on an NM-TV-154, check the variant next to the version in the System tab: it reads `esp32` on the image without the tunnel and `esp32-wg` on the one with it. The line at the top of the card names the problem, so read that first.

- "Waiting for the endpoint name to resolve" means DNS has not answered. Check the endpoint hostname, or enter the server's IP address instead
- "Handshakes sent with no reply" means the device reached the server and got nothing back. The server needs a peer entry with this device's public key, and UDP on the endpoint port must reach it
- "Tunnel suspended after repeated reboots" means the device crashed three times in a row with the tunnel enabled and stopped starting it. Check the settings and press **Save settings** again. Saving again clears the hold
- If the tunnel is up but the device does not answer at its tunnel address, the cause is almost always the Allowed IPs field. List the subnet the other end is on (`10.6.0.0/24`), not only the device's own address. [WireGuard VPN](/smalltv-mod/features/wireguard/) explains why

## Saving settings says "not enough memory"

The device did not have enough free memory to process the save, so it refused it and kept its settings. This happens on the original ESP8266 model, most often while a clock-face theme is running. When memory is short, the device already frees the running theme before a save. If the message persists, switch the display away from the theme, save, then switch back.

Before v3.0.0 the same situation could erase every setting, WiFi included, and restart the device in SETUP MODE. Update to v3.0.0 or later, and restore from a settings export if you have one.

## An update to v2.16.0 or v2.17.0 fails with "Not Enough Space"

On the SmallTV (ESP32-C2) and with the NM-TV-154 WireGuard image (`-esp32-wg`), those two releases were too large for the update slot, so the device refused them and kept its current version. v3.0.0 fits. Update to it from the System tab as usual.

## I pressed Factory reset and lost my settings

That is what Factory reset does: it wipes saved WiFi networks, tickers and every other setting, and restarts the device in first-time SETUP MODE. It does not touch the firmware, so you do not need to reinstall. Set the device up again as in [Quick start](/smalltv-mod/manual/quick-start/).

If you exported a settings backup beforehand (System tab, "Export settings"), importing that file restores everything at once.

## The screen stays dark even though the device is powered

- Check that brightness in the Display tab is above 0, and that no night-mode window with a night brightness of 0 is active (0 turns the backlight off on purpose)
- If the backlight circuit is inverted from what the firmware expects, the screen can look dark even at full brightness. Toggle "Backlight is active-low" in the Display tab
- If the settings page does not respond at all, the device may not be reachable on the network. See "I can't find the settings page anymore" above

## The ESP8266 shows CRASH a few seconds after every start (before 3.13.0)

This was a known issue on the standard ESP8266 image (`smalltv-mod-firmware.bin`), seen on 3.10.0 and reproduced on 3.7.0, and fixed in 3.13.0 ([issue #134](https://github.com/giovi321/smalltv-mod/issues/134), closed). From 3.13.0 every TLS handshake checks the heap first and skips the fetch instead. It needed a theme clock and a ticker that uses Yahoo Finance, both ticked in the carousel.

- Symptom: within about half a minute of power-on, at the ticker's first fetch, the device restarts and stays on the CRASH screen. The **Last crash** line in the Status tab shows an exception with cause `0x1d` (exception 29, a write to address 0). It happens again on the next start
- Cause: the ticker's first HTTPS handshakes after a start take most of the heap, and the WiFi driver then fails to allocate memory and writes through a null pointer
- Fix: update to 3.13.0 or later
- Workaround on older firmware: install `smalltv-mod-firmware-lean.bin` (see [Which release file to download](/smalltv-mod/reference/release-assets/)), or untick **Theme clock** in the carousel while a ticker uses Yahoo Finance. The CRASH screen keeps the settings page and the firmware upload reachable, so either change can be made from there

## The screen shows CRASH

This is rare. The device restarted after an internal fault and stays on this screen instead of redrawing whatever crashed it. The screen shows a fault code and the IP address, and the settings page and firmware update still work at that address. Reinstalling the latest firmware through the System tab normally clears it, and no settings are lost.

From v3.5.0 the Status tab keeps a **Last crash** line after such a restart. It shows the reason, the fault registers (none for an abort or a stack overflow, where the chip records none), the firmware version that crashed and its uptime. The line stays through normal restarts until you press **clear** next to it or unplug the device. `GET /api/status` carries the same record as `lastCrash`, and `POST /api/crash/clear` clears it.

On the ESP8266 the record has more keys:

- `heap` and `maxBlock`: free memory and the largest free block at the crash
- `failSize` and `failAddr`: the size and caller of the last allocation that failed. These identify an out-of-memory crash
- `lowHeap` and `lowBlk`: the lowest values seen since boot or since the last clear. The free heap is sampled every 100 ms and the largest block once a second, so a shorter dip of the block can be missed. A short dip right before the crash can therefore be missing from both, and `lowBlk` can be larger than `lowHeap` because the two lows come from different moments. `maxblk` is read while a `GET /api/status` reply is built, so `lowBlk` can be higher than `maxblk` in the same reply. `lowBlk` comes from the timer, which reads the block once a second between runs of the main loop, so a dip under a second, or one that exists only while the request is served, shows in `maxblk` only. The same two values are also in the top level of `GET /api/status` while the device runs, so a long run without a crash can be read too
- `trace`: up to eight code addresses from the stack, to look up in the image's `.elf`. If the crash happened inside the TLS (BearSSL) code, the trace starts on the main stack and leaves out the BearSSL frames, because the core hands over the main stack's pointer and prints the BearSSL stack only on the serial port
- `more`: how many older crashes were never cleared. A hardware-watchdog record has no other detail but still carries this key
- `stage`, and `mode` when the stage is `mode` (from v3.26.0): the part of the main loop that was running. See [The Status tab shows "Loop stalled"](#the-status-tab-shows-loop-stalled). A hardware-watchdog record has no stage

A key is left out when its value was not measured. Include the line when you report the crash.

## The Status tab shows "Loop stalled"

From v3.26.0 the device watches its own main loop, which runs the web server, the screen and every fetch. When the loop has not completed a pass for 60 seconds, the device writes a **Last crash** record with the reason `Loop stalled` and restarts within about 5 seconds. Older firmware could stay in this state for days: the device answered ping and mDNS, but served no web page and took no firmware upload until it was unplugged.

The 60 seconds are not counted while the device starts (the WiFi connection and an update at boot), while a firmware, theme or rain map upload runs, or while a GitHub update check or update runs. The count starts again when the upload or update ends. A rain radar tile gets the time limit of its download and of its decode (60 seconds) on top of the 60 seconds, because one tile can take that long on the ESP8266.

The record has no fault registers. Its `stage` names the part of the loop that was running: `net` (WiFi), `web` (a web request or the GitHub update), `button`, `wireguard`, `mqtt`, `tcp`, `clock`, `theme save`, `notify`, `mode` or `idle`. With `mode`, the key `mode` gives the screen whose fetch or drawing was running: 0 ticker, 1 usage, 2 radar, 5 Home Assistant, 6 theme, 7 rain, 8 calendar, 9 AxeOS miner. On the ESP8266 the record also has the keys listed above, and its `trace` comes from the stack where the loop waited. The trace is empty when the loop waited inside the TLS code, which runs on a stack of its own.

The ESP32 models keep only this record and the one below, with `reason`, `fw`, `uptime`, `stage` and `more`. It survives a restart but not unplugging.

After this restart the device starts normally, not on the CRASH screen. If the line comes back, open an issue and include it.

## The Status tab shows "Low memory"

From v3.26.0 the device also restarts when its free memory has stayed under 4,096 bytes for 120 seconds. Each check, every 5 seconds, must find it under that floor: one check at or over it starts the 120 seconds again. On the ESP8266 a device short of memory for that long refuses every HTTPS fetch, cannot open the web page, and in the end crashes inside the WiFi code, while it still answers ping. The restart frees the memory and writes a **Last crash** record with the reason `Low memory`.

The check does not run while the device starts, while a firmware, theme or rain map upload runs, or while a GitHub update check or update runs, because those take memory for a while. The count starts again when they end.

The record has no fault registers. It has `heap` and `maxBlock` at the restart, and `stage` and `mode` as described above. On the ESP8266 it also has `lowHeap`, `lowBlk`, `failSize` and `failAddr` and a `trace`; the ESP32 models keep no lows. A record that comes back after hours of uptime points at memory that is taken and never given back: open an issue with the line, the firmware image (standard or lean) and the screens in use.

## The screen flickers at low brightness

On the ESP8266 models before v3.9.0 a software PWM drove the backlight. WiFi traffic can delay it, so a low brightness flashed during a fetch, an update or a start. From v3.9.0 the backlight runs on a hardware generator and holds steady. Update from the System tab.

## Updating from GitHub fails

- On the original ESP8266 model, firmware 2.6.1 and earlier cannot update itself because of a bug in its updater, and a broken updater cannot fix itself. Update that device once by hand as described in [Flashing](/smalltv-mod/getting-started/flashing/#after-the-first-flash). The automatic updater works after that
- A failed update leaves the device on its current version. Nothing is lost, and the System tab shows the reason. Pressing "Check for latest" and "Update now" again usually works
- On the ESP8266 a manual upload in the System tab can answer "Upload not started: not enough memory in one piece". The updater needs a 4 KB block of memory in one piece, and from v3.6.0 the device refuses the upload at the start instead of failing halfway. Restart the device, then upload again
- The download uses the device's normal internet connection. If WiFi is unstable, wait and try again

## The web UI answers "Forbidden"

The device refuses two kinds of request, so that a web page on the internet cannot drive it through your browser.

- "unexpected Host header" means the device does not recognise the address you typed. It accepts its IP address, its hostname (WiFi tab), and the hostname followed by `.local`, `.lan`, `.home`, `.home.arpa`, `.internal`, `.localdomain` or `.fritz.box`. Open it by IP address, or give the device the hostname your router uses for it
- "cross-site request" means a browser sent a change from a page that is not the device's own. Scripts, Home Assistant, n8n and curl are not affected, because they send no `Origin` header. Sending from SmallTV Studio needs `serve.py`: the editor's direct send over plain HTTP is a cross-site POST and is refused, and the relay through `serve.py` works

## Something else

Open an issue on the project's [GitHub page](https://github.com/giovi321/smalltv-mod/issues) with your board type (from the chip badge in the settings page header), the firmware version (Status tab), the **Last crash** line if the Status tab shows one (v3.5.0 or later), and what you tried.
