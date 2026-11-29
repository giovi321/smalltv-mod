---
title: Plane radar
description: A radar scope of nearby aircraft, centred on your location, from the free adsb.lol or adsb.fi feeds or a LAN webhook.
---

Switch **Display → Mode** to **Radar** and set it up in the **Radar** tab. The screen becomes a radar scope centred on where you are: range rings, a home marker in the middle, nearby aircraft as red heading triangles with a speed vector and a callsign or altitude label, traffic outside the ring as dots on the rim, and any airports you add as small markers.

## Set your location

By default the radar is centred on the **device location**, the one you set in the Display tab's **Clock & night mode** card (see [Sunrise and sunset brightness](/smalltv-mod/features/sun/)). In the Radar tab this is the **Use the device location** box, and it is on. While it is on, the radar's own Latitude and Longitude fields are greyed out, because they are not used. If the device location is still 0/0 (not set), the screen asks you to set a location.

To centre the radar somewhere else, for example on an airport, untick **Use the device location**. The fields become editable. Enter the latitude and longitude in decimal degrees (four decimals are kept). Tick the box again to go back to the device location. The radar's own coordinates stay saved while the box is on, so unticking it brings them back.

Also choose a range ring (5, 10, 15, 20, 25, or 50), and whether to measure in km or miles. Then pick a data source, below.

A radar set up on an older firmware, with its own coordinates, keeps them: the box starts unticked for it.

## Display options

The Radar tab's **What to show** card tunes what appears. Alongside the two settings below it carries independent toggles for the callsign and altitude labels, the speed vectors, and the rim dots for traffic beyond the outer ring.

- **Marker and label size** (Small, Medium, Large) scales the triangles, markers, and text together. Medium is the default. Large reads from across the room; Small keeps a busy sky uncluttered.
- **Radar colors** provide four independent controls: aircraft markers, rings and crosshairs, radar text (callsigns, altitudes, north indicator, distance, and aircraft count), and airport names and diamonds. The controls wrap to fit narrow screens. Defaults match the original palette. Reset fills the controls; Save settings applies them. Other screens keep their existing colors.
- **Hide aircraft below (ft)** drops ground and low traffic. Set it to `500` and planes taxiing at the airport disappear; `0` shows everything.
- Callsigns are placed nearest first, and any label that would overlap one already on screen is skipped, so a crowded scope stays legible. The triangle still shows even when its label was dropped.

## Data sources

Three choices, set in the Radar tab. Two fetch a free open-data feed straight from the device; the third goes through a proxy on your own network.

### adsb.lol, the default on the ESP8266

The device fetches the free [adsb.lol](https://adsb.lol) API directly over HTTPS, one request per refresh:

```
GET https://api.adsb.lol/v2/lat/<lat>/lon/<lon>/dist/<nm>
```

No API key. On the ESP8266 this feed does not work since November 2026; see [Which direct feed to pick](#which-direct-feed-to-pick). The request goes out as HTTP/1.1, because adsb.lol answers HTTP/1.0 with `426 Upgrade Required`. The device parses the feed and keeps the closest 24 aircraft. The endpoint is rate-limited to about one request a second, so keep the refresh interval sensible. The default is 10 seconds.

### adsb.fi, the default on the ESP32

Same shape, same fields, a different host:

```
GET https://opendata.adsb.fi/api/v3/lat/<lat>/lon/<lon>/dist/<nm>
```

### Which direct feed to pick

On the ESP8266, HTTPS is tight on RAM, and the deciding factor is the TLS record size the server uses. The device probes the server's Maximum Fragment Length support so its buffer can stay at 512 bytes; without MFLN it has to fall back to 4 KB, and if the server then sends a record larger than that, the read fails part-way through and the scope stays empty.

adsb.fi moved behind Cloudflare in August 2026 and stopped negotiating MFLN. Since November 2026 adsb.lol does not negotiate it either (checked with `openssl s_client -maxfraglen 512` on 2026-11-23, [#140](https://github.com/giovi321/smalltv-mod/issues/140)). Both send records of up to 16 KB, which do not fit the 4 KB buffer, so **neither direct feed works on the ESP8266 today**. Use a [relay](/smalltv-mod/features/radar-relay/) instead: it does the TLS handshake and the device fetches over plain HTTP. Ready-made setups cover n8n, Home Assistant, nginx, Apache and a Cloudflare Worker.

When the probe finds no MFLN, the Radar line in the Status tab reads `server needs 16 KB TLS records` and the device sends no poll to that feed. It probes the feed again after an hour and after every settings save, so the direct feed comes back on its own if the server turns MFLN on again.

The ESP32 boards use mbedTLS with dynamically sized buffers and are unaffected, so either feed works there.

### When the scope stays empty on an ESP8266

Start at the **Radar** line in the Status tab. Since 2.12.1 it reports what the last poll actually did: `ok` with an aircraft count, `skipped, low heap`, `connect failed`, `http error` with the code, `parse failed`, `no aircraft in feed`, `all filtered out` when no aircraft had usable coordinates and passed the minimum-altitude filter, or `server needs 16 KB TLS records`. The same detail is in `/api/status` under `radar`.

These stages have known causes on the ESP8266:

- `server needs 16 KB TLS records`: the direct feed does not negotiate MFLN (see [Which direct feed to pick](#which-direct-feed-to-pick)). Set up a [relay](/smalltv-mod/features/radar-relay/) and switch the source to the webhook. Firmware before this stage existed shows `connect failed` with `http` -4 on every poll for the same cause.

- `skipped, low heap`: the radar refuses to start a TLS handshake unless a 16,000-byte contiguous block is free (shown in the Status tab next to Free heap). If you do not use Home Assistant screens, leave the broker host blank in the Home Assistant tab and restart (v3.5.0 or later), which gives back about 6.5 KB. Otherwise install `smalltv-mod-firmware-lean.bin`, which compiles out Home Assistant screens, the usage meter and theme clocks, or use the webhook below, which is plain HTTP and skips the check. See [Which release file to download](/smalltv-mod/reference/release-assets/). A LAN URL using plain HTTP skips this TLS check.
- `no aircraft in feed` on every poll while flightradar shows a full sky: older firmware could misparse chunked responses as empty. Radar requests now use HTTP/1.1 and decode chunked bodies before parsing JSON.
- `http error` with code `426` on every poll with adsb.lol: firmware before v3.5.1 sent adsb.lol an HTTP/1.0 request, which adsb.lol now refuses. Update to v3.5.1 or later, or switch the source to the webhook.

- `parse failed, JSON NoMemory`: the bounded parser could not obtain the memory it needed, or an individual retained value was too large.
- `connect failed`: a negative HTTPClient result can include connection refusal, connection loss or an idle-read timeout, not just failure to open a socket.
- `encoding error`: the server sent a transfer encoding the HTTP client does not support.
- `poll timed out`: the response used the configured HTTP timeout budget, even if bytes were still arriving.

### Custom webhook, a LAN proxy

Point a small proxy at either feed and return its JSON over plain HTTP. [Plane radar relay](/smalltv-mod/features/radar-relay/) has ready-made setups for n8n, Home Assistant, nginx, Apache and a Cloudflare Worker. Set the source to **Custom webhook**, give it the URL, and the device calls:

```
GET <webhookUrl>?lat=<lat>&lon=<lon>&dist=<km>
```

It accepts the public feeds' `{"ac":[ ... ]}` shape or a local receiver's `{"aircraft":[ ... ]}` shape, with these fields per aircraft: `lat`, `lon`, `track`, `gs`, `flight`, `hex`, `alt_baro`. The proxy does the filtering and the TLS handshake, which is the most reliable setup on the ESP8266.

### Local readsb / dump1090 receiver

The Custom webhook source can read a receiver's `aircraft.json` directly over plain HTTP on your LAN, without a proxy or external API. Typical paths are `http://<receiver>/tar1090/data/aircraft.json` for tar1090 and `http://<receiver>/skyaware/data/aircraft.json` for dump1090-fa / SkyAware; the port and path depend on the receiver's web-server configuration.

The radar reads the receiver's local aircraft list and keeps the nearest 24 aircraft. The appended lat/lon/dist query parameters do not filter the receiver's static JSON file.

## Parsing and failure handling

The radar keeps the nearest 24 aircraft from either feed format. If a poll fails, the previous aircraft remain visible and the Status tab reports the error.
