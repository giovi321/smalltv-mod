---
title: Notifications
description: A full-screen overlay any script can fire over HTTP. It takes over the panel for a few seconds, then puts back what was showing.
---

The other features fetch data on a timer. A notification is pushed to the device, and the screen reacts at once. One HTTP request takes over the whole panel with an animation and a message, holds it for as long as you asked, then puts back what was on screen before.

It was built for Claude Code sessions, to wave when a session needs an answer and celebrate when a task finishes, but anything that can make an HTTP request can fire one: a backup script, a doorbell, a long compile.

## Firing one

```bash
curl -X POST http://smalltv.local/api/notify \
  -H 'Content-Type: application/json' \
  -d '{"type":"alert","label":"/var is at 98% on nas-01"}'
```

Every field is optional. The smallest useful request is `{"label":"..."}`, which gets you the `info` preset.

| Field | Meaning |
|---|---|
| `type` | Which preset to start from: `info`, `warning`, `alert`, `done`, `waiting`. Defaults to `info`. An unknown type is rejected. |
| `label` | The message. Scrolls if it is wider than the panel. |
| `title` | A word above the label, up to 20 characters. There is none unless you ask for one (see below). |
| `anim` | Use the [installed animation](/smalltv-mod/features/notification-packs/) or a built-in name (`info`, `warn`, `bang`, `pulse`, `jumping`, `waving`) to override the preset. An unknown name is rejected. |
| `color` | Accent colour for both text lines, overriding the preset's. `#rrggbb`, or one of `white` `black` `red` `green` `blue` `yellow` `cyan` `magenta` `orange` `gray`. |
| `ttl` | How long to hold the screen, in seconds. Clamped to 2 to 120. Defaults to the preset's. |
| `priority` | `0` to `3`, overriding the preset's. Decides queue order and what pre-empts what. |

The answers are:

- `{"ok":true,"queued":N}` for an accepted request, where `N` is how many other overlays are waiting behind this one
- HTTP 400 for a request naming a type, animation or colour that does not exist
- HTTP 429 for a request that arrived at a full queue with nothing less important in it to displace. A script can tell this "retry in a moment" case from a bad request, and back off and retry
- HTTP 503 with `{"ok":false,"error":"notify: no memory"}` when the device had no free heap for the overlay at that moment. Nothing was shown or queued, and the same request can be sent again; it is not a bad request and the queue was not full. The notification items are taken from the heap when an idle panel is armed and given back when the last overlay is gone, so this can only happen to a request that starts a new run, never to a repeat or a queued one
- HTTP 400 with a plain-text reason, not JSON, for a request with no body or a body that is not valid JSON. A script should check the status code before parsing the response

## Types set the defaults

A `type` sets five things at once: the accent colour, the animation, the hold time, the priority and a fallback word.

| Type | Colour | Animation | `ttl` | `priority` | Fallback word |
|---|---|---|---|---|---|
| `info` | blue | `info` | 20 | 0 | INFO |
| `warning` | yellow | `warn` | 30 | 1 | WARNING |
| `alert` | red | `bang` | 45 | 2 | ALERT |
| `done` | cream | `jumping` | 20 | 0 | TASK DONE |
| `waiting` | cream | `waving` | 20 | 1 | NEEDS YOU |

The fallback word appears only when there is no label. A line reading "ALERT" above your message repeats what the colour and the animation already say, and it takes a line the message could use. With a label you get the label. Without one, the word keeps the screen from being blank. Setting `title` overrides both cases, which is how you get a header when you want one.

You can override every other field separately in the same request. The preset decides only what you get when you leave a field out. A mail notice in white, held for a minute, is one request:

```bash
curl -X POST http://smalltv.local/api/notify \
  -H 'Content-Type: application/json' \
  -d '{"type":"info","title":"MAIL","color":"white","ttl":60,
       "label":"3 new messages"}'
```

The `done` and `waiting` types are named after the endpoint's original states, so scripts written before types existed keep working. The old field name is still read: `{"state":"done"}` means the same as `{"type":"done"}`, and `anim` accepts `done` and `waiting` as names for the `jumping` and `waving` animations.

## Several at once

Overlays queue instead of overwriting each other. When one expires the next takes the panel, so a burst of events is shown in turn.

The queue holds 4 on the ESP32 boards and 2 on the ESP8266, on top of the one on screen. It is ordered by priority first and arrival second, so equal-priority events are shown in the order they were fired and a more important one goes to the front. An arrival that is strictly more important than what is on screen takes the panel at once. The overlay it interrupted is dropped, not requeued, because it has already had its time on screen. For example, an `alert` fired while three `info` notices are queued behind a fourth is on the panel at once, and the `info` notices resume afterwards.

When the queue is full, the arrival displaces the least important overlay waiting. If everything queued outranks it, the arrival is refused with HTTP 429.

A repeat refreshes instead of queuing. An arrival with the same `type` and `label` as the overlay on screen restarts that overlay in place, with whatever the new request asked for. The same match against a queued overlay replaces it where it sits. This keeps a heartbeat working: a script firing `waiting` every ten seconds with `ttl:20` keeps one overlay alive. Without it, the queue would hold the panel for the sum of those hold times and then replay events the session has long moved past.

## Long labels

A label that fits on one line is centred and still. A longer one scrolls right to left for as long as the overlay is up, after a short pause on the first frame so that a label that only just overflows is readable before it moves.

The buffer is 96 characters on the ESP32 boards and 48 on the ESP8266, and a longer label is cut. Anything outside plain printable ASCII is dropped, so accents and emoji disappear instead of drawing as blanks.

The label scrolls at 100 px/s, which is 120 ms per character. A 90-character label is 1108 px including the gap before it repeats, so one full pass takes about 11 seconds, and at the default `ttl` of 20 it goes round just under twice. For a much longer label, or with a shorter `ttl`, raise the `ttl`, or the end of the message may never reach the screen.

## What happens to the screen underneath

The overlay is not a mode. It cannot be selected in the Display tab and never joins the carousel rotation. It pre-empts whatever is running, then hands back.

The time the overlay spent on screen is credited back to the carousel's rotation timer. If the ticker had four seconds left when the alert arrived, it has four seconds left afterwards, on the same symbol. The credit covers the whole run, so a queue that chained four overlays gives back the time of all four. The underlying feature repaints from the data it already had without re-fetching, so an alert costs no extra network traffic.

Nothing about a notification is saved. There is no history, and a reboot clears everything, the queue included.

## Worth knowing

- The feature underneath does not fetch while the overlay is up, and a full queue can hold the panel much longer than one `ttl`. Five queued alerts at the 120-second maximum is ten minutes without a refresh
- Two states drop the alert but still answer `{"ok":true}`: a device in SETUP MODE, which keeps the hotspot screen up, and one on the crash screen after a fault. Neither draws the overlay, so a success answer does not prove the overlay appeared
- Night mode still applies. An alert that arrives with the night brightness at 0 animates behind a backlight that is off, so it is invisible until morning. Every other mode behaves the same way, so notifications cannot wake you up
- The endpoint needs the web UI password when one is set, so a script firing alerts must send the credentials too

## Adding your own type or animation

To add an effect without rebuilding the firmware, [install an animation file](/smalltv-mod/features/notification-packs/). The steps below describe how to add built-ins.

Both tables are meant to be edited.

A type is one row in `src/features/notify/NotifyTypes.h`: name, word, colour, animation, hold time, priority. Nothing else in the firmware indexes into that table.

An animation is one row in `src/features/notify/NotifyAnims.cpp`. There are two kinds.

A procedural animation is a function that returns the colour of a single pixel, given its position, the frame number and the accent colour. `info`, `warn`, `bang` and `pulse` are procedural, so they follow whatever colour the request asks for and cost no flash beyond their own code. Write it with integer arithmetic, because it is called once per pixel per frame and the ESP8266 has no FPU.

It works per pixel, not by drawing shapes, because the panel has no framebuffer. A routine that clears its box and then draws into it leaves that box black on screen for the milliseconds the drawing takes, every frame, which shows as heavy flicker. Returning one pixel at a time lets the renderer write each pixel once per frame, in place.

The same problem appears when animating any large filled area, whatever the rendering method. Change its colour and it looks like a fault, and a gentler ramp between shades does not help, because amplitude is not the cause. Move it and you trade the flicker for tearing: translating a 168-pixel shape while the panel scans out and the firmware writes row by row puts the new position at the top of the screen and the old one below it.

So keep the body still and constant, and animate a thin outline. All four procedural animations do this: a fixed shape with a ring or outline that spreads from its edge and fades out. They differ in tempo, and that is enough to tell them apart: `warn` spreads over about 880 ms and reads as "look at this", `bang` over about 320 ms and reads as "act now". Earlier versions of both strobed or tore.

A pixel animation is a frame set from `src/features/notify/notify_frames.h`. `jumping` and `waving` are pixel animations, taken from Clawdmeter's own splash set. `tools/extract_notify.py` generates that header, and it is never edited by hand. The registry wraps it instead of extending it, so regenerating it does not disturb anything you added.
