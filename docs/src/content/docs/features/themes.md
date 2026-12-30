---
title: Theme clocks
description: Create, install, and run declarative animated clock faces.
---

The theme engine is available on every display target except the lean ESP8266
image (`smalltv_lean`), which leaves it out to keep the heap headroom that image exists to protect. A theme holds data
and assets only, never executable code, so a new clock face needs only theme
files and no firmware change.

## Install and select

1. Open **Display → Theme clocks** in the device web UI.
2. Choose a `.stheme` file and click **Install .stheme**.
3. Choose the installed theme and click **Use theme**. Selection survives reboot.
4. Set the timezone under **Clock & night mode**. Theme mode starts NTP even when
   night mode is off. Unsynchronized time fields display `--`.

The repository includes `examples/themes/pixel-room.stheme`, a complete example
with a background, animated cat, time, and date. Its source assets and manifest
are in `examples/themes/pixel-room/`. `examples/themes/live-status.stheme`
demonstrates scrolling text and fetched-data bindings; see
[Example: a dynamic dashboard](#example-a-dynamic-dashboard).

## Rotate clock themes

To cycle through installed faces, [set the order and timing of clock
rotation](/smalltv-mod/features/theme-rotation/) in **Display → Theme clocks**.

## Community themes

Themes that others publish in repositories of their own. This project does not
run or check them; questions about a theme go to its author.

- [Sky Hills and Sky City](https://github.com/sanerdemirel/smalltv-sky-themes):
  the sky over hills or over a city skyline follows the weather and the light
  outside. Needs firmware v3.19.0 or later (the device location in a data
  source; the 40-layer limit is there from v3.17.0). Licence: CC BY-NC 4.0.
- [SmallTV Clock Gallery](https://yagee.github.io/smalltv-mod/) by
  [@yagee](https://github.com/yagee) offers live previews and individual
  `.stheme` downloads for 60 clock faces. The original theme artwork, layouts
  and embedded Pixel Classic glyphs are licensed under
  [CC BY-NC 4.0](https://creativecommons.org/licenses/by-nc/4.0/).
  For Russian dates, select Russian before downloading and use smalltv-mod
  v3.21.0 or later.
- [Island Time](https://github.com/dotdavid/smalltv-islandtime) by
  [@dotdavid](https://github.com/dotdavid): a pixel-art castaway goes about his
  day on a tiny island, with live weather and the real moon phase. Seven holiday
  editions, each theme in °C or °F and with a 12- or 24-hour clock. Needs
  firmware v3.19.0 or later (the device location in a data source).
  Licence: MIT.

## Design in SmallTV Studio

[SmallTV Studio](https://giovi321.github.io/smalltv-studio/) is the visual
editor for theme clocks. It runs in the browser with nothing to install; the
source is in its own [repository](https://github.com/giovi321/smalltv-studio).

[![SmallTV Studio editing the Pixel Room theme](/smalltv-mod/assets/studio.png)](https://giovi321.github.io/smalltv-studio/)

- Text, image, animation, and shape layers on a live 240×240 canvas
- A timeline with a simulated date and time, and a preview of the clock before
  its first NTP sync
- Data sources and bindings, with preview values for the fields
- Export as a `.stheme` package or as a source folder that
  `tools/smalltv_theme.py build` turns into the same package
- **Send to TV** installs the theme on the device over its API and can activate it

Packages exported by the editor pass the firmware's validator unchanged. This
repository keeps the format, validator, packer and offline preview tools, so CI
can build and check themes without the editor. The rest of this page documents
the format for hand-written themes and the command-line tools.

[SmallTV Pomodoro](https://github.com/davicorrea0/smalltv-pomodoro), a separate
alternative firmware for the SmallTV-ultra, has its own installable clock faces.
The two projects are working on a shared theme format, so that one `.stheme`
package runs on both firmwares
([#31](https://github.com/giovi321/smalltv-mod/issues/31)). Until that lands,
packages for one firmware do not install on the other.

Notifications keep their existing behavior and cover the active theme. When the
notification ends, the theme is restored with the current time and animation
frame. Theme mode can be selected directly or ticked as **Theme clock** under
Carousel, where it rotates with the other features. The tick is off by default:
with no theme installed the slot would only show `Select an installed theme`.

Use **Remove** to delete an inactive theme. To replace the currently selected
package, first choose another display mode and **Save settings**, remove the old
package, then install the replacement. Duplicate installed IDs are rejected.
Unreadable or invalid packages remain listed with their filename ID, size, and
validation error. **Use theme** is disabled for them, but **Remove** remains
available, including when a corrupt package was selected. Removing that package
clears the saved selection; install or select a valid theme to resume the clock.
Up to 16 packages can coexist, subject to available filesystem space. Firmware
updates do not require reinstalling packages. Settings export contains the selected
ID, not the package files; keep your source themes and `.stheme` files separately.

Installing a package also records its name, author, version and size in one
index file for all themes, `/themes/.index` (one line per theme; one file,
since every file takes at least one 8 KB block of storage on the ESP8266).
The list reads that index instead of validating every package again, so it
never needs to free the running theme. A package without a matching line
(installed by an older firmware, or changed since) is validated once, the
next time the list is opened, like any other package parse. So is a package
whose line has no list of location hosts. Firmware 3.19.0 and older writes such
lines, so the first list after an update from them checks those packages once.
Firmware 3.18.0 and older also drops the hosts of every theme whenever it
installs or deletes one; that check brings them back. A package that
fails is listed with its error and checked again each time. Selecting a theme
always runs the full validation. The `<id>.meta` files that firmware 3.1.0
and 3.1.1 wrote, one per theme, are removed when the device starts.

## Create with an AI agent

The repository includes a skill in the [Agent Skills format](https://agentskills.io/),
[`skills/smalltv-theme-clock`](https://github.com/giovi321/smalltv-mod/tree/main/skills/smalltv-theme-clock).
Describe the clock you want. The agent asks a few questions (digital or analog, 12 or 24
hours, date, live data, colors), writes the source folder, and builds the `.stheme` with a
PNG and animated GIF preview. Where it runs on your network, it can also install the theme
on the TV.

To use it, copy the `skills/smalltv-theme-clock` folder into your agent's skills directory,
or zip it (one top-level `smalltv-theme-clock/` folder) for apps that take skill uploads.

The skill ships its own pure-Python packer, validator and renderer (Python 3.9+ and Pillow),
so it needs no compiler or PlatformIO. Its packages are byte-identical to
`tools/smalltv_theme.py build` and its previews match the firmware renderer pixel for pixel.
It uses spec 1 unless the design needs a spec 2 feature. Its default palette is the one from
`examples/themes/live-status`.

## Create a source theme

```text
pixel-room/
├── theme.json
├── images/background.png
├── animations/cat/000.png
├── animations/cat/001.png
└── fonts/                  (spec 2: fonts, see Fonts in the package)
```

The desktop tools require Python 3.10+, Pillow and a C++11 compiler (`c++`, `g++`,
or `clang++`; set `CXX` if needed). On Linux/macOS/WSL, prepare the dependencies:

```bash
python3 -m venv /tmp/smalltv-theme-venv
source /tmp/smalltv-theme-venv/bin/activate
pip install -r tools/requirements-theme.txt
pio pkg install -e smalltv_esp32_8mb
```

PlatformIO provides the ArduinoJson headers and built-in font used by the firmware.
An existing firmware build already has them. No device or firmware recompilation
is needed: the native desktop adapter compiles automatically on first use and is
cached under `.pio/theme-host/`. Alternatively, point `SMALLTV_ARDUINOJSON_INCLUDE`
and `SMALLTV_GFX_INCLUDE` at library source directories containing `ArduinoJson.h`
and `font/glcdfont.h`.

Validate, build and preview a theme:

```bash
python3 tools/smalltv_theme.py validate examples/themes/pixel-room
python3 tools/smalltv_theme.py build examples/themes/pixel-room /tmp/pixel-room.stheme
python3 tools/smalltv_theme.py validate /tmp/pixel-room.stheme
python3 tools/smalltv_theme.py preview /tmp/pixel-room.stheme /tmp/pixel-room.html \
  --time 2026-09-18T10:24:55 --seconds 10 --fps 15
```

`validate` accepts a source directory or an installed-format `.stheme`. Both paths
use the firmware's own C++ validation, including every compiled frame. Source
validation also checks asset decoding and safe relative paths. Errors name the
field or asset, for example `layers[0].color: expected a color in #RRGGBB form`.
`build` validates before writing its output. The older
`python3 tools/theme_pack.py SOURCE OUTPUT.stheme` command still works and runs
the same validation.

Open the generated HTML in a browser. It contains the images and controls needed
for offline playback, pause, seeking and replay. A ready-made example lives at
`examples/themes/pixel-room-preview.html`; open it directly, no tools needed.
Preview generation accepts source directories too. It uses the same C++ compositor,
RGB565 blending and bitmap font as the device, and advances time across day/month/year
boundaries. `--time` is the desired local wall time without a UTC offset, defaulting
to the computer's current wall time. Duration is 1 to 60 seconds, sampled at 1 to 15 FPS.
The recorded clip stops at its end; Replay restarts it. A lower preview sampling
rate can skip intermediate animation frames. Panel correction, hardware latency
and notifications are not simulated. The preview's playback controls are desktop
HTML, never included in `.stheme` packages.

A theme that declares `data` fields has nothing to fetch on a desktop, so preview
generation accepts repeatable `--data source.field=value` arguments and holds
those values for every sampled frame instead:

```bash
python3 tools/smalltv_theme.py preview examples/themes/live-status \
  examples/themes/live-status-preview.html --seconds 8 --fps 15 \
  --time 2026-09-22T12:00:00 \
  --data status.label='SmallTV dynamic dashboard headline' \
  --data status.level=82 --data status.state=Warning
```

Each key must reference a field declared in the theme's `data` block, exactly
once; an unknown key, a missing `=`, an empty key, a duplicate key, or more than
32 values fails the command before it writes any output. Injected values only
affect the preview frames; they cannot change package validation or which
assets are read. `examples/themes/live-status` is the reference fixture for this
workflow: see [Example: a dynamic dashboard](#example-a-dynamic-dashboard).

This utility converts image pixels on your computer. The device reads RGB565
assets directly; it does not decode PNG/GIF/TTF. The package stores the same
manifest values, including logical source paths. A future compiler can replace
the asset provider without changing those paths. GIF extraction and advanced
compiler features are not implemented. Images are stored compressed
(STI2, see [Device package format](#device-package-format)) only in a theme
with `"spec": 2`, and only such a theme can carry its own
[fonts](#fonts-in-the-package), which the packer compiles from TrueType files.

## Manifest

```json
{
  "spec": 1,
  "theme": {"id": "minimal-clock", "name": "Minimal Clock", "author": "You", "version": "1.0.0"},
  "display": {"width": 240, "height": 240, "background": "#000000"},
  "layers": [
    {"id": "clock", "type": "text", "x": 120, "y": 100, "anchor": "center", "value": "{HH}:{MM}", "size": 48, "color": "#ffffff"},
    {"id": "date", "type": "text", "x": 120, "y": 150, "anchor": "center", "value": "{WD} {DD} {MON}", "size": 16, "color": "#aaaaaa"}
  ]
}
```

All fields shown at the root, in `theme`, and in `display` are required.
`spec` is 1 or 2. Spec 2 lets the packer store images as STI2, which is much
smaller for images with transparent areas or few colours. Firmware up to
3.1.1 refuses a spec 2 theme; when it has STI2 images, the message there is
"Invalid or truncated .stheme package", because that firmware checks the
images before it reads the manifest. A spec 1 theme packs exactly as before. Spec 2
also lets a binding read a [built-in value](#built-in-sources). The
canvas is always 240×240 with the origin at the top left. Coordinates and sizes
are integer pixels. Layers draw in array order, back to front; IDs must be unique.
Unknown fields, unsupported types, invalid values, and unknown text variables are
rejected. Nothing evaluates expressions or runs scripts.

## Small JSON data sources

A theme may declare up to four small JSON sources. The firmware fetches each URL
periodically and exposes only the declared fields to text layers. A response is
limited to 2 KiB, and a source can declare at most eight fields. The minimum
refresh interval is 10 seconds.

One request is in flight at a time, and every request is bounded by a
deadline that header and body reads also check: three seconds, or ten seconds
for an `https://` source on the ESP32 boards. On the ESP32 boards
the fetch runs in a background task, so a stalled or slowly trickling response
cannot hold up the display loop; the task's 8 KiB stack exists only while
fetching, and connect and TLS handshake timeouts are the same as the deadline.
HTTPS gets the longer deadline there because a TLS handshake on the single
120 MHz core of the ESP32-C2 boards can take a good part of three seconds by itself. The
ESP8266 has no FreeRTOS, so there the fetch is one blocking call in the main
loop, like the ticker and radar fetchers. Both HTTP and HTTPS have a
three-second deadline. The ESP8266 checks it after the TLS fragment probe
returns, so a slow probe can hold up the display for longer. A theme cannot
set its own deadline. Switching themes cancels the old request and discards
its result.
Failed requests keep the last displayed values. A source that failed is tried
again after 1, 2, 4 and 8 minutes, then at its own interval, and a success goes
back to the interval at once; a wait is never longer than the interval.

The reply is parsed while it arrives and only the declared fields are kept, so
the firmware never holds the reply (or a document of all of it) in memory. On
the ESP8266, check free heap and the largest free block with the theme running.
Plain HTTP needs 8,240 bytes free (the 5,120-byte Wi-Fi reserve plus 3,120
bytes for the fetch) and a 1,536-byte block.

For HTTPS the ESP8266 first checks for 22,632 bytes free and a 6,900-byte
block. It probes the server for support for 512-byte TLS records (MFLN)
unless a previous probe succeeded for that host and port. It checks memory
again before connecting, even on a cache hit. For 512-byte records the
same limits apply.
Otherwise the full 16 KiB receive buffer needs 38,504 bytes free and a
17,000-byte block. The standard ESP8266 image has too little RAM for that
fallback. A memory refusal leaves the theme loaded. The source retries on
the same schedule as a failed fetch.

The ESP8266 remembers up to four successful probes across theme changes.
Each hit saves one connection. A failed probe is retried at the source's
next scheduled fetch. Host names longer than 47 bytes are probed on every
fetch. Rebooting clears the cache.

Three consecutive connection failures for a host and port trigger a new
probe on the next fetch. Other transport errors and a connection closing
short of the declared reply length trigger it after one failure. An HTTP
error status or invalid JSON alone leaves the cached result in place.

The reply's parse may take at most 2 KiB on the ESP8266 and 8 KiB on the
ESP32 boards. A reply that needs more fails the whole source, like any failed
fetch, and keeps its old values: on the ESP8266, 2 KiB holds the usual
weather replies, but not a source with eight fields and long paths, or a field
that names a long string or a list. The reply's root must be a JSON object or
a list: anything else (`"x"`, `42`, an error page) is refused and the source
keeps its old values. Firmware before v3.8.0 accepted such a reply, with every field showing `--`.
On the ESP32 boards an HTTPS source needs about 58 KB of free heap and a
17,000-byte block when its fetch starts, because the TLS library takes about
50 KB during the fetch; below that the fetch is refused, not started.
`/api/status` reports `fetchRefused` (fetches refused for memory since boot,
on every board) and `fetchLast` (`ok`, `refused`, `failed`, `nolocation` or `noconsent`) once a fetch has
ended.
When a value changes, only text whose rendered content changed is repainted,
including the area needed to erase its previous contents.

```json
{
  "data": [
    {
      "id": "weather",
      "url": "https://example.local/weather.json",
      "interval": 300,
      "insecureTls": true,
      "fields": [
        {"id": "temp", "path": "main.temp"},
        {"id": "city", "path": "name"}
      ]
    }
  ],
  "layers": [
    {"id": "reading", "type": "text", "x": 120, "y": 90,
     "anchor": "center", "value": "{weather.city} {weather.temp}C",
     "size": 16, "color": "#ffffff"}
  ]
}
```

The `path` is a dotted path through JSON objects. Values are rendered as short
strings; missing values show `--`. An optional `"decimals"` (0 to 3) rounds a
field's number where text shows it, half away from zero: with `"decimals": 0`,
`13.5` shows as `14` and `-0.4` as `0`; with `1`, `7` shows as `7.0`. The
rounding works on the digits as fetched, so `1.15` with `1` shows as `1.2`.
Bindings always use the exact value. Values that are not plain decimal numbers,
including numbers with an exponent such as `1e-6`, are shown as fetched. A
JSON string that holds a number (`"12.5"`) is rounded too, since the text is
what counts.
`decimals` needs firmware v3.8.0 or later and a
`"spec": 2` theme; a `"spec": 1` theme that uses it is refused with
`data[n].fields[m].decimals: needs "spec": 2`.

In a `"spec": 2` theme a path part that is only digits also picks an element
when the value at that step is a list: `daily.temperature_2m_max.0` is the first
entry of that list (today's highest temperature in an Open-Meteo reply), `.1`
the second. The index goes from 0 to 23 (enough for a 24-hour hourly list) and
has no leading zero. On an object the same digits stay an ordinary key, so
`named.0` keeps its meaning. Everything else reads `--`: an index past the end,
an index on a number, a string or `null`, a part such as `01`, `24` or `-1`, and
a path that ends on a whole list or object. A spec 1 theme still reads object
keys only. A list that a path goes into is parsed whole, so it has to fit the
parse limit (2 KiB on the ESP8266, 8 KiB on the ESP32; this is not the limit on
the size of the reply); ask the service for few entries (Open-Meteo:
`forecast_days=2` or `forecast_hours=24`). The filter cannot tell a list from an
object, so a digit part in a spec 2 theme keeps the whole parent in the parse,
and a path such as `stats.3` into a large object keyed `"0"` to `"40"` can pass
the parse limit and refuse the fetch. List indexes need firmware v3.10.0 or later; firmware up to v3.9.0
shows `--` for such a field.

#### The device location in a URL (spec 2)

A source with `"location": true` may use `{lat}` and `{lon}` in its `url`. At each
fetch the firmware puts the device location there (the one set under **Clock & night
mode**, which the sun dimming and the radars use too), as a decimal number with 2
places, a `-` for south or west: `51.50`, `-33.75`. So one theme works anywhere
without being repacked:

```json
{"id": "weather", "interval": 900, "insecureTls": true, "location": true,
 "url": "https://api.open-meteo.com/v1/forecast?latitude={lat}&longitude={lon}&current=temperature_2m&timezone=auto",
 "fields": [{"id": "temp", "path": "current.temperature_2m"}]}
```

- Only `{lat}` and `{lon}` exist. Any other `{...}`, a `{` that is not closed or a lone
  `}` in the URL of such a source is refused. There is no `{tz}`; Open-Meteo's
  `timezone=auto` does the same job.
- `location` needs `"spec": 2` and at least one placeholder in the URL. Without
  `"location": true`, `{lat}` and `{lon}` in a URL are refused (a URL without the
  key is read as before, apart from these two names).
- The URL is at most 200 bytes after it is filled in. The package check counts
  `{lat}` as 6 bytes and `{lon}` as 7 (`-90.00`, `-180.00`), so a URL that is
  accepted fits for every place.
- The location goes out with 2 decimals (about 1 km). A weather source needs no more, and 4
  decimals (about 10 m) can name a house, in a link that is often plain `http://`. The
  rounding is half away from zero, and a place never prints as `-0.00`. Only the URL text is
  rounded: the saved setting keeps its decimals. A place near 0, 0 still counts as set (`0.00`).
- A changed location is used by the next fetch of the source; the theme is not reloaded.
- With no location set (latitude and longitude both 0) no request is made and the
  old values stay. This is not a failed fetch, so it has no 1, 2, 4 and 8 minute
  steps: the source is looked at again every 5 seconds, and the request goes out
  within seconds of the location being set. `/api/status` shows
  `"fetchLast":"nolocation"`.
- A firmware without this feature refuses the whole theme (`data[0]` has an
  unknown key `location`) rather than sending `{lat}` as text. The feature
  needs the first release after v3.18.0.
- The host of such a source is the part of the URL after the scheme, up to the first `/` (or
  the first `:` of a port). It is not empty (`http://:80/f?q={lat}` has a port and no name), at most
  96 bytes, and holds only letters, digits, `-`, `.`, `_`.
  The device shows the host to the user, see below. So that the host in the list is the one
  the device connects to, the part of the URL before its first `/` may not hold `@` (no user
  info), `?`, `#`, `\`, `{`, `}`, `[` or `]`. In particular `{lat}` and `{lon}` cannot be in the
  host (it would change with the place, and the place would go to the name server), an IPv6
  address in `[ ]` is not accepted, and a URL needs a `/` after the host:
  `http://wx.example/?q={lat}`, not `http://wx.example?q={lat}`.

**The user decides, per theme.** The location is personal data, and the author of a theme
picks the server it goes to. So a theme with a `"location": true` source sends nothing until
the user has switched that on for that theme:

- In the web page, the theme list says **"Send the device location to `<host>`"** with a box,
  off by default. `GET /api/themes` has `locationHosts` (the hosts of the location sources,
  separated by a comma, each once) and `locationConsent` (`true` or `false`) for such a theme,
  and neither key for any other.
- Switch it on or off with `POST /api/themes/location`, JSON `{ "id": "...", "allow": true,
  "hosts": "a.example,b.example" }`. `hosts` is the list the user was shown (`locationHosts`
  of `GET /api/themes`, as it was) and is needed to switch on. The same login and Host/Origin
  check as the other theme routes. Switching on reads the package (`404` if it is not
  installed, `400` if it is invalid, has no location source or has no `hosts`, `503` when
  there is not enough memory to read it: try again). If the package has other hosts than
  `hosts` now (the same ID was installed again, from another tab, while the list was open),
  the answer is `409` and nothing is switched on: the page reads the list again and shows the
  new hosts. Switching off needs no `hosts`, no package and no memory: the switch is off at
  once. It answers `500` if the list of themes cannot be written; the switch is off all the
  same, and no stored list is left that could turn it on again.
- Without the switch the fetch is skipped as with no location set: no request is made, the old
  values stay, and `/api/status` shows `"fetchLast":"noconsent"`. This is checked before the
  location is read, so a device with no location set says `noconsent` too. A skip is not a
  failed fetch (no 1, 2, 4 and 8 minute steps, and the count of a source that really failed
  is not touched): the source is looked at again every 5 seconds, so switching it on brings
  the request within seconds, not after the source's interval.
- `fetchLast` is how the last fetch or skip of any source of the theme ended. While one source
  is skipped it says `noconsent` or `nolocation`, except for the moment after another source
  of the theme has fetched.
- A change counts at the next look, within 5 seconds. A request that is already running when
  the user unticks the box still completes, with the location in it: it is not cut. The box
  stops the next ones.
- **A new install asks again**: installing a theme (an ID can only be installed again after
  it was removed), and removing it, clear its switch. Switching on is never copied from a
  settings export or import (`/api/export`, `/api/import`): it is not part of the settings.
- The switch is kept with the list of installed themes. If that list is lost and written
  again from the packages, the switches are off; it can be lost, it cannot turn itself on.
- **A factory reset switches every switch off.** The installed themes stay, and each asks
  again before it sends the location. Nothing keeps the choices of the device before the reset.
- The list shows the hosts of the URLs in the package, as the author wrote them.

URLs must use `http://` or `https://`. Because
this path cannot validate server certificates, an HTTPS source must explicitly
set `"insecureTls": true`. Without it the package is rejected, so a theme
cannot use unverified TLS without saying so. Data fetching is owned by theme mode and does not
affect notifications or other display modes.

Installing a theme installs its data sources too: the device will periodically
poll every URL the manifest declares, including addresses on your LAN. Only
install themes from sources you trust: a manifest's `data` block is not
sandboxed beyond the request limits above (2 KiB response, one in-flight
request, three-second deadline, ten seconds for HTTPS on the ESP32 boards).

Fetched values are scalars used as-is: to interpolate into text (above), or to
drive a layer's position, size, color or animation frame through the bindings
below. There are no history buffers, line charts, aggregation or arithmetic
expressions: a fetched number maps to a property through exactly one declared,
bounded rule. Spec 2 adds two bounded exceptions: a path can pick one element
of a list (above), and a layer can be shown or hidden by `show` rules (see
[Showing and hiding layers](#showing-and-hiding-layers-spec-2)).

Every layer needs `id`, `type`, `x`, and `y`. The device clips geometry outside the
canvas. Colors are exactly `#RRGGBB`, case insensitive; asset alpha is supported.

### Text

Required fields: `value`, `color`, and `size` unless a spec 2 layer names a
`font` instead (see [Fonts in the package](#fonts-in-the-package)). Optional
`anchor` defaults to `top-left`.
Anchors position the complete text cell rectangle:

| Vertical position | Left | Center | Right |
| --- | --- | --- | --- |
| Top | `top-left` | `top-center` | `top-right` |
| Center | `center-left` | `center` | `center-right` |
| Bottom | `bottom-left` | `bottom-center` | `bottom-right` |

A text layer without `font` uses the built-in ASCII bitmap font. `size` is the exact cell height in pixels,
8 to 96; cell width is `ceil(size × 6 / 8)`. No wrapping or multiline text. Sizes
8, 16, 24, etc. give uniform pixel scaling. Text is transparent over lower layers.
Month and weekday names are English in a `"spec": 1` theme; the device's configured
timezone applies. In a `"spec": 2` theme they follow the device language
(see [Localized text](#localized-text)).

| Token | Value |
| --- | --- |
| `{HH}` | 00–23 hour |
| `{hh}` | 01–12 hour |
| `{MM}` | 00–59 minute |
| `{SS}` | 00–59 second |
| `{DD}` | 01–31 day |
| `{MON}` / `{MONTH}` | Abbreviated / full month |
| `{WD}` / `{WEEKDAY}` | Abbreviated / full weekday |
| `{YYYY}` | Year |

A theme with `"spec": 2` also accepts these tokens, so one text can use the
union of what this firmware and SmallTV Pomodoro offer. They need firmware
v3.4.0 or later:

| Token | Value |
| --- | --- |
| `{H}` | 0–23 hour, no leading zero |
| `{MO}` | 01–12 month number |
| `{AMPM}` | `AM` for 00:00–11:59, `PM` for 12:00–23:59 |
| `{device.focusToday}`, `{device.focusGoal}`, `{device.streak}`, `{device.humidity}`, `{device.temperature}`, `{device.wifi}` | The firmware's value, as text, exactly as it supplied it |

Two more tokens need a `"spec": 2` theme. `{WW}` needs firmware v3.7.0 or
later, and `{YY}` needs firmware v3.8.0 or later:

| Token | Value |
| --- | --- |
| `{WW}` | 01–53 ISO 8601 week (weeks start on Monday; week 1 holds the year's first Thursday) |
| `{YY}` | 00–99 the last two digits of the year (2026 is `26`, 2100 is `00`) |

The first days of January can belong to the last week of the year before (52 or
53), and the last days of December to week 1 of the next year. Like the clock
tokens, `{WW}` and `{YY}` show `--` until the clock has been set. `{YY}` is
`{YYYY}` without the century, so `{DD}.{MO}.{YY}` reads `24.08.26`.

`{hh}` is the 12-hour clock with a leading zero, so `{hh}:{MM} {AMPM}` reads
`03:04 PM`; `{H}:{MM}` reads `15:04`. Like the other clock tokens, the three
clock tokens show `--` until the clock has been set. A `{device.*}` token shows
`--` when the firmware does not supply that value, which is always the case on
this firmware today (see [Built-in sources](#built-in-sources)), so a layout
that must also run here should leave room for `--`. The names are the same as
for bindings; `time.*` is not a text token, because `{HH}`, `{MM}` and the other
clock tokens already cover it.

In a `"spec": 1` theme none of these is accepted: `{H}`, `{MO}`, `{AMPM}`, `{WW}`, `{YY}` and
`{device.*}` are unknown variables, so the package is refused when it is checked
with `layers[n].value: use printable ASCII and declared clock/data variables only`,
the same as any other unknown `{...}`. (A spec 1 theme that declares its own
`data` source called `device` keeps using `{device.<field>}` as a fetched
field, as before.) `tools/smalltv_theme.py preview --data device.temperature=21`
supplies a device value for a spec 2 theme, to see what the layer shows with and
without it.

#### Localized text

Localized text needs firmware v3.4.0 or later. The device has a language setting (Settings, Clock & night mode, Clock language;
`clock.lang` in the settings file). It takes `en`, `pt`, `es`, `fr`, `de`, `it` or `ru`
and defaults to `en`. In a `"spec": 2` theme:

- `{MON}`, `{MONTH}`, `{WD}` and `{WEEKDAY}` use the clock language.
  The six Latin-script languages use ASCII (Portuguese `Marco`, `Terca-feira`,
  Spanish `Miercoles`, French `Fevrier`, German `Maerz`), and the abbreviations come
  from tables, not from cutting the name (French `Juin` and `Juil`, `Sept`;
  Portuguese `Set`; German `Son`, `Mon`). A `"spec": 1` theme keeps English names, whatever the
  device language.
- Russian (`ru`) needs [an STF2 font](#russian-dates) on the layer. The engine
  uses the English name for a token if any letter of its Russian name is
  missing. This also applies to the built-in font and STF1 fonts.
- A text layer's `value` may be an object with one string per language instead
  of a single string:

```json
{"id": "greeting", "type": "text", "x": 120, "y": 60, "anchor": "center", "size": 16, "color": "#ffffff",
 "value": {"en": "Today is {WEEKDAY}", "pt": "Hoje e {WEEKDAY}", "es": "Hoy es {WEEKDAY}"}}
```

`en` is required and is shown for any language the object does not list, so a
theme never shows an empty layer. The other keys are the codes above, in lower
case; any other key is an error. Every string follows the rules of a plain `value`
(1 to 128 printable ASCII bytes, only declared variables), is checked when the package
is installed, and may use any variable. The object has at most seven entries, one
per language, and the non-English texts of a whole theme share 1,024 bytes of RAM: each counts
28 bytes and, past 15 characters, its text too, so that is about 36 short ones or
6 of 128 characters (the English ones are not counted). In a `"spec": 1` theme an object is refused with the layer named, so
the package never installs half-working. Changing the device language redraws
the text at once.

`smalltv_theme.py preview` takes `--lang CODE` to preview a language (default `en`).
Text on a layer whose size or position depends on the language is up to the author:
leave room for the longest string.

#### Fonts in the package

Fonts need firmware v3.6.0 or later. A theme with `"spec": 2` can bring its own fonts, antialiased over the layers
below. A text layer names one with `font` and gives no `size`: the font's line
height is the layer's height. Layers without `font` keep the built-in font.

```json
{"id": "time", "type": "text", "x": 120, "y": 106, "anchor": "center",
 "value": "{HH}:{MM}", "font": "clock", "color": "#ffb000"}
```

The packer compiles `fonts/clock.json` in the source theme into
`fonts/clock.stf` in the package, from a TrueType file next to it:

```json
{"file": "BebasNeue-Regular.ttf", "size": 80, "glyphs": "0123456789:"}
```

| Field | Value |
| --- | --- |
| `file` | A TrueType (`.ttf`, glyf outlines) file in `fonts/` |
| `size` | Pixels per em, 4–200 |
| `glyphs` | Printable ASCII and up to 128 extra BMP characters, for example `"0123456789:"` |
| `fallback` | Optional: one of `glyphs`, or `-`, which every font keeps; drawn for any character the font lacks. Default `?` when kept, else `-` |
| `grain` | Optional, cosmetic: `{"seed": 0-65535, "density": 1-100, "strength": 1-100}`, all integers. A chalk look, see below |

Keep only the characters the theme shows. Each adds bitmap data to the package.
Each extra STF2 character also needs three bytes of RAM. For a clock face, the digits and `:` are enough; for
`{WD}` and `{MON}`, add the letters of the names in each language the device
may be set to (see [Localized text](#localized-text)), and of every string of a
localized `value`. A character the
font lacks, including any byte a fetched value brings outside printable
ASCII, is drawn as the fallback glyph. Every font keeps `-`, which need not
be listed: the device draws `--` for a value it does not have yet, such as
`{HH}:{MM}` before the clock is set. The packer refuses a text layer whose
text outside `{tokens}` has a character its font lacks. The line box fits the
ink of the glyphs kept, so `anchor` places what is drawn; some of that ink
must reach above the baseline. Each glyph's ink lies within its advance: the
compiler widens a glyph's advance rather than cut off ink that reaches past
it. The compiler reads the outlines itself, without
FreeType, so the same font and settings give the same bytes on any computer.
It does not apply hinting or kerning. To check a font on its own:

```bash
python3 tools/theme_font.py fonts/BebasNeue-Regular.ttf /tmp/clock.stf --size 80 --glyphs 0123456789:
```

The optional `grain` is cosmetic and happens in the packer: the
package holds an ordinary `.stf`, so the device does nothing different. The
packer picks `density` percent of the pixels of every glyph by a fixed integer
hash of `seed`, the glyph, the column and the row, and lowers each picked
pixel's coverage by `strength` percent times a random share between a half and
all of it. That gives the worn look of chalk on a board. It only ever lowers
coverage inside the glyph's ink box, so no glyph moves or changes its advance
or the line height. The whole step uses integers only, so the same settings
give the same bytes on every computer and Python version. Without `grain` the
font is byte for byte the one the packer built before the key existed. A bad value is refused
with the field named, for example `fonts/clock.json: grain.density: expected an
integer from 1 to 100`.

```json
{"file": "BebasNeue-Regular.ttf", "size": 80, "glyphs": "0123456789:", "grain": {"seed": 7, "density": 40, "strength": 70}}
```

A theme may use up to four fonts, and a package with more than four `.stf`
entries is refused. The device stores each advance in one byte of RAM.
STF2 uses 95 advance bytes for ASCII and three bytes per extra glyph
(two for the code point and one for the advance). The device reads the glyph bitmaps from the package while it
draws, one glyph row at a time. A theme with a font layer also keeps the
last 16 glyph records it read (128 bytes, allocated when the theme is
loaded), so each row of a text reads only the bitmaps. Checking a font reads
it in 64-byte pieces and yields to the system after every glyph; the bitmap
area alone can require up to 1,024 such reads.

Fonts carry their own licence: use fonts whose licence allows embedding,
such as the [SIL Open Font License](https://openfontlicense.org), and ship
the licence text with the theme source. The package itself holds subsets of
the font, so name the font, its copyright holder and its licence in the
theme's `author`, which travels with the package. `examples/themes/bebas-clock`
uses Bebas Neue (OFL, `fonts/OFL.txt`) in two sizes, with `"author":
"smalltv-mod; font Bebas Neue (c) Dharma Type, OFL"`; its package is
14,240 bytes.

Firmware before 3.6.0 refuses a package with fonts with "Invalid or truncated
.stheme package". A spec 1 manifest with `font` is rejected with
`layers[N].font: needs "spec": 2`, and a spec 1 package with an `.stf` entry
with `fonts/<name>.stf: font needs "spec": 2`. A font whose baseline is 0 or
below the line box is refused with `fonts/<name>.stf: font baseline must be 1
to the line height`.

#### Russian dates

Use firmware with STF2 support. Versions through v3.20.0 refuse packages
containing STF2 fonts. The packer warns when it writes one. A font with
only ASCII characters still builds as STF1.

Put a Cyrillic TrueType font next to `fonts/date.json`. This example covers
Russian and English date names, digits and spaces. Add any punctuation
used by the layer and keep the font licence with the source.

```json
{"file":"DejaVuSansMono.ttf","size":16,"glyphs":" 0123456789ADFJMNOSTWabcdeghilmnoprstuvyАВДИМНОПСФЧЯабвгдеийклмнопрстуфцьюя"}
```

Set `"spec": 2` and use `"font": "date"` on the date layer in place of
`size`. Select **Русский** in **Clock language**. The Russian month depends
on the selected text layer's value. With `{DD}` in that same string,
`{DD} {MONTH}` gives **18 декабря**. The order does not matter.
`{MONTH} {DD}` also uses the genitive. A separate `{MONTH}` gives **Декабрь**.
The abbreviations `{WD}` and `{MON}` give **Пт** and **Дек** for Friday in
December. Manifest strings, including `ru` translations, still use printable
ASCII. Only the firmware's date tokens produce Cyrillic letters.

#### Scrolling text

A text layer whose rendered content is wider than a declared viewport can
scroll horizontally, instead of being clipped:

```json
{"id": "headline", "type": "text", "x": 20, "y": 40, "value": "{status.label}",
 "size": 12, "color": "#ffffff",
 "scroll": {"width": 200, "mode": "loop", "speed": 30, "pause": 1200, "gap": 24}}
```

| `scroll` field | Type | Range | Required | Meaning |
| --- | --- | --- | --- | --- |
| `width` | integer | 1–240 px | yes | Width of the clipping viewport |
| `mode` | string | `"mode": "loop"`, `"mode": "bounce"` | yes | Motion behavior |
| `speed` | integer | 1–240 px/s | yes | Horizontal speed |
| `pause` | integer | 0–10000 ms | no, default 1000 | Hold time at the initial position, and for bounce, at both ends |
| `gap` | integer | 0–240 px | loop only, default 24 | Blank space between repeated copies |

`gap` is rejected in bounce mode; it has no effect there. `x`, `y`, and `anchor`
position the viewport, not the complete unscrolled string: `x: 120` with
`anchor: center` centers the 200px viewport at x=120, not the full text. The
viewport height is `size`; its width is `scroll.width`. It clips to the 240×240
canvas like any other layer, and text is additionally clipped to the viewport
even when a wider dirty region from another layer overlaps it.

If the rendered text fits within the viewport, it stays fixed at its initial
position and never schedules a repaint. Otherwise scrolling starts after
`pause` milliseconds. In `loop` mode, the text moves continuously in one
direction; once it has scrolled past its own width plus `gap`, it wraps back to
the start and pauses again; the gap is where a second, repeated copy would
begin. In `bounce` mode, the text moves to its far edge, pauses, reverses, moves
back to the start, and pauses again, alternating direction on every cycle.
Timing uses elapsed milliseconds and a subpixel accumulator, the same technique
frame animation uses. A late update jumps straight to the due integer pixel
offset without replaying intermediate frames, and 32-bit millisecond wraparound
is handled. A display write is scheduled only when the visible integer pixel
offset changes.

Changing the expanded text, or a binding that affects `size`, `scroll.width`, or
`scroll.speed`, resets scroll position, phase, and direction to their initial
state and restarts the pause. Any other change (an unrelated data value, a
binding affecting `x` or color, or calling the engine's notification-recovery
`invalidate()`) does not reset scroll progress; switching themes does.

### Image

```json
{"id":"background","type":"image","x":0,"y":0,"source":"images/background.png"}
```

Dimensions come from the asset, between 1×1 and 240×240. No runtime scaling.
PNG alpha is preserved and composited against the layers below it.

### Shape

```json
{"id":"box","type":"shape","shape":"rectangle","x":20,"y":20,"width":200,"height":60,"cornerRadius":8,"fill":"#102030","stroke":"#ffffff","strokeWidth":2}
```

```json
{"id":"ring","type":"shape","shape":"circle","x":120,"y":120,"radius":110,"stroke":"#ffffff","strokeWidth":2}
```

```json
{"id":"line","type":"shape","shape":"line","x":20,"y":180,"x2":220,"y2":180,"stroke":"#ffffff","strokeWidth":2}
```

Rectangles use a top-left origin; circles use a center and radius. Rectangle and
circle strokes are inside their outer bounds. Lines use two endpoints, with a
centered stroke and round ends. `strokeWidth` defaults to 1 and supports 1 to 32.
Rectangles and circles need `fill`, `stroke`, or both; lines need `stroke`.

A rectangle's `cornerRadius` is optional, defaults to 0 (square corners), and
has a static manifest range of 0 to 120 px. After any bindings resolve, the
effective radius is clamped to `floor(min(width, height) / 2)`, so a rectangle
that shrinks (through a bound `width` or `height`) never draws rounding outside
its own bounds. Fill occupies the rounded outer shape; stroke occupies the ring
between that outer shape and an inner shape whose radius is
`max(0, cornerRadius - strokeWidth)`. A dynamic width or height that resolves to
zero makes the rectangle temporarily invisible, regardless of `cornerRadius`.

#### Arcs, hands and tick marks (spec 2)

Three more shapes exist only in a theme with `"spec": 2`, on firmware v3.4.0
or later. A spec 1 theme that
uses one is refused with `arc, hand and ticks need "spec": 2`, and a spec 1
theme installs exactly as before. All three are drawn in `stroke` alone, with no
`fill`, and take an optional `strokeWidth` of 1 to 32 (default 1).

```json
{"id":"progress","type":"shape","shape":"arc","x":120,"y":120,"radius":100,"start":0,"sweep":270,"stroke":"#47c2ff","strokeWidth":10}
```

```json
{"id":"minute","type":"shape","shape":"hand","x":120,"y":120,"length":90,"tail":20,"angle":0,"stroke":"#ffffff","strokeWidth":4}
```

```json
{"id":"dial","type":"shape","shape":"ticks","x":120,"y":120,"radius":112,"count":12,"length":10,"stroke":"#8a8a8a","strokeWidth":3}
```

Angles are whole degrees, 0 at 12 o'clock and growing clockwise, so 90 is
3 o'clock and a negative angle goes the other way (−90 is 9 o'clock).

* `arc` draws a ring segment about the center `x`, `y`: the outer edge is
  `radius` and the band is `strokeWidth` wide inside it, like a circle's stroke.
  It starts at `start` (−360 to 360) and runs `sweep` degrees (−360 to 360)
  clockwise, or counter-clockwise when `sweep` is negative. A `sweep` of 360 or
  more is a full ring and a `sweep` of 0 draws nothing, so a progress ring at 0 %
  is empty. A `strokeWidth` of at least `radius` fills the wedge. The
  ends are flat and radial. `radius` is 1 to 240
* `hand` draws a line through the pivot `x`, `y`, from `tail` (0 to 240,
  default 0) behind it to `length` (1 to 240) in front, in direction `angle` (−360
  to 360), with a centered stroke and round ends like `line`
* `ticks` draws `count` (1 to 60) evenly spaced radial marks around the center
  `x`, `y`, the first at 12 o'clock. Each runs `length` (1 to 240, stopped at the
  center) inward from `radius` (1 to 240), with round ends

`sweep` on an arc, `angle` on a hand and `radius` on an arc or ticks can be bound
(see [Dynamic bindings](#dynamic-bindings)), with an `output` of −360 to 360 for
`sweep` and `angle`. A minute hand is `angle` bound to the minute with `input`
`[0, 60]` and `output` `[0, 360]`; a progress ring is `sweep` bound to a
percentage with `input` `[0, 100]` and `output` `[0, 360]`. Nothing else about
these shapes moves: `start`, `length`, `tail` and `count` are fixed.

Everything is drawn with integers, with no framebuffer and no table: a pixel is
placed to within about a pixel of the exact geometry. When a bound angle or
sweep changes, only the shape's old and new bounding boxes are repainted, so a
single hand repaints two small boxes, not the dial behind it.

### Animation

```json
{"id":"cat","type":"animation","x":160,"y":170,"width":64,"height":64,"source":"animations/cat","frames":12,"fps":8,"loop":true}
```

An optional `"pause"` (0 to 60,000 ms, looping animations only) hides the layer
for that long after its last frame, then starts again at frame 0. It is rounded
up to whole frames. Other layers keep moving. A shower can rain for a few
seconds and then stop, without empty frames that would each cost an entry in the
package. `pause` is not allowed on an animation whose frame is
[picked by a value](#frame-by-value), with or without `group`: such a layer has
no "after the last frame". `"pause": 0` is allowed there and means no pause.
This `pause` is not the `pause` inside a text layer's [`scroll`](#scrolling-text)
object, which is a hold time of 0 to 10,000 ms for scrolling text only.

`pause` needs firmware v3.11.0 or later; v3.10.0 and earlier refuse the package
with `layers[0].pause: unknown field`.

All shown fields except `pause` are required. Source frames are `000.png`, `001.png`, etc.; their
dimensions must exactly match `width` and `height`. Each animation has its own
elapsed-time schedule, independent of clock text. Late rendering skips to the due
frame instead of queuing work. `loop:false` holds the final frame. Pausing under a
notification catches up when the theme becomes visible. Switching themes restarts
the animation. Only the required pixel rows are read, never a whole animation.
The renderer resolves each visible image/frame once per render pass and reuses
its asset handle across rows and dirty regions.

## Dynamic bindings

`bind` is an optional object on any layer, keyed by a supported property name.
Each key holds exactly one numeric mapping or color-stop binding, driven by a
fetched scalar. A binding's `source` is the same declared
`<data-source-id>.<field-id>` token accepted by text interpolation or, in a
`"spec": 2` theme, a [built-in source](#built-in-sources). Bindings are
recomputed from the parsed theme and the latest fetched values whenever those
values change (and, for a binding on `time.*`, whenever the clock moves); the
parsed manifest itself is never mutated. Only the changed
region is repainted: the union of the layer's old and new visible bounds.

### Numeric mapping

```json
{"bind": {"width": {"source": "status.level", "input": [0, 100], "output": [0, 200], "clamp": true}}}
```

| Field | Type | Required | Rule |
| --- | --- | --- | --- |
| `source` | string | yes | A declared data field or, in spec 2, a built-in source |
| `input` | two finite numbers | yes | Endpoints must differ; ascending or descending is allowed |
| `output` | two integers | yes | Both must fit the target property's safe range below |
| `clamp` | boolean | no, default true | Clamp to the output endpoints when true |

The mapping is linear:

```text
output0 + (source - input0) * (output1 - output0) / (input1 - input0)
```

The result is rounded to the nearest integer, halves away from zero. When
`clamp` is true, the source value is limited to the interval between the two
`input` endpoints before interpolation. When `clamp` is false, extrapolation
beyond that interval is permitted, but the final integer is still clamped to
the property's safe range below; that clamp cannot be disabled. A missing,
partial, or non-finite fetched value leaves the static manifest value in
effect for that property, so a theme always has a valid fallback appearance.

| Property | Safe range |
| --- | --- |
| `x`, `y`, `x2`, `y2` | −240 through 479 |
| `width`, `height`, `radius` | 0–240 |
| `cornerRadius` | 0–120, then limited to half the resolved rectangle size |
| `size` | 8–96 |
| `strokeWidth` | 1–32 |
| `scroll.width` | 1–240 |
| `scroll.speed` | 1–240 |

### Color stops

```json
{"bind": {"fill": {"source": "status.level",
  "stops": [{"at": 0, "value": "#35c46a"}, {"at": 60, "value": "#f0b429"}, {"at": 80, "value": "#e5484d"}]}}}
```

| Field | Type | Required | Rule |
| --- | --- | --- | --- |
| `source` | string | yes | A declared data field or, in spec 2, a built-in source |
| `stops` | array | yes | 1–8 entries |
| `stops[].at` | finite number | yes | Strictly increasing |
| `stops[].value` | `#RRGGBB` | yes | Existing color syntax |

The selected color is the last stop whose `at` is less than or equal to the
fetched value; a value below the first stop's `at` uses the first stop's color.
Every finite fetched number therefore has a color, with no separate default
branch. A missing or non-finite fetched value leaves the static manifest color
in effect.

### Frame by value

Frame by value needs firmware v3.9.0 or later. An animation layer
can pick its frame from a value instead of playing in a
loop. Bind its `frame`. This needs `"spec": 2`; a spec 1 theme is refused with
`layers[0].bind.frame: needs "spec": 2`, which is also what keeps the theme off
firmware that does not know the option. The `source` is a declared data field
or a [built-in source](#built-in-sources), like any other binding.

There are two forms. The first is the numeric mapping from above. Its `output`
is a pair of frame numbers, so it must lie between 0 and `frames` - 1:

```json
{"bind": {"frame": {"source": "w.moon", "input": [0, 29], "output": [0, 7]}}}
```

The value is mapped and rounded exactly as in [Numeric mapping](#numeric-mapping),
`clamp` included, and the frame number is always limited to 0 through `frames` - 1.
The output ends can be reversed (`[7, 0]`).

The second form is `stops`, for frames that do not follow the value in a straight
line:

```json
{"bind": {"frame": {"source": "w.moon",
  "stops": [{"at": 0, "frame": 0}, {"at": 4, "frame": 1}, {"at": 11, "frame": 2}, {"at": 18, "frame": 1}, {"at": 24, "frame": 0}]}}}
```

| Field | Type | Required | Rule |
| --- | --- | --- | --- |
| `source` | string | yes | A declared data field or, in spec 2, a built-in source |
| `stops` | array | yes | 1–16 entries (a moon with eight pictures that starts and ends on a new moon needs nine) |
| `stops[].at` | finite number | yes | Strictly increasing |
| `stops[].frame` | integer | yes | 0 through `frames` - 1 |

The frame is the `frame` of the last stop whose `at` is less than or equal to the
value. A value below the first stop uses the first stop's frame. Use either
`stops` or `input` and `output`, not both.

While a frame is bound (without `group`, see [Frame groups that
play](#frame-groups-that-play)), the layer does not play: `fps` and `loop` are
still required in the manifest but are ignored. The layer shows frame 0 as long as
there is no usable value (a field not fetched yet, a value that is not a number,
or a `time.*` source before the clock is set). Put the picture you want for
"unknown" in frame 0. The layer repaints, in its own rectangle only, when the
chosen frame changes; a new value that picks the same frame repaints nothing. Other
animation layers keep playing as usual.

Example, the moon phase. Say a data source gives the phase as a number from 0
(new moon) through 0.5 (full moon) to just below 1, like the `moon_phase` value
of the Open-Meteo forecast. Eight pictures `moon/000.png` to `moon/007.png` show
the phases from new moon, each centred on its phase, so the last range wraps back
to the new moon:

```json
{"data": [{"id": "sky", "url": "http://example.test/moon.json",
           "interval": 3600, "fields": [{"id": "moon", "path": "phase"}]}],
 "layers": [{"id": "moon", "type": "animation", "x": 180, "y": 20, "width": 40, "height": 40,
             "source": "moon", "frames": 8, "fps": 1, "loop": true,
             "bind": {"frame": {"source": "sky.moon", "stops": [
               {"at": 0, "frame": 0}, {"at": 0.0625, "frame": 1}, {"at": 0.1875, "frame": 2}, {"at": 0.3125, "frame": 3},
               {"at": 0.4375, "frame": 4}, {"at": 0.5625, "frame": 5}, {"at": 0.6875, "frame": 6}, {"at": 0.8125, "frame": 7},
               {"at": 0.9375, "frame": 0}]}}}]}
```

A day and night picture works the same way with two frames and a 0 or 1 value:
`{"source": "w.day", "input": [0, 1], "output": [0, 1]}` shows frame 0 at night
and frame 1 by day.

#### Frame groups that play

Often you want the picture to change with a value and still move. A cat that
breathes has several frames, and it has one set of frames for the day and
another for the night. Add `group` to the binding. It is the number of frames
in one group. The value then picks a group, and the group plays on its own,
at the layer's `fps` and `loop`, as an ordinary animation does:

```json
{"id": "cat", "type": "animation", "x": 20, "y": 150, "width": 60, "height": 60,
 "source": "cat", "frames": 6, "fps": 3, "loop": true,
 "bind": {"frame": {"source": "w.day", "input": [0, 1], "output": [0, 1], "group": 3}}}
```

Here `cat/000.png` to `cat/002.png` are the night cat and `cat/003.png` to
`cat/005.png` the day cat. With `w.day` at 0 the layer plays frames 0, 1, 2 and
round again. With `w.day` at 1 it plays 3, 4, 5 and round again.

| Field | Type | Required | Rule |
| --- | --- | --- | --- |
| `group` | integer | no | 1 through `frames`; `frames` must be a multiple of it |

- The groups are numbered from 0, in order: group `g` is the frames
  `g * group` through `g * group + group - 1`
- `output` (or each stop's `frame`) is now a group number, 0 through
  `frames / group` - 1 (in the example, 0 to 1). Mistakes come back as messages
  naming the field, for example `layers[0].bind.frame.group: frames must be a
  multiple of group`
- When the picked group changes, the new group starts from its first frame,
  with a fresh frame clock, instead of carrying on from where the old one was. A
  switch like day to night is a change of scene, and the two groups need not
  have the same pictures at the same places. A new value that picks the same
  group changes nothing: the animation plays on
- With no usable value the layer plays group 0
- `loop: false` plays the group once and stops on its last frame. A change of
  group plays the next one from the start
- The layer repaints, in its own rectangle, on its frame clock like any
  animation, and when the group changes
- `group` needs `"spec": 2` like the rest of the binding. Without `group` the
  binding works as described above, and the layer does not play

### Property matrix

Each property may be bound once; a layer may bind at most eight properties. A
color property may be bound only when that property already exists statically
on the layer: binding `stroke` does not implicitly enable a missing stroke,
and `scroll.width`/`scroll.speed` require a static `scroll` object. `frame` is
only for animations and needs `"spec": 2`. Image and
animation dimensions are not bindable, because runtime asset scaling is
unsupported and their declared size must match packaged assets.

| Layer | Numeric properties | Color properties |
| --- | --- | --- |
| text | `x`, `y`, `size` (not with a `font`), `scroll.width`, `scroll.speed` | `color` |
| rectangle | `x`, `y`, `width`, `height`, `cornerRadius`, `strokeWidth` | `fill`, `stroke` |
| circle | `x`, `y`, `radius`, `strokeWidth` | `fill`, `stroke` |
| line | `x`, `y`, `x2`, `y2`, `strokeWidth` | `stroke` |
| arc (spec 2) | `x`, `y`, `radius`, `sweep`, `strokeWidth` | `stroke` |
| hand (spec 2) | `x`, `y`, `angle`, `strokeWidth` | `stroke` |
| ticks (spec 2) | `x`, `y`, `radius`, `strokeWidth` | `stroke` |
| image | `x`, `y` | none |
| animation | `x`, `y`, `frame` ([spec 2](#frame-by-value)) | none |

An inapplicable property, a duplicate binding target, an unknown binding key,
or a source that is not a declared data field rejects the package, for example
`layers[0].bind.width: binding is not applicable to this layer` or
`layers[0].bind.width.source: expected a declared data field`. Invalid `scroll`
fields are diagnosed the same way, for example `layers[0].scroll.mode: expected
loop or bounce` or `layers[0].scroll.gap: not allowed in bounce mode`.

### Built-in sources

A theme with `"spec": 2` may name a value the firmware already has instead of a
fetched field, and everything above applies to it unchanged: the same numeric
mapping and clamping, the same color stops, the same fallback to the layer's
static value when there is no value. Use them exactly like a data field, for
example a seconds bar that needs no `data` block:

```json
{"id": "sec", "type": "shape", "shape": "rectangle", "x": 20, "y": 200, "width": 1, "height": 6, "fill": "#ff5a47",
 "bind": {"width": {"source": "time.second", "input": [0, 59], "output": [0, 200]}}}
```

| Source | Range | Meaning |
| --- | --- | --- |
| `time.second` | 0–59 | Second of the minute |
| `time.minute` | 0–59 | Minute of the hour |
| `time.hour` | 0–23 | Hour, 24-hour clock |
| `time.hour12` | 0–11 | Hour, 12-hour clock (midnight and noon are 0) |
| `time.secondOfDay` | 0–86399 | Seconds since midnight |
| `time.day` | 1–31 | Day of the month |
| `time.month` | 1–12 | Month, January is 1 |
| `time.weekday` | 0–6 | Day of the week, Sunday is 0 |
| `time.moon` | 0–29 | Age of the moon in whole days: 0 is the new moon, 14–15 the full moon |

`time.moon` needs no network. It counts the time since a reference new moon,
2000-01-06 18:14 UTC, modulo the mean synodic month of 29.530588 days (29 d 12 h
44 min 3 s), and drops the fraction. The result is 0 to 29, and it steps up by
one every 24 hours, then falls from 29 to 0 at the next new moon. Because it
uses the mean month, the real moon is up to about 0.75 days early or 0.4 days
late: checked against the US Naval Observatory's times for 150 new and full
moons from 2020 to 2030, a true new moon reads 28, 29 or 0 and a true full moon
reads 14 or 15. Use `input: [0, 29]` and treat 28 to 1 as new and 13 to 16 as
full if a theme needs a safe margin. The value is computed from the clock in
the configured timezone as if it were UTC, which adds up to the offset
(at most about half a day) to that error. Before the clock is set there is no
value.

`time.*` follows the same clock as `{HH}` and the other date and time text
variables, in the configured timezone. Until the clock has been set (no NTP
yet) there is no value, so the layer keeps its static value. A layer bound to a
`time.*` source repaints only when the bound property changes: a
`time.second` bar repaints its own rectangle once a second, a `time.minute`
bar once a minute, and neither makes the rest of the canvas redraw.

`device.*` sources are optional values a firmware supplies from something the
theme engine itself does not know about. The names are fixed:
`device.focusToday`, `device.focusGoal`, `device.streak`, `device.humidity`,
`device.temperature` and `device.wifi`. A firmware that does not supply one leaves the layer on
its static value, exactly like a fetched field that is missing, so one theme
can run on firmwares with and without it. SmallTV Pomodoro supplies the first five.
This firmware has no sensor and no focus timer, so it supplies only
`device.wifi`; the engine takes them from the firmware through `Engine::setDeviceValues()`
and they are always strings holding a number, like fetched fields. A `device.*`
value is never read from a theme's `data` block, and a fetched field cannot
shadow one.

`device.wifi` is `1` while the device is connected to the Wi-Fi and `0` while it
is not. It follows the link at once, where `<source>.age` below only shows that
fetches stopped succeeding. A firmware that does not know the name refuses a
theme that uses it. This binding shows a layer at `y` 78 only while the Wi-Fi is
down:

```json
{"y": -40, "bind": {"y": {"source": "device.wifi", "input": [0, 1], "output": [78, -40]}}}
```

In a `"spec": 1` theme these names are refused when the package is checked, with
`layers[0].bind.width.source: time.* and device.* sources need "spec": 2`. Spec 1
keeps its rule that `source` must be a declared data field. In spec 2, `time`
and `device` can no longer be used as the `id` of a `data` source, since
`time.second` would then be ambiguous. A name that starts with `time.` or
`device.` but is not in the tables is rejected with `unknown time.* or device.* name`.

#### Data age: `<source>.age`

Data age needs firmware v3.6.0 or later. In a `"spec": 2` theme every `data` source also has an `age` field that the
theme does not declare: `w.age` for a source with the ID `w`. It is the time
since the source's last successful fetch, in whole minutes (0 up to 71582, about
49.7 days, where it stops). Use it like any fetched field, in a binding or in
text (`{w.age}`), for example to mark data that has gone stale.

- Before the first successful fetch the age is unknown: there is no value. A
  binding keeps its static value and text shows `--`, exactly like a fetched
  field that is missing.
- A successful fetch sets the age to 0. A failed one (no connection, an HTTP
  status other than 200, a reply that is cut off, too large or not JSON) changes
  nothing, so the age keeps growing from the last success. A reply that is valid
  JSON but lacks a declared field is still a success; that field shows `--`.
- The age is the time since the fetch ended, not the age of the data at the
  server. It counts the device's run time, not the clock, so it works before
  the clock is set, and a change of the time or timezone does not move it.
- It is a whole number that goes up once a minute, so a layer bound to it
  repaints at most once a minute. After a restart it is unknown again.
- A source that declares a field of its own called `age` keeps that field; no
  built-in age is added to that source.
- In a `"spec": 1` theme `w.age` is refused like any name that is not a declared
  field.

### Showing and hiding layers (spec 2)

`show` is an optional list on any layer, in a theme with `"spec": 2`. It needs
firmware v3.7.0 or later: firmware up to v3.6.0 does not know the key and
refuses the layer as an unknown field. A spec 1 theme that uses `show` is
refused with `layers[N].show: needs "spec": 2`, and a spec 1 theme installs
exactly as before. The layer is drawn only while every rule in the list holds:

```json
{"show": [{"source": "w.code", "in": [[51, 67], [80, 82]]},
          {"source": "w.age", "in": [[null, 30]], "missing": true}]}
```

| Field | Type | Required | Rule |
| --- | --- | --- | --- |
| `source` | string | yes | A declared data field, `<source>.age` (see [Data age](#data-age-sourceage)), or a `time.*` source: `time.second`, `time.minute`, `time.hour`, `time.hour12`, `time.secondOfDay`, `time.day`, `time.month`, `time.weekday` or `time.moon`. `device.*` is not offered |
| `every` | integer | no | 2–3600, `time.*` sources only: the value is taken modulo this number before the ranges are checked |
| `in` | array | yes | 1–4 ranges `[low, high]`, ends included; `null` is an open end (not both); other ends must be numbers from −3.4e38 to 3.4e38 |
| `missing` | boolean | no, default false | Whether the rule holds while the value is missing or not a number (for a `time.*` source: while the clock is not set) |

A layer takes 1 to 4 rules, and a theme at most 36 rules in all (the most that load inside the memory budget; a rule costs
40 bytes of RAM; a firmware build can raise the limit with
`-DTHEME_MAX_SHOW_RULES=<n>`). A rule holds
when the fetched number lies in any of its ranges. The `device.*` sources are
refused for now (`expected a declared data field or a time.* source`); the
second rule above, on `w.age`, is the way to hide a layer whose data has gone
stale. Bounds are kept as 32-bit floats, and the value is compared with them
at that precision, so a bound with more digits than a float holds is rounded.
A hidden layer is not drawn, and showing
or hiding it repaints only its own area; its bindings and animation keep
running. Before the first fetch every value is missing, so `"missing": true`
picks the layers a theme shows until its data arrives.

A rule on a `time.*` source follows the clock: the layer is checked again as the
time moves, and repainted only in the moment it appears or disappears. With
`every`, the rule repeats. Two layers that take turns every 5 seconds, the
first for seconds 0 to 4 of every 10 and the second for seconds 5 to 9:

```json
{"id": "hilo",  "type": "text", "x": 160, "y": 100, "value": "{w.hi}/{w.lo}", "size": 16, "color": "#ffffff",
 "show": [{"source": "time.second", "every": 10, "in": [[0, 4]]}]},
{"id": "rain",  "type": "text", "x": 160, "y": 100, "value": "{w.rain}", "size": 16, "color": "#ffffff",
 "show": [{"source": "time.second", "every": 10, "in": [[5, 9]]}]}
```

The values are those of the table of time sources above.
`time.hour12` runs from 0 to 11 (midnight and noon are 0), unlike the `{hh}`
token, which shows 01 to 12. With `every: N` the values are 0 to N-1. A range
that lies wholly outside the values (`[[12, 12]]` on `time.hour12`, `[[7, 7]]`
on `time.weekday`, `[[10, 20]]` with `every: 10`) never matches and loads
without a message from the firmware; the theme skill's `stheme.py` prints a
warning for it and goes on.

`every` is refused on a data field, because
a fetched number can be negative or fractional, where a remainder is not
well defined. Without a clock (before it is set) the rule holds only with
`"missing": true`.

## Example: a dynamic dashboard

`examples/themes/live-status` builds `examples/themes/live-status.stheme` from a
theme declaring one data source (`status`, with `label`, `level`, and `state`
fields) and every capability above:

* `headline`: a `loop`-scrolling `{status.label}` text viewport
* `headline-bounce`: a second, `bounce`-scrolling label, so both scroll modes
  can be copied side by side
* `level-track` and `level-bar`: a rounded track and a bar whose `width` maps
  a fetched level of 0 to 100 onto 0 to 200 px, with `fill` picked from
  green/amber/red color stops at the same thresholds
* `level-caption`: status text whose `color` is bound to the same numeric
  `status.level` field through color stops instead of a numeric mapping

Every layer also has valid static fallback geometry and colors, so the theme draws a
correct first frame before any fetch completes. Rebuild and
preview it with the `--data` workflow documented above.

## Limits and storage

| Item | Limit |
| --- | --- |
| Manifest | 16 KiB, nesting depth 8 |
| Layers | 40 on release images (3.16.0 and before: 32). A build can set another limit, 1 to 255, with `-DTHEME_MAX_LAYERS=<n>`, see below |
| IDs | 1–48 ASCII letters, digits, `_`, `-` |
| Theme name / author / version | 96 / 96 / 32 bytes |
| Text template | 1–128 printable ASCII bytes |
| Localized text | Up to 7 languages, 1–128 printable ASCII bytes each, `en` required; 1,024 bytes of non-English text per theme; spec 2 only |
| Data path list index | Spec 2 only; 0 to 23, no leading zero |
| Coordinates | −240 through 479, clipped to the canvas |
| Rectangle/image/frame dimensions | 1–240 pixels |
| Circle radius | 1–240 pixels |
| Arc / ticks radius | 1–240 pixels |
| Arc start, sweep; hand angle | −360 to 360 degrees |
| Hand length / tail; tick length | 1–240 / 0–240 / 1–240 pixels |
| Tick count | 1–60 |
| Animation | 1–240 frames, 1–15 FPS, pause 0–60,000 ms |
| Binding stops | 1–8 for a color binding; 1–16 for a frame binding (spec 2) |
| Fonts (spec 2) | 4 per theme; names 1–32 ID characters; printable ASCII and up to 128 extra BMP glyphs per font; line height 6–96 pixels; advance 1–120 pixels; 65,535 bytes of glyph bitmaps |
| `show` (spec 2) | 1–4 rules per layer, at most 36 rules in a theme; 1–4 ranges per rule; `every` 2–3600 |
| Container | 256 entries, at most 3 MiB |
| Installed packages | 16, within available storage |

<span id="a-higher-layer-limit-build-flag"></span>

### The layer limit (build flag)

Release images allow 40 layers. A package with more layers does not load on
them: the install is refused with `layers: expected an array of at most 40
layers`. A firmware you build yourself can set another limit with
`-DTHEME_MAX_LAYERS=<n>`, a higher or a lower one (1 to 255, default 40; without
the flag the image is the same as the one with `=40`). Write `<n>` as a plain
decimal number: a leading zero or `0x` is refused by the build (see [Build options for forks](/smalltv-mod/reference/building/#build-options-for-forks)).
The error text names the limit of the build.

Each layer costs RAM (its record in the theme and its state in the engine) and 2
bytes of stack in `render()`. Measured on the 32-bit host build (the memory test,
`tests/theme/test_memory.cpp`), with plain rectangle layers: each layer past the
first adds 80 bytes to the loaded theme, 112 bytes to the load peak and 48 bytes
to what the engine holds while the theme runs. A theme of 40 such layers loads
with a peak of 6,832 bytes and holds 3,584 bytes once loaded, against 5,696 and
2,928 bytes at 32 layers. For text layers of 12 characters (the package
`python3 tools/make_oom_theme.py out.stheme 40 12` writes), the theme, the
package's entry index and the engine together hold 6,480 bytes while it runs at
40 layers and 5,184 bytes at 32 (`out.stheme 32 12`), and the load peak is 6,672
bytes against 5,536. The 5,120-byte load budget and the 3,840-byte running
budget that the bundled themes are held to do not apply to a theme with this
many layers, so check the free heap on your device before relying on a theme
that uses all of them. No single block the theme makes is above 1,024 bytes: the
picture slots of 40 picture layers are one block of 808 bytes.

The 2 bytes of stack per layer are in `render()` for every theme, also one of
three layers, because the array is sized by the limit when the firmware is
built: `render()`'s frame is 16 bytes larger at 40 than at 32 (864 to 880 bytes
on the ESP8266 build), and the deepest chain that draws a theme is 1,328 bytes
instead of 1,312. Static RAM is the same to the byte on all nine images. In
flash, the standard ESP8266 image does not change; `smalltv_noupdate` is 16
bytes larger, the two ESP32-C2 images are 18 bytes smaller, and the other five
images do not change.

A theme that does not fit is refused by the memory check before the engine
builds it, as before: a package of 40 text layers of 128 characters, each text
ending with a token such as `{SS}`, is refused (it leaves 520 to 2,020 bytes
against the reserve of 5,120 bytes, at the low and the high end of the model).
The same package with no token in any text holds each text in its exact length
and leaves 5,000 to 6,500 bytes: it is refused at the low end of the model and
let through at the high end. A package of 40 text layers of 65 characters with
no token is let through (it leaves 10,120 to 11,620 bytes).

The packer, the native tools and the skill check against the same number. Tell
them the limit of the firmware the package is for with the environment variable
`SMALLTV_THEME_MAX_LAYERS` (default 40, a plain decimal number from 1 to 255, so
`040` is refused; anything else is an error):

```
SMALLTV_THEME_MAX_LAYERS=32 python3 tools/theme_pack.py my-theme my-theme.stheme
```

A package of 33 to 40 layers does not load on an older release (3.16.0 and
before allow 32 layers), and a package packed for a limit above the image's
still does not load on it if it has more layers than that limit.

The tools know the layer limit only through that variable. The show-rule limit
(36, or a build's `-DTHEME_MAX_SHOW_RULES=<n>`) has no variable: the tools check
the default of 36 only.

Packages live under `/themes/<id>.stheme`. Upload uses `/themes/.upload`; every
entry, manifest, and referenced animation frame is checked before a rename makes
the package visible. Failed or interrupted uploads leave existing themes and
selection intact. Boot removes an abandoned staging file. Installation reserves
space for settings and filesystem metadata. Settings saves use a temporary file,
check the complete byte count, then rename over the old config. Reading,
saving and importing settings free the running theme first when the heap is
short, and a save that still runs out of memory fails with "not enough
memory" and keeps the old settings.

Installing, selecting and removing a theme, and listing a package that has no
line in the theme index yet, each check a package by loading it. When the free heap is short of what that needs (on the ESP8266,
not on the ESP32 boards), the running theme is released first and loaded
again afterwards, so only one theme is in RAM at a time. It then redraws once
and its animations restart; its fetched values stay, and no data source is
fetched before its interval is up. The manifest is read straight from the package and parsed one
layer at a time, and no list in the engine needs one large block of memory;
on the ESP8266 that is what makes this fit beside the web server.

**A theme that leaves too little memory is refused (ESP8266 only).** Under the
shared Wi-Fi reserve (`WifiReserveFreeHeap` in `WifiReserve.h`, with the numbers
it comes from, and the parser's own block limit `ThemeMode::ParseLargestBlock`)
the Wi-Fi code of the SDK can run out of memory and crash the device. The
measurement behind the reserve showed that the free heap separates clean runs
from crashes and that the largest block does not; the block limit is the one
the parser needs anyway, and it also catches heap that is free but split into
small pieces. Two checks keep a theme above it:

1. *Before the engine builds the theme.* The package is parsed, so the firmware
   knows how many bytes the engine is about to add: a state for every layer, and
   one string for every text longer than 15 characters (`ThemeFootprint.h`; a
   text with no `{` holds its length and one byte, and the string of a text with
   a token grows in steps of 15, 30, 60, 120 characters, and the estimate takes
   the step, and the longest a `{WEEKDAY}` or `{MONTH}` can be). If the free
   heap minus that is under the reserve (5,120 B), or the largest block is
   under the parser's limit (1,536 B), the theme is refused at once, before
   the heap goes down. The estimate is held to the engine's own numbers by a
   host test. It does not count fetched values, so on a reload (which keeps
   the values it fetched before) the second check is what covers them.
2. *After the first frame*, for 8 seconds, and again once when the first
   fetched values change the texts: the same two limits on the real heap. It
   catches what the estimate cannot know, such as a fetched value that makes a
   text longer. The 8 seconds are the time the theme is on screen: if a
   carousel page change frees the theme before they are over (a dwell of 5 s,
   say), the time so far is kept and the next visit goes on from there.

A refused theme is dropped, and the settings no longer name it (no later boot
tries it again). `/api/status` carries `themeError` ("not enough memory to run
this theme"), which the Status tab shows as a "Theme" line. The device does not
restart. What the screen shows depends on how the theme was chosen:

- After a select in the web UI, the screen goes back to the mode it had before
  the select (and to the theme that was set before, if there was one).
- At boot, or when nothing is remembered (the settings were changed another way
  since the select), the mode stays, the theme ID is cleared and the screen
  shows the reason.
- In the carousel the theme's tick is removed.

The settings are put right at the top of the next loop, not inside the theme's
frame. Choosing any theme clears the message, and so does installing or
removing the refused theme; installing or removing another theme does not.

A theme that has passed the checks since the boot is a different case. A
settings save, a web request, an install or a carousel page change can free
it, and it is loaded again at the next frame. If the heap of that moment is too
short, the cause is that moment and not the theme: the screen shows "Waiting
for free memory", the settings stay as they are, and the load is tried again
every 5 seconds until it fits. The message is drawn once when it comes up, and
again only after something else was drawn over it (the theme itself, for
instance), not at every retry. The same holds when a reload is short of heap
after its first frame. Installing or removing another theme does not make its
next load count as a first one.

A theme that the settings already held at boot (it passed and was saved in an
earlier boot) is treated in between:

- If it is refused by the check before the build, the settings are put right as
  for any first load. That check is deterministic for the package against the
  heap of that boot, so a theme that never fits is taken out of the settings at
  the first boot.
- If it is refused by the watch after the load, or by the check after the first
  fetched values, it waits like a reload: the settings stay as they are, and it
  is tried again every 5 seconds. A dip of the heap in the first seconds (a
  request, a fetch) does not take a working theme out of the settings. Its
  retry counts as a reload. It waits at most 6 times in a row (about 30
  seconds of retries): the seventh refusal is a refusal like the first one: the
  settings no longer name the theme, and the screen shows the reason. So a theme
  that the check before the build lets through, and that only the watch
  refuses, does not load and drop itself every 5 seconds until the next boot.
  A theme that has run through its watch once in this boot waits without a
  limit, as any reload does.

A first load in the same boot (a select or an install, as opposed to a reload
after the theme was freed) keeps the rule above. Its second check, after the
first fetched values change the texts, is a refusal like the first one: it
takes the theme out of the settings, also when the pick had already been saved,
and the previous mode comes back after a select.

`tools/make_oom_theme.py` writes test packages of any size, with an optional
data source. Its default, 32 layers of 65 characters, is the size that crashed
a plain 3.8.0 device (issue #132). Since #139 and #141 gave the heap about
8.9 KB back, that package leaves about 8 KB and is let through. 32 layers of
128 characters was the package that the first check refused (the numbers are in
the pull request of this check); a text with no token is built in its exact
length now, so that package is let through, and so is 40 layers of 128
characters at the high end of the model. What the first check still refuses is
40 layers of 128 characters with a token at the end of each text.

**Choosing a theme is saved after it has loaded.** `POST /api/themes/select`
changes the live selection at once (the screen, `/api/themes` and
`/api/config` show it) but does not write the setting. It is written when the
theme has loaded and passed the memory check (a few seconds on the ESP8266, the
first drawn frame on the other boards). A theme that crashes the device while it
loads therefore does not come back at the next boot. Two things follow: a
restart in those first seconds brings back the old theme, and a settings save
made in them (for another setting) saves the new theme with it. The save runs
at the top of the next loop, not inside the theme's frame. If it fails, the
theme goes on running and the Status tab says that the setting was not saved
(the old setting comes back at the next restart).

The engine holds a bounded entry index and layer state in RAM. Compositing uses
row buffers, not a 115,200-byte framebuffer. Static scenes produce no display
writes after the first draw. Clock text is compared when wall time changes;
animations invalidate only when their visible frame changes. Scrolling text
schedules a write only when its visible integer pixel offset changes, and
bindings are recomputed and repainted only when their fetched values change. Dirty areas are recomposited through all intersecting layers, restoring
old glyphs, transparent sprite pixels, and foreground layers correctly, and a
scrolling layer's glyphs stay clipped to its own viewport even under a wider
dirty region from another layer.

10 to 15 FPS and clock updates under 100 ms are hardware performance targets.
The automated tests exercise composition and scheduling; they do not measure
LittleFS/SPI latency on an actual SmallTV Pro.

## Device package format

`.stheme` V1 is a small uncompressed binary container. It is not a ZIP file. All
integers are unsigned little endian. No extracted paths become filesystem paths.

| Container field | Encoding |
| --- | --- |
| Magic | Four ASCII bytes `STH1` |
| Entry count | `uint16`, 1–256 |
| Reserved | `uint16`, zero |
| Each entry | `uint16` path byte count, `uint32` payload byte count, path bytes, payload |

Paths are relative ASCII letters/digits plus `/`, `.`, `_`, `-`, at most 120 bytes.
Empty components, `.` and `..`, absolute paths, backslashes, and duplicates are
rejected. There must be one `theme.json`. Other entries must be `.sti` images,
or in a spec 2 theme `fonts/<name>.stf` fonts.
No padding, trailing bytes, executable entries, or external asset references are
accepted. JSON data-source URLs remain allowed through the manifest's `data` block.

The asset resolver appends `.sti` to an image's logical `source`, or resolves
`<animation source>/<zero-padded three-digit frame>.png.sti`. For example,
`images/background.png` maps to `images/background.png.sti` inside the package.

| STI field | Encoding |
| --- | --- |
| Magic | Four ASCII bytes `STI1` |
| Width, height | Two `uint16`, each 1–240 |
| Alpha flag | `uint8`: 0 for opaque, 1 for alpha |
| Reserved | Three zero bytes |
| Pixels | Row-major RGB565 `uint16`, followed by alpha `uint8` if flag=1 |

Alpha 0 is transparent, 255 opaque. Intermediate values blend RGB565 channels
with rounding. Opaque files use two bytes/pixel, transparent files three. The
payload length must match the dimensions exactly.

A theme with `"spec": 2` may also contain STI2 images, which store each row as
runs. The packer writes whichever is smallest per image: STI1, STI2 with
RGB565 colours, or STI2 with a palette of up to 16 colours. A spec 1 package
with an STI2 image is rejected, with the image named.

| STI2 field | Encoding |
| --- | --- |
| Magic | Four ASCII bytes `STI2` |
| Width, height | Two `uint16`, each 1–240 |
| Alpha flag | `uint8`: 0 for opaque, 1 for alpha |
| Palette size `P` | `uint8`: 0 for RGB565 colours, 1–16 for a palette |
| Reserved | Two zero bytes |
| Palette | `P` colours: RGB565 `uint16`, followed by alpha `uint8` if flag=1 |
| Row table | One `uint32` per row: where the row starts, counted from the end of the table |
| Rows | Each row as runs |

Offsets never go backwards; rows with equal offsets share their data. A row
ends at the next larger offset, or at the end of the image. A run starts with
one byte: its kind in the top two bits, its length minus one (1 to 64 pixels) in
the low six:

| Kind | Run |
| --- | --- |
| `00` | Transparent pixels, no payload; only in an image with alpha |
| `01` | One colour repeated: RGB565 (+ alpha), or with a palette one index byte |
| `10` | That many colours: RGB565 (+ alpha) each, or with a palette two 4-bit indices per byte, high nibble first; the unused low nibble of an odd run is 0 |
| `11` | Reserved; the image is rejected |

The device checks every row when the package is installed or loaded: the runs
of a row must cover its width exactly without reading past the row's end, and
every index must be below `P`. The shared test files in `tests/theme/sti/`
show every form with the pixels it must decode to.

A spec 2 theme may contain STF fonts, `fonts/<name>.stf`, which a text layer
names with `font`. STF1 holds one 8-byte record for every code point from
the first to the last it covers, so a glyph is found without a search, then
the glyph bitmaps:

| STF field | Encoding |
| --- | --- |
| Magic | Four ASCII bytes `STF1` |
| Line height | `uint8`, 6–96 pixels: the height of a text layer in this font |
| Baseline | `uint8`, 1 to the line height: the rows above the baseline. Checked, not yet used to draw |
| First code point | `uint8`, 32–126 |
| Glyph count | `uint8`, 1–95; the last code point is at most 126 |
| Fallback | `uint8`: a code point with a glyph, drawn for any byte without one |
| Reserved | Three zero bytes |
| Glyph records | One per code point: see below |
| Bitmaps | Each glyph's bitmap, in record order |

STF2 keeps the 12-byte header with magic `STF2`, first code point 32,
count 95 and an ASCII fallback with a glyph. Byte 9 holds the number
of extra glyphs N (1–128). Bytes 10 and 11 are zero. The 95 ASCII records
start at byte 12. At byte 772 there are N pairs, each a little-endian
`uint16` code point followed by an 8-byte glyph record with a nonzero advance.
Keys increase strictly from within U+0080–U+FFFF, excluding U+D800–U+DFFF.
All offsets refer to one shared bitmap area starting at byte `772 + 10 × N`.
The same 65,535-byte limit covers all bitmaps together.

| Glyph record field | Encoding |
| --- | --- |
| Bitmap offset | `uint16`, from the start of the bitmaps |
| Advance | `uint8`, 1–120 pixels to the next glyph; 0 when the font has no glyph for this code point |
| Left, top | Two `uint8`: where the ink starts, in the glyph's advance and in the line |
| Width, height | Two `uint8`: the ink's size; left + width ≤ advance, top + height ≤ line height |
| Reserved | One zero byte |

A code point without a glyph has all eight bytes zero. A glyph without ink
(a space) has an advance and zero offset, position and size. A bitmap is
4-bit coverage, 0 for none and 15 for full, two pixels per byte with the left
one in the high nibble; each row starts on a whole byte, and an odd width
leaves the low nibble of the row's last byte 0. The bitmaps follow each other
with nothing in between or after, so each offset is the sum of the bitmaps
before it, at most 65,535 bytes in all.

The device checks every record and every bitmap row when the package is
installed or loaded, so drawing can trust them. Coverage blends the layer's
colour over the pixels below it: `c × 17` is the alpha of the RGB565 blend
used for images. Compared with 2-bit coverage, 4 bits make the bitmaps about
1.8 times larger (Bebas Neue at 72 pixels per em, digits and `:`: 6,760
against 3,607 bytes) but give 16 levels of antialiasing instead of 4.

## HTTP API

All routes use the device's existing optional digest authentication, including
upload callbacks. Responses are JSON; failures contain `error`.

| Method and route | Request / result |
| --- | --- |
| `GET /api/themes` | All installed packages with `valid`, `error`, filename-derived `id`, metadata, bytes; selected ID, free bytes, renderer error |
| `POST /api/themes/install` | One multipart file; returns `201` and `{ "id": "..." }` |
| `POST /api/themes/select` | JSON `{ "id": "..." }`; validates, saves, activates, starts NTP |
| `POST /api/themes/delete` | JSON `{ "id": "..." }`; rejects deletion of a valid active theme; permits removal of a corrupt selected package |
| `POST /api/themes/location` | JSON `{ "id": "...", "allow": true, "hosts": "..." }` (the hosts the list showed; `409` if the package has other ones now) or `{ "id": "...", "allow": false }`; the user's switch for a theme that sends the device location (see [the device location](#the-device-location-in-a-url-spec-2)); `GET /api/themes` shows it as `locationHosts` and `locationConsent` |

Invalid uploads return 400; duplicate IDs and valid active-theme deletion return 409; missing
themes return 404. `POST /api/themes/select` answers a package that fails to load
with 400 and the loader's own text (as an install does), a package whose ID is not
its file name with 400 and "the package's ID does not match its file name", and a
check that ran out of memory with 503 and "Not enough memory to load this theme now;
nothing was changed. Try again, or restart the device first." In all three the
selection and the saved settings stay as they were. The check is the same one an
install and the theme list make (`Package::validate()`): it gives the verdict and
the error text of the load that runs the theme, but reads the package one layer at
a time, so its peak stays at 2 to 4 KB in the test series (on the host model) where
the load of 32 layers of 65 characters needs 8 KB and the load of 40 layers of 128
characters 12 KB. A select can therefore answer 200 for a package that the load then
cannot run for lack of memory. The loop waits for heap ("Waiting for free memory") when a load cannot
start, and refuses a theme the engine would leave too little heap for ("not enough
memory to run this theme", in `GET /api/themes` and `GET /api/status`): the
previous selection comes back and is saved. The normal settings JSON also exposes `mode: "theme"` and
`themeId`. Prefer the selection endpoint because it validates the installed file
before saving. An unavailable selected package displays an error while the web UI
remains available for recovery.

## Development checks

After resolving PlatformIO's dependencies:

```bash
sh tests/theme/run.sh
python3 -m unittest discover -s tests/theme -p 'test_*.py'
node tests/theme/test_webui.js
pio run -e smalltv -e smalltv_c2 -e smalltv_esp32 -e smalltv_esp32_wg -e smalltv_esp32_8mb -e smalltv_lean
```

The native suite uses the same C++ parser, scheduler, package reader, and compositor
as the firmware. It also loads the example package, renders its frames over five
minutes of simulated time, and writes `/tmp/smalltv-theme-preview.ppm`.

An optional real-browser check exercises offline playback, pause, seek and replay
in the checked-in example. It needs Node 22+ and Chrome/Chromium:

```bash
node tests/theme/test_preview_browser.mjs
# Set CHROME=/path/to/chromium when the browser is not named google-chrome.
```
