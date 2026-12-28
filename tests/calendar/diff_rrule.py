#!/usr/bin/env python3
"""Random recurring events: IcsParser against a python-dateutil reference.

Each case writes a small .ics (1-6 events, each with a random supported RRULE,
in UTC or Europe/Paris, timed or all-day, with EXDATEs and moved instances),
runs `test_ics --cli` on it and compares the first three instances it keeps
with the ones dateutil expands. Exits 1 on the first mismatch, printing the
case so it can be replayed.

    python3 tests/calendar/diff_rrule.py BINARY [--cases N] [--seed S]
"""
import argparse
import os
import random
import subprocess
import sys
import tempfile
from datetime import date, datetime, time, timedelta, timezone
from zoneinfo import ZoneInfo

from dateutil import rrule as R

PARIS = ZoneInfo("Europe/Paris")
UTC = timezone.utc
FREQS = {"DAILY": R.DAILY, "WEEKLY": R.WEEKLY, "MONTHLY": R.MONTHLY, "YEARLY": R.YEARLY}
WD = ["MO", "TU", "WE", "TH", "FR", "SA", "SU"]
WD_OBJ = [R.MO, R.TU, R.WE, R.TH, R.FR, R.SA, R.SU]
SHOWN = 3


def ts(dt):
    return int(dt.timestamp())


def fmt(dt, zone, date_only):
    if date_only:
        return ";VALUE=DATE:" + dt.strftime("%Y%m%d")
    if zone is UTC:
        return ":" + dt.astimezone(UTC).strftime("%Y%m%dT%H%M%SZ")
    return ";TZID=Europe/Paris:" + dt.strftime("%Y%m%dT%H%M%S")


def random_rule(rnd):
    freq = rnd.choice(list(FREQS))
    parts = {"FREQ": freq}
    kw = {}
    if rnd.random() < 0.4:
        kw["interval"] = rnd.randint(2, 3)
        parts["INTERVAL"] = str(kw["interval"])
    if freq in ("DAILY", "WEEKLY") and rnd.random() < 0.5:
        days = sorted(rnd.sample(range(7), rnd.randint(1, 3)))
        kw["byweekday"] = [WD_OBJ[d] for d in days]
        parts["BYDAY"] = ",".join(WD[d] for d in days)
    if freq == "WEEKLY" and rnd.random() < 0.3:
        kw["wkst"] = R.SU
        parts["WKST"] = "SU"
    if freq == "MONTHLY":
        c = rnd.random()
        if c < 0.35:
            md = sorted(set(rnd.choice([1, 15, 28, 29, 30, 31, -1, -2]) for _ in range(rnd.randint(1, 2))))
            kw["bymonthday"] = md
            parts["BYMONTHDAY"] = ",".join(map(str, md))
        elif c < 0.7:
            d = rnd.randrange(7)
            n = rnd.choice([1, 2, 3, 4, -1, -2, 5])
            kw["byweekday"] = [WD_OBJ[d](n)]
            parts["BYDAY"] = f"{n}{WD[d]}"
    if freq == "YEARLY":
        c = rnd.random()
        if c < 0.4:
            m = rnd.randint(1, 12)
            d = rnd.randrange(7)
            n = rnd.choice([1, 2, -1])
            kw["bymonth"] = [m]
            kw["byweekday"] = [WD_OBJ[d](n)]
            parts["BYMONTH"] = str(m)
            parts["BYDAY"] = f"{n}{WD[d]}"
        elif c < 0.6:
            ms = sorted(rnd.sample(range(1, 13), 2))
            kw["bymonth"] = ms
            kw["bymonthday"] = [rnd.choice([1, 10, 31, -1])]
            parts["BYMONTH"] = ",".join(map(str, ms))
            parts["BYMONTHDAY"] = str(kw["bymonthday"][0])
    if freq in ("DAILY", "WEEKLY") and rnd.random() < 0.15:
        ms = sorted(rnd.sample(range(1, 13), 3))
        kw["bymonth"] = ms
        parts["BYMONTH"] = ",".join(map(str, ms))
    return freq, parts, kw


def make_case(rnd):
    now = datetime(2026, 1, 1, tzinfo=UTC) + timedelta(seconds=rnd.randrange(2 * 365 * 86400))
    horizon = now + timedelta(days=rnd.choice([7, 30, 400]))
    lines = ["BEGIN:VCALENDAR", "VERSION:2.0", "PRODID:-//diff//EN"]
    expected = []
    for i in range(rnd.randint(1, 6)):
        zone = rnd.choice([UTC, PARIS])
        date_only = rnd.random() < 0.2
        if date_only:
            zone = PARIS          # a DATE has no zone: the device's
        freq, parts, kw = random_rule(rnd)
        seed_day = (now - timedelta(days=rnd.randrange(-30, 3 * 365))).astimezone(zone).date()
        if date_only:
            seed = datetime.combine(seed_day, time(0, 0), zone)
        else:
            seed = datetime.combine(seed_day, time(rnd.randrange(24), rnd.choice([0, 15, 30, 45])), zone)
        base = R.rrule(FREQS[freq], dtstart=seed.replace(tzinfo=None), **kw)
        first = base.after(seed.replace(tzinfo=None) - timedelta(seconds=1), inc=True)
        if first is None:
            continue
        dtstart = first.replace(tzinfo=zone)
        if date_only:
            dur = timedelta(days=rnd.randint(1, 3))
            dtend = datetime.combine(dtstart.date() + dur, time(0, 0), zone)
        else:
            dur = timedelta(minutes=rnd.choice([0, 15, 30, 60, 90, 180, 600]))
            dtend = dtstart + dur
        dur_s = ts(dtend) - ts(dtstart)
        if date_only:
            dur_s = dur.days * 86400
        if dur_s <= 0:
            dur_s = 0
        kw2 = dict(kw)
        c = rnd.random()
        if c < 0.25:
            kw2["count"] = rnd.randint(1, 80)
            parts["COUNT"] = str(kw2["count"])
        elif c < 0.45:
            until = now + timedelta(days=rnd.randrange(-60, 60))
            if date_only:
                u = until.astimezone(zone).date()
                kw2["until"] = datetime.combine(u, time(23, 59, 59))
                parts["UNTIL"] = u.strftime("%Y%m%d")
            else:
                until = until.replace(microsecond=0)
                kw2["until"] = until.astimezone(zone).replace(tzinfo=None)
                parts["UNTIL"] = until.astimezone(UTC).strftime("%Y%m%dT%H%M%SZ")
        rule = R.rrule(FREQS[freq], dtstart=dtstart.replace(tzinfo=None), **kw2)
        # wall-time instances near now, in the event's zone
        lo = (now - timedelta(seconds=dur_s) - timedelta(days=3)).astimezone(zone).replace(tzinfo=None)
        hi = horizon.astimezone(zone).replace(tzinfo=None) + timedelta(days=1)
        inst = [d.replace(tzinfo=zone) for d in rule.between(lo, hi, inc=True)]
        inst = [d for d in inst if ts(d) + max(dur_s, 1) > ts(now) and ts(d) < ts(horizon)]
        exdates = set()
        for d in rnd.sample(inst, min(len(inst), rnd.randint(0, 2))):
            exdates.add(ts(d))
        moved = {}
        rest = [d for d in inst if ts(d) not in exdates]
        if rest and rnd.random() < 0.4:
            d = rnd.choice(rest[:3])
            moved[ts(d)] = (d, d + timedelta(hours=rnd.randint(1, 30)))
        uid = f"ev{i}@diff"
        lines += ["BEGIN:VEVENT", f"UID:{uid}", "DTSTART" + fmt(dtstart, zone, date_only),
                  "DTEND" + fmt(dtend, zone, date_only),
                  "RRULE:" + ";".join(f"{k}={v}" for k, v in parts.items()), f"SUMMARY:E{i}"]
        for t in sorted(exdates):
            d = datetime.fromtimestamp(t, zone)
            lines.append("EXDATE" + fmt(d, zone, date_only))
        lines.append("END:VEVENT")
        per_series = 0
        for d in inst:
            t = ts(d)
            if t in exdates:
                continue
            if per_series >= 4:
                break
            per_series += 1
            if t in moved:
                continue
            expected.append((t, t + dur_s, date_only, f"E{i}"))
        for t, (orig, new) in moved.items():
            lines += ["BEGIN:VEVENT", f"UID:{uid}", "RECURRENCE-ID" + fmt(orig, zone, date_only),
                      "DTSTART" + fmt(new, zone, False if not date_only else True),
                      "DTEND" + fmt(new + timedelta(seconds=dur_s), zone, date_only), f"SUMMARY:E{i}m", "END:VEVENT"]
            nt = ts(new) if not date_only else ts(datetime.combine(new.date(), time(0, 0), zone))
            if nt + max(dur_s, 1) > ts(now) and nt < ts(horizon):
                expected.append((nt, nt + dur_s, date_only, f"E{i}m"))
    lines.append("END:VCALENDAR")
    expected = [(s, e if e > s else s + 1, a, t) for s, e, a, t in expected]
    expected.sort(key=lambda x: (x[0], x[3]))
    return now, horizon, "\r\n".join(lines) + "\r\n", expected


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("binary")
    ap.add_argument("--cases", type=int, default=400)
    ap.add_argument("--seed", type=int, default=1)
    a = ap.parse_args()
    rnd = random.Random(a.seed)
    env = dict(os.environ, TZ="Europe/Paris")
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "case.ics")
        for n in range(a.cases):
            now, horizon, ics, expected = make_case(rnd)
            with open(path, "w", newline="") as f:
                f.write(ics)
            out = subprocess.run([a.binary, "--cli", path, str(ts(now)), str(ts(horizon))],
                                 capture_output=True, text=True, env=env, check=True).stdout
            got = []
            for line in out.splitlines():
                head, title, _ = line.split("|")
                s, e, ad = head.split()
                got.append((int(s), int(e), ad == "1", title))
            got.sort(key=lambda x: (x[0], x[3]))
            exp = expected[:SHOWN]
            if got[:SHOWN] != exp:
                print(f"MISMATCH case {n} (seed {a.seed}) now={now.isoformat()} horizon={horizon.isoformat()}")
                print(ics)
                print("expected:", exp)
                print("got:     ", got[:SHOWN])
                return 1
    print(f"diff_rrule: {a.cases} cases match dateutil")
    return 0


if __name__ == "__main__":
    sys.exit(main())
