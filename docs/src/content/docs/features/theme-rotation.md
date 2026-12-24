---
title: Rotate clock themes
description: Choose a playlist of installed clock faces and switch them by elapsed display time or local time.
---

## Choose the faces

Rotation is off by default. In **Display → Theme clocks**, install two or
more themes. Enable **Rotate clock themes**, select 2–16 faces and use
the arrows to order them. Set **Seconds per clock** (10–3,600, default 60)
and save your settings.

## Choose how to count time

By default, only time spent displaying the clock counts. Notifications and other
carousel modes pause the timer. With a 10-second clock slot and a
30-second interval, a face stays selected for about three visits.
The device loads one face at a time and skips packages it cannot load.

Enable **Sync to clock** to align switches to local time starting at midnight.
With a 30-second interval, the face changes at :00 and :30. With 60 seconds,
it changes on the minute. The first interval can be shorter. If the clock was
hidden across several boundaries, it advances once when it returns.
Until the device has the time, the visible-time timer applies.

## Change the selection

To remove a selected file, first uncheck it and save. To use one face
again, turn rotation off, save and select **Use theme**.

Pressing Home or saving unrelated settings keeps the current face.
Changing the order or timer starts again at the first face.

## Clocks with live data

Each source keeps its next update time across switches and reordering.
A request interrupted by a switch follows the failure retry schedule.
Only the visible face keeps its fetched values, so a returning face can
show placeholders until the next update. For a face that needs fresh
data throughout its visit, allow enough display time for a full update
interval.

## If a face does not appear

A previously loaded face gets up to three retries, five seconds apart.
If it still needs more memory, rotation moves on and tries it again
on the next pass. The device skips missing or invalid faces. If none can load, it retries
after 30 seconds of visible clock time. Check that the selected
[themes](/smalltv-mod/features/themes/) are still installed.

Location access is separate for each theme. If a face needs your
location, grant access to that face individually.
