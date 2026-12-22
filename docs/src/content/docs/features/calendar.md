---
title: Calendar
description: The next event of a calendar large on the screen, with a countdown, and the two after it, from an iCalendar link (Google, iCloud, Nextcloud, Outlook) or a JSON webhook.
---

The calendar screen shows what is next in your day:

- at the top, today's date and the time
- the next event large, on a card: when it starts in a coloured tag (**in 25 min**, **Tomorrow 09:00**; green **Now → 14:30** while it runs, with a bar of how far through it is), its title on up to two lines, its time range (or **all day**) and its place
- below the card, the two events after it: the start time in a column (the weekday for an all-day event, the day under it when it is not today), the title beside it. One that is already running shows when it ends instead, in green (**→20:00**, **→Fri**)

A long event that has begun (all day, or 8 hours and more) gives the card to the events that start before it ends, and moves to the list: a "no car" from 8:00 to 20:00 does not hide the day's appointments. So on a holiday or a birthday, any event with a time that day takes the card.

The countdown moves by the minute without a new download. When an event ends, the list moves up from the events already read. The words follow the device language (Display tab: English, Português, Español, Français, Deutsch, Italiano).

Calendar is opt-in: nothing is fetched until you set an address. Switch **Display → Mode** to **Calendar** (or tick **Calendar** in the carousel list, unticked by default) and set it up in the **Calendar** tab.

## Source

### iCalendar feed (.ics link)

Most calendar services give each calendar a private read-only address in the iCalendar format:

- **Google Calendar**: Settings, pick the calendar under *Settings for my calendars*, then *Integrate calendar* → **Secret address in iCal format**.
- **iCloud**: in the Calendar app, share the calendar as a **Public Calendar** and copy the `webcal://` link.
- **Nextcloud**: the calendar's menu → *Share link* → *Copy subscription link*.
- **Outlook.com / Microsoft 365**: Settings → Calendar → Shared calendars → **Publish a calendar**, then the ICS link.

Paste it in **Address**. `webcal://` links are read as `https://`.

The address gives read access to the calendar, so the device treats it as a secret, like a password:

- it is never sent back to the web page: the page only shows the host (`Set: https://calendar.google.com`), and a blank field keeps the stored address
- it is never written to `/api/status` or the log
- **Clear the stored address** removes it
- the settings export includes it in clear text, as it does the WiFi passwords, when a web password is set; without one the export leaves it out (v3.22.0 or later)

The device does not check the server's certificate, as with the firmware's other HTTPS sources: an `https://` feed or webhook is encrypted but not authenticated. Someone who can redirect the device's traffic (a spoofed DNS answer on your network) could read the address and the feed. A relay on your LAN that checks the certificate (the nginx and Apache configs below do) avoids that.

### Webhook (JSON)

For a source with no iCalendar link, or to choose what reaches the screen, point the device at an address that answers a GET with:

```json
{"events":[
  {"start":"2026-12-09T10:00:00+01:00","end":"2026-12-09T10:30:00+01:00","title":"Standup","location":"Room 2"},
  {"start":"2026-12-10","title":"Holiday","allDay":true},
  {"start":1796817600,"title":"Call"}
]}
```

- `start`: whole Unix seconds, or ISO 8601 text: `2026-12-09T10:00:00Z`, `2026-12-09T10:00:00+01:00`, `2026-12-09T10:00:00` (device time), or `2026-12-09` (all day, device time). Events whose `start` cannot be read are skipped.
- `end` is optional (a timed event without one counts as a moment, an all-day event lasts the day).
- `title` and `location`: UTF-8 text.
- Any order; past events are skipped. At most 4 KB, read within 5 seconds.

Home Assistant (a template sensor or a `rest_command` behind an automation), n8n or a few lines of script can produce it.

## What to show

- **Look ahead (days)**: how far ahead to look, 1 to 60 (14 by default). With nothing in that window, the screen says **No upcoming events**.
- **Refresh (s)**: how often to download the calendar, 300 to 3600 (900 by default). `POST /api/refresh` (the **Refresh data now** button of the Ticker tab) asks at once.
- **All-day events**: show them or leave them out.
- **Location of the next event**: the line under its time range.

## What the device reads in a feed

The feed is read as it downloads, a piece at a time, and only the few events that come soonest are kept: a feed of several megabytes (Google sends the calendar's whole history) needs no more memory than a small one. On an ESP8266 a large feed takes a while; the screen and the web page stay live meanwhile.

A download runs while the calendar is on screen. In the carousel, moving to another page drops it (its memory goes to that page; the status says `left the screen`) and it starts again from the beginning when the calendar comes back; the events on screen stay meanwhile. The feed then has to download within one carousel page (**Switch mode every (s)**, 30 by default). A large feed (Google sends the calendar's whole history, often megabytes) needs the calendar on its own, as the display mode, or longer carousel pages; on an ESP8266, a webhook is lighter still.

- **Times** with a `Z` (UTC) are exact. Times with a `TZID`, and floating times, are read in the **device's time zone** (Display tab). The `VTIMEZONE` blocks of the feed are not read: an event set in another zone than the device's shows at the wrong hour. That is rarely the case for a personal calendar.
- **Recurring events**: daily, weekly, monthly and yearly rules, with an interval, a count or an end date, days of the week (also *the second Monday*, *the last Friday*), days of the month and months. Exceptions (`EXDATE`) and moved or cancelled single dates (`RECURRENCE-ID`) are applied. A rule outside that set (`BYSETPOS`, `BYWEEKNO`, `BYYEARDAY`, hourly rules) shows its first date only, and is counted in the status as *rules not supported*. A weekly 09:00 meeting stays at 09:00 across a daylight saving change.
- **Cancelled** events are left out.
- Titles and places keep their accents where the screen font has them (é, è, à, ç, ü, ñ…). Hebrew is shown too, right to left and from the right edge, with numbers and Latin words in their own order; vowel points are left out. Other characters are left out.

## ESP8266: HTTPS feeds and the relay

The ESP32 boards read `https://` feeds directly.

The ESP8266 boards (SmallTV Ultra and the other ESP8266 models) **cannot read an `https://` feed**: a feed arrives in 16 KB TLS records (Google and iCloud do not agree to smaller ones), and that buffer plus the TLS handshake do not fit next to the rest of the firmware. The screen then shows **HTTPS feed needs a relay on this board**.

A relay on your network fetches the feed over HTTPS and hands it to the device over plain HTTP. Ready-made ones are in [`tools/calendar-relay`](https://github.com/giovi321/smalltv-mod/tree/main/tools/calendar-relay):

- **nginx** (`nginx.conf`) or **Apache** (`apache.conf`) on a machine of your LAN: a location that proxies to your feed. The device's address becomes `http://<host>/smalltv-calendar.ics`.
- **Home Assistant** (`home-assistant.yaml`): an automation that downloads the feed every 15 minutes into `www/`, served at `http://<home-assistant>:8123/local/smalltv-calendar-<random>.ics`. Use a random file name: anything in `www` is served without a login.
- **Cloudflare Worker** (`worker.js`): the feed address and a key as secrets, the device's address `http://<worker>.workers.dev/?key=<key>`. The request travels the internet over plain HTTP, key included: prefer a LAN relay when you can.

A relay also keeps the feed's secret address off the device. A webhook over HTTPS works on the ESP8266 too: its answer is small enough.

## Status

The **Status** tab, and `calendar` in `/api/status`:

```json
"calendar":{"stage":"ok","error":false,"shown":3,"http":200,"bytes":182340,"fetchMs":6120,"events":412,"unsupported":1,"triedAgo":42,"okAgo":42}
```

- `stage`: `ok`, `downloading`, `no address set`, `waiting for the clock`, `HTTPS feed needs a relay on this board`, `not enough memory`, `can't connect`, `HTTP error`, `not a calendar` (the answer was a login page or not the JSON contract), `server too slow` (the download took more than 2 minutes), `download cut short` (the connection ended before the end of the feed or of the JSON answer; the events of the last good download stay), `left the screen` (not an error: it starts again when the calendar is back on screen), `feed too large, read in part` (more than 4 MB).
- `shown`: events kept for the screen; `events`: events read in the feed; `unsupported`: recurring events with a rule outside the supported set.

After a failed refresh the screen keeps the events it had, with a red dot next to the clock.

## Memory

Nothing is held while the calendar is off (neither the display mode nor a ticked carousel page): turning it off gives its events back too. While it is in use, the device keeps four events (about 400 bytes); on screen, the screen's text (about 2.2 KB) and, during a download, the reader's working state (about 2.3 KB) and the HTTP connection. On another carousel page only the four events stay, so the calendar can show them as soon as it comes back.
