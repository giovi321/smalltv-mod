---
title: WireGuard VPN
description: An optional built-in WireGuard tunnel, so you can reach the device from outside your network without opening its plain-HTTP port to the internet.
---

The settings page speaks plain HTTP, and its password is optional and off by default. That is fine on your own network and unsafe on the open internet, so do not port-forward it. With the WireGuard client, the device joins your VPN itself, and you reach it on its tunnel address from anywhere the VPN reaches.

## Which devices have it

The client is compiled into four images: `smalltv-mod-firmware-c2.bin` (ESP32-C2), `smalltv-mod-firmware-c2-sdc2.bin` (the SDC2 board), `smalltv-mod-firmware-esp32-pro.bin` (SmallTV Pro) and `smalltv-mod-firmware-esp32-wg.bin` (NM-TV-154), and their `.factory.bin` versions. The NM-TV-154's default image, `smalltv-mod-firmware-esp32.bin`, does not have it, and no ESP8266 image has it. On the ESP32 boards, flash space decides how it ships.

| Board | WireGuard | Why |
|---|---|---|
| SmallTV (ESP8266) and SmallTV-ultra | no | The chip has ~80 KB of heap in total and the ticker's TLS already runs close to it. WireGuard on this platform also pulls in a second crypto stack alongside the BearSSL already in the image. |
| SmallTV (ESP32-C2) | yes, in the only image | The image fits its 1,572,864-byte update slot with the client and the rain radar in it: 1,561,648 bytes on v3.14.0, 11,216 bytes free. |
| NM-TV-154 (classic ESP32) | yes, in a second image | This is the tightest fit of the ESP32 boards, in the same 1,572,864-byte slot as the C2. On v3.10.0, before the rain radar existed, the same code built about 36 KB larger on the classic ESP32 than on the ESP32-C2, and the client cost 45,968 bytes: 1,483,136 bytes without it and 1,529,104 bytes with it. With both the client and the rain radar the image would leave about 4 KB, under the 8 KB that CI requires. So the client ships in the separate `-esp32-wg` image, which leaves the rain radar out, and the default image has the rain radar and no client. On v3.14.0 they are 1,541,888 bytes (98.0%) and 1,549,680 bytes (98.5%). This slot cannot be enlarged over the air. |
| SmallTV Pro (classic ESP32, 8 MB) | yes, in the only image | Same chip family as the NM-TV-154, but its stock partition layout gives each OTA slot 2,228,224 bytes instead of 1,572,864, so the client fits with hundreds of kilobytes left over. |

On the NM-TV-154 you choose at install time and can change later. `smalltv-mod-firmware-esp32.bin` has no tunnel and `smalltv-mod-firmware-esp32-wg.bin` has one. To move between them, upload the other file by hand in the System tab, over the air, and your settings stay. A self-update never switches between the two, because each build fetches the release asset of its own variant. [Which release file to download](/smalltv-mod/reference/release-assets/#switch-a-device-from-one-variant-to-the-other) walks through the switch.

On a device without the client, the settings page has no WireGuard card.

## What you need

A WireGuard peer you can add this device to: a router with WireGuard, a VPN server you run, or a commercial provider that gives you a full config. You need five things from it:

- Your own key pair. Generate it on your computer with `wg genkey | tee device.key | wg pubkey > device.pub`. The private key goes into the device, and the public key goes to the server as this device's peer. Many router and provider interfaces generate the pair and give you both keys, which works too
- The server's public key
- The server's hostname or IP, and its UDP port (51820 unless told otherwise)
- The device's address inside the tunnel, as a CIDR, for example `10.6.0.12/32`
- The addresses the device should route through the tunnel, for example `10.6.0.0/24`

One more field, Keepalive, needs nothing from the server. It is how often, in seconds, the device sends an empty authenticated packet to hold a NAT or firewall mapping open. The default of 25 is the usual value and works behind almost every home router. 0 turns it off, which makes sense only when the device has a public address with nothing stateful in between.

The device does not generate keys and cannot show its own public key, so keep the public key from the step above. The server needs it.

## Setting it up

1. Add the device as a peer on your WireGuard server, with the public key you generated and the tunnel address you picked for it
2. Open the settings page, go to the **WiFi** tab and find the **WireGuard VPN** card
3. Paste the private key, the server's public key, the endpoint host and port, the tunnel address and the allowed IPs. Leave Keepalive at 25
4. Tick **Enable the tunnel** and press **Save settings**
5. Watch the line at the top of the card. Within a few seconds it should read "Tunnel up"

Once the tunnel is up, the settings page answers on the tunnel address as well as on the LAN one: `http://10.6.0.12` in the example above.

The private key is stored on the device and included in a settings export, so treat an exported config file like a password. The settings page never shows the key again. The field reads "(unchanged)", and leaving it blank keeps the stored key, so you can edit the rest of the form without handling the secret again.

## Allowed IPs, and what the device can actually reach

This setting is the one most often wrong, and the symptom is a tunnel that handshakes but cannot be pinged.

The device's network stack has no routing table. The interface's netmask decides which addresses are reachable through the tunnel, and a `/32` address matches only itself. So the firmware widens it: the tunnel interface takes the widest allowed-IPs range that contains its own address. A device at `10.6.0.12/32` with allowed IPs `10.6.0.0/24` comes up as `10.6.0.12/24` and can reach everything on `10.6.0.0/24`.

List the subnet the other end is on, not only the device's own address. If you set allowed IPs to `0.0.0.0/0`, the tunnel becomes the device's default route and all traffic, including the ticker's price fetches, goes through the VPN.

## Reading the status line

The card's top line shows the tunnel state, and names the likely cause when the tunnel is not working.

| Line | What it means |
|---|---|
| Tunnel off | The tunnel is not enabled. |
| Tunnel suspended after repeated reboots | The crash guard below has held it down. |
| Tunnel not started: a field is empty or malformed | Something in the form did not parse. The usual cause is a tunnel address with no prefix, or a typo in one. |
| Waiting for the endpoint name to resolve | DNS has not answered yet. Check the hostname, and that the device has working DNS. |
| Handshakes sent to `<ip>` with no reply | The device found the server and is talking to it, and the server is not answering. Check that the peer on the server carries this device's public key, and that UDP to that port reaches it. |
| Tunnel up, last handshake N ago | Working. |

The Status tab also has a one-word VPN line, so you can see the tunnel state without opening the WiFi tab.

## The crash guard

A tunnel bug must never lock you out of the device's settings page. The firmware counts consecutive crash reboots while the tunnel is enabled. After three in a row it holds the tunnel down at the next boot and boots normally without it.

Three things clear the count: any clean boot, the first completed handshake, and saving the WireGuard settings again. Saving again tells the device the configuration is fixed and it should try again.

## How it behaves while running

- It waits up to 90 seconds for the clock before the first handshake. WireGuard stamps handshakes with the wall clock and a peer rejects a wrong stamp, so enabling the tunnel also starts NTP whether or not night mode is on
- A failed bring-up backs off from 5 seconds to 60 seconds and keeps trying
- After three minutes without a handshake the device tears the tunnel down and rebuilds it, which resolves the endpoint hostname again. This brings back a peer on dynamic DNS after its address changes
- Bring-up runs from the main loop in small steps, so the settings page stays responsive while the tunnel connects

## Limits

- One tunnel and one peer
- IPv4 allowed IPs only
- No preshared key
- The device cannot show its own public key, so keep the one you generated
- Up to four allowed-IPs entries plus the device's own address, a compile-time limit
- The endpoint hostname is resolved when the tunnel is built, not per packet

## Where the client comes from

The tunnel is [droscy/esp_wireguard](https://github.com/droscy/esp_wireguard) 0.4.5, pinned exactly, the same component ESPHome ships. The firmware adds the configuration, the state machine, the crash guard and the web UI.
