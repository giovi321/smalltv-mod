---
title: Everyday use
description: What the screens mean, how to reach the settings page again, and what happens after a power cut.
---

Once the device is on your WiFi it needs no attention. It fetches its data, redraws the screen and recovers by itself after a power cut. This page explains the screens and the few things you may want to do now and then.

## Reading the ticker screen

The screen shows one symbol at a time and moves to the next every ten seconds by default. The optional [multi-ticker dashboard](/smalltv-mod/features/ticker/#multi-ticker-dashboard) shows up to six symbols at once instead.

- The large number is the current price, with its currency in front. Non-dollar currencies appear as a three-letter code (`CHF 79.73`, `EUR 12.40`) because the built-in font has no euro or franc sign
- Below it are the price change and the percentage change, with an arrow. Up is green and down is red by default, and you can swap the colours
- The small chart is the price over the selected timeframe, one day by default
- The dots at the bottom, if enabled, show how many symbols are in the rotation and which one is on screen

You may see one of these instead of a price:

- `loading...` under a symbol, right after a restart or after you added it. It should turn into a price within a few seconds
- `fetch error`, meaning the device asked for that symbol and got nothing usable back. Usually the symbol is misspelled or does not exist at that data source. See [Troubleshooting](/smalltv-mod/manual/troubleshooting/#a-symbol-shows-fetch-error-or-stays-on-loading)

A small red dot in the top-left corner means the last refresh failed and the numbers on screen are the last good ones, so they are older than they look. The dot clears when a refresh succeeds. The device retries a failed symbol after 12 seconds, then 24, 48 and 96, and after that at the normal refresh interval for as long as it keeps failing. A ticker that broke while you were out recovers as soon as the data comes back. The Ticker tab lists which symbols are failing and when each is next due.

### The portfolio page

If you entered a quantity and a purchase price for a symbol, that symbol's page also shows your gain or loss, and an extra `Portfolio` page in the rotation lists every position with a total per currency. Totals are kept per currency and never converted. Turn both off with the "Position P/L & portfolio page" tick in the Ticker tab.

## Reading the Claude usage screen

This mode shows numbers only while a program on your PC is sending them. See [Claude usage meter](/smalltv-mod/features/usage/) for that program.

- With data: a small mascot, your 5-hour and 7-day usage as percentages with bars that go from green through amber to red, and the time until each window resets. On a plan without a 5-hour limit, the Clawdmeter tab can hide the 5-hour card, leaving one larger 7-day card
- Without data: an animated mascot, and `waiting...` or `daemon error` on the first run. This is normal when your PC is asleep or the program is not running. The numbers come back by themselves when data returns

## Reading the radar screen

A scope centred on the location you entered, with the range rings you picked, `N` marking north at the top, and a marker for home in the middle. Aircraft are triangles pointing the way they are flying, with an optional line for speed and a label with the callsign or altitude. Traffic outside the outer ring shows as dots on the rim. Airports you added appear as small markers.

If the screen says `Set home location`, the latitude and longitude in the Radar tab are still empty.

## Carousel

Set the mode to **Carousel** and the device cycles through the modes you ticked, staying on each for the number of seconds you set. It fetches data only for the mode on screen. **Theme clock** is unticked by default. Tick it once a theme is installed and selected.

## Getting back into the settings page

Open the address from the CONNECTED screen in a browser on the same WiFi:

- `http://smalltv-xxxx.local`, the name address, which survives an IP change
- or the plain IP, for example `http://192.168.1.42`

If you forgot both:

- Unplug the device and plug it back in. The CONNECTED screen shows both addresses for a few seconds at boot
- Look at the list of connected devices in your router's admin page. The device appears under its hostname

The phone or computer must be on the same WiFi network as the device. This does not work over mobile data, and often not from a guest network.

## Changing what it shows

Everything is in the settings page, and [Settings explained](/smalltv-mod/manual/settings/) describes every tab. Two points to know first:

- One **Save settings** button at the bottom of the page saves every tab at once. If you close the browser without pressing it, nothing changes
- Most changes take effect within a second or two. Changing the WiFi network or the device name restarts the device, which takes a few seconds

## Brightness, colour, and the night schedule

Brightness is in the Display tab, at 90 percent out of the box. If your unit has a light sensor, "Auto-brightness" makes it follow the room instead.

The "Colour" card below it fixes colours that look off. These devices do not all have the same panel, so one unit can look warmer or greener than another on the same firmware. Pull a channel down with the Red, Green and Blue sliders until it looks right, and press "Reset to 100%" to go back to the untouched image. Two rarer faults have their own controls in the same card: "Colour order" fixes red and blue coming out swapped, and "Invert the panel" fixes a screen that looks like a photographic negative. Colour changes show on the screen as soon as you save, so adjust with the device in front of you.

The "Clock & night mode" card can dim the screen, or switch the backlight off, between two times you choose. Pick your timezone from the list first: the device has no clock of its own, gets the time from the internet, and needs to know which timezone your times are in. Daylight saving is handled automatically. Through the night the device stays online and reachable with the screen dark or dimmed. On the ESP8266 boards the same card can also make the colours warmer for the night, with less blue.

Two behaviours are intended:

- Right after a restart the screen may show normal brightness for a few seconds inside your night window, until the time has been fetched again
- If the device cannot reach the internet to check the time, it leaves the screen on and keeps retrying. A device that never gets the time is never left dark

## After a power cut, and moving house

Settings live in the device's own memory, so nothing is lost when it loses power. It reconnects and picks up where it was.

You can save up to four WiFi networks in the WiFi tab, and at each start the device joins the strongest one it can see. Save the new network before you move and the device joins it by itself after the move. If no saved network is reachable, the device falls back to the yellow SETUP MODE screen and its own hotspot, so you can point it at a new network as in [Quick start](/smalltv-mod/manual/quick-start/). While the hotspot is up and nobody is connected to it, the device retries the saved networks every 90 seconds and restarts once one of them answers.

## Keeping it up to date

New versions are published on GitHub, and the device can install them itself:

1. Open the **System** tab. The installed version is at the top
2. Press **Check for latest**
3. If a newer version exists, press **Update now** and confirm

The download takes a minute or two. Leave the device powered until it comes back. The screen blanks and the device restarts, twice on the ESP8266 model. If the download fails, the device keeps the version it has and the System tab says why.

Updating never erases your settings. The exception to self-updating is the older ESP8266 model on firmware 2.6.1 or earlier: its self-updater is broken and cannot fix itself. Update that device once by hand, as described in [Flashing](/smalltv-mod/getting-started/flashing/#after-the-first-flash). After that the button works.

## Care

- The USB-C port powers the device. It does not need to be plugged into a computer
- The screen is a small IPS panel without touch. Every control is in the web page
- The case has no power button (the SmallTV Pro and the NM-TV-154 have a touch button, set up in the Display tab's Button card). To restart, unplug the device or press Reboot in the System tab
