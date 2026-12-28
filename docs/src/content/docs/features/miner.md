---
title: AxeOS miner
description: Monitor an AxeOS-compatible miner on your local network.
---

## Compatibility

Tested with a **NerdQAxe++ Rev 6.1 running nerd-os-rs v2.0.0 (Rust)**.
Bitaxe support was checked against the [ESP-Miner AxeOS SystemInfo schema](https://github.com/bitaxeorg/ESP-Miner/blob/9e635c89bc79db466e5b6ba144cc0fd3f255bed7/main/http_server/openapi.yaml) and synthetic replies, without a physical Bitaxe.
The page uses `ASICModel` when `deviceModel` is absent and `responseTime` when
`lastpingrtt` is unavailable. Other firmware versions are unverified.

Enabled by default on ESP8266 Lean and ESP32 images. The standard ESP8266
image leaves `WITH_MINER` off to conserve flash.

A device must serve
an unauthenticated HTTP GET at /api/system/info on port 80 with a numeric
`hashRate_10m` in GH/s. The JSON body must fit in 6 KiB.
Missing optional metrics show as dashes.
A poll is skipped, with `Low heap`, when the free heap is under 16,000 bytes.

## Set up

1. Open **AxeOS** and enter the miner's private IPv4 address on a trusted LAN.
2. Choose a minimum refresh interval (10 to 300 seconds, default 15).
3. Select **AxeOS** as the display mode or include it in the carousel. Save.

Polling runs only while the page is active. The large number is the ten-minute
average in TH/s. ASIC and VRM show temperatures in Celsius, POWER is in watts,
PING is the miner's reported latency in milliseconds, and REJECT is rejected
shares divided by accepted plus rejected shares.

A yellow **STALE** label marks cached readings after a failed poll. The next
retry is eligible after three seconds. On a third failure or when the cached
sample is over two minutes old at a failed poll, the page shows **OFFLINE**.
Check the miner section of `/api/status` for the latest result and counters.

Optional block alerts use increases in `totalFoundBlocks`, falling back to
`foundBlocks` and then `blockFound`.  The first reading sets a baseline. Verify any alert with
your pool before assuming a reward.

With **Show new block alerts** enabled, the Miner page shows a Bitcoin
coin, looping fireworks and a moving highlight over **BLOCK FOUND**.
The warning stays visible during the animation. On boards with a touch button, the notification
acknowledgement button action clears it. On any board, disabling alerts and saving clears it. The carousel
continues to rotate. The alert is held in RAM and does not survive a reboot.
