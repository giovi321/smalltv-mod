---
title: Install a notification animation
description: Add a pixel or ASCII animation to SmallTV and select it with the notification API.
---

The prototype stores one `.sanim` file in LittleFS. It survives a reboot. Installing a file leaves the built-in animations and preset defaults unchanged.

## Try the ASCII donut

Run `python3 examples/notify/donut.py` from the repository root. In **System → Notification animation**, select the resulting `donut.sanim` and click **Install**. The device shows the installed name. To play the sample, substitute the device address below.

```sh
curl -H 'Content-Type: application/json' -d '{"type":"info","anim":"donut","label":"Backup complete","ttl":9}' http://smalltv.local/api/notify
```

The sample renders ASCII glyphs in the notification accent. Set `color` to change it. The usual title, label, priority and timeout still apply. Omit `anim` to keep the preset's default. An unknown animation returns HTTP 400. Built-in names and aliases are reserved.

For scripts, send a multipart file field named `file` to `POST /api/notify/install`. A successful upload returns HTTP 201 and the name. Read `notifyAnimation` in `GET /api/config` to check the slot. Remove the current file with `POST /api/notify/remove` before installing another one. Wait for any active notification to finish first. A busy device or an occupied slot on install returns HTTP 409.

A malformed file returns HTTP 400. A file over the upload budget returns 413. If the device is short of memory (503) or storage (507), check the Status tab before retrying. The animation shares space with your themes and other files.

## Experimental package layout

Each file contains only data. The prototype caps the upload at 192 KiB and reserves space for settings. The 54-byte header starts with the four bytes `SAN2`, a zero-padded 16-byte name (1–15 lowercase ASCII letters, digits, hyphens or underscores), a frame count byte and a frame duration byte. The next five bytes store width, height, cell width, cell height and glyph count, followed by 27 zero bytes. Each frame is centred at native resolution, up to 224 × 176 pixels. Use 1–48 frames. Duration is in 5 ms units (10–200). Brightness levels 0–16 scale the RGB565 components of the notification accent.

For **glyphs**, use 1–40 entries and cells 4–8 pixels wide and high. The canvas must contain whole cells. Each entry holds one brightness byte and eight row masks, leftmost pixel in bit zero. Frame data follows the dictionary. Store indices low bits first using 2 bits for up to 4 entries, 4 bits for up to 16, otherwise 8 bits. Each cell row starts on a byte boundary. The sample generator shows how to store a rotating ASCII donut.

For **pixel runs**, set both cell dimensions and the glyph count to zero. Write the compressed byte length of each frame as a little-endian 16-bit integer, then concatenate the frames. A byte below 128 encodes a black run of length one plus that value. Otherwise bits 4–6 give the repeat count minus one and bits 0–3 give brightness minus one. Runs follow row order and can span rows. Each frame must cover exactly the canvas and use at most 6,144 bytes.

The installer checks the complete payload before activating it. Only one package can be installed at a time.
