---
title: Install a notification animation
description: Add a pixel or ASCII animation to SmallTV and select it with the notification API.
---

Custom notification animations use the SAN format and the `.sanim` file extension. SmallTV stores one animation at a time in LittleFS. It survives a reboot. Installing a file leaves the built-in animations and preset defaults unchanged.

## Try the ASCII donut

Run `python3 examples/notify/donut.py` from the repository root. In **System → Notification animation**, select the resulting `donut.sanim` and click **Install**. The device shows the installed name. To play the sample, substitute the device address below.

```sh
curl -H 'Content-Type: application/json' -d '{"type":"info","anim":"donut","label":"Backup complete","ttl":9}' http://smalltv.local/api/notify
```

The sample renders ASCII glyphs in the notification accent. Set `color` to change it. The usual title, label, priority and timeout still apply. Omit `anim` to keep the preset's default. An unknown animation returns HTTP 400. Built-in names and aliases are reserved.

For scripts, send a multipart file field named `file` to `POST /api/notify/install`. A successful upload returns HTTP 201 and the name. Read `notifyAnimation` in `GET /api/config` to check the slot. Remove the current file with `POST /api/notify/remove` before installing another one. Wait for any active notification to finish first. A busy device or an occupied slot on install returns HTTP 409.

A malformed file returns HTTP 400. A file over the upload budget returns 413. If the device is short of memory (503) or storage (507), check the Status tab before retrying. The animation shares space with your themes and other files.

## SAN file format

Each `.sanim` file contains a 54-byte header followed by either glyphs or pixel runs. Both encodings use the notification accent. The entire file must fit within 192 KiB and leave the same storage reserve as a theme upload.

| Byte offset | Size in bytes | Field |
| --- | --- | --- |
| 0 | 4 | ASCII `SAN` followed by a zero byte (`53 41 4E 00` in hex) |
| 4 | 16 | Name, 1–15 lowercase ASCII letters, digits, hyphens or underscores, padded with zero bytes |
| 20 | 1 | Frame count, 1–48 |
| 21 | 1 | Frame duration in 5 ms units, 10–200 (50–1,000 ms) |
| 22 | 2 | Width (1–224), then height (1–176), in pixels |
| 24 | 2 | Cell width and height in pixels, both zero for pixel runs |
| 26 | 1 | Glyph count, zero for pixel runs |
| 27 | 27 | Reserved, all zero |

Future revisions can use the reserved bytes without changing the signature because the current firmware rejects any file with a nonzero reserved byte.

Each frame is centred at native resolution. Brightness levels 0–16 scale the RGB565 components of the accent from black to full intensity.

For **glyphs**, use 1–40 entries and cells 4–8 pixels wide and high. The canvas must contain whole cells. Each entry holds one brightness byte and eight row masks, leftmost pixel in bit zero. Frame data follows the dictionary. Store indices low bits first using 2 bits for up to 4 entries, 4 bits for up to 16, otherwise 8 bits. Each cell row starts on a byte boundary. The sample generator shows how to store a rotating ASCII donut.

For **pixel runs**, set both cell dimensions and the glyph count to zero. Write the compressed byte length of each frame as a little-endian 16-bit integer, then concatenate the frames. A byte below 128 encodes a black run of length one plus that value. Otherwise bits 4–6 give the repeat count minus one and bits 0–3 give brightness minus one. Runs follow row order and can span rows. Each frame must cover exactly the canvas and use at most 6,144 bytes.

The installer checks every frame and rejects trailing bytes before activating the file. Playback opens the file and allocates a fixed 898-byte decoder workspace on the first frame. Subsequent frames reuse both until the notification ends, restarts or is replaced. Queued notifications and built-in presets do not allocate a player.
