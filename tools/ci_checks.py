#!/usr/bin/env python3
"""CI gates for smalltv-mod. Python stdlib only.

  size    Compare each env's firmware.bin with its OTA app slot and fail when
          the free space drops below a threshold.
  assets  Check that every UPDATE_ASSET string in src/config.h is a file name
          that the workflow stages into dist/.
  ycbcr   Check that Arduino_GFX's YCbCr tables are in flash, not DRAM, in
          the ESP8266 images (tools/patch_gfx_ycbcr.py).
  ram     Add up the static RAM of the ESP8266 images and fail when less than
          a threshold of the DRAM is left.

Run from the repo root:

  python3 tools/ci_checks.py size
  python3 tools/ci_checks.py assets
  python3 tools/ci_checks.py ycbcr
  python3 tools/ci_checks.py ram

Where the numbers come from (nothing is hardcoded per env):
  - The env list and each env's partition table or linker script come from
    `pio project config --json-output`, so extends/interpolation is resolved
    by PlatformIO itself. Pass --envs to restrict the list.
  - ESP32 envs: the smallest app partition in board_build.partitions (CSV).
  - ESP8266 envs: the irom0_0_seg length in board_build.ldscript, read from
    the installed framework-arduinoespressif8266 package. That length is what
    the linker enforces, and with a 4 MB chip it is smaller than half of the
    free flash, so it is also the OTA limit.
"""
import argparse
import glob
import json
import os
import re
import subprocess
import sys

DEFAULT_MIN_FREE = 8192


def parse_size(text):
    t = text.strip().lower()
    mult = 1
    if t.endswith("k"):
        mult, t = 1024, t[:-1]
    elif t.endswith("m"):
        mult, t = 1024 * 1024, t[:-1]
    return int(t, 0) * mult


def app_slot_from_csv(path):
    """Smallest app partition (ota_* or factory) in an ESP-IDF partition CSV."""
    sizes = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            cols = [c.strip() for c in line.split(",")]
            if len(cols) < 5 or cols[1] != "app":
                continue
            sizes.append(parse_size(cols[4]))
    if not sizes:
        raise ValueError("no app partition in %s" % path)
    return min(sizes)


def app_slot_from_ld(ld_name, pio_home):
    """Length of irom0_0_seg in an ESP8266 Arduino linker script."""
    pattern = os.path.join(pio_home, "packages", "framework-arduinoespressif8266",
                           "tools", "sdk", "ld", ld_name)
    hits = glob.glob(pattern)
    if not hits:
        raise ValueError("linker script %s not found under %s (is the ESP8266 "
                         "framework installed?)" % (ld_name, pattern))
    with open(hits[0], encoding="utf-8") as f:
        m = re.search(r"irom0_0_seg\s*:\s*org\s*=\s*\S+,\s*len\s*=\s*(\S+)", f.read())
    if not m:
        raise ValueError("no irom0_0_seg in %s" % hits[0])
    return int(m.group(1), 0)


def load_envs(pio):
    out = subprocess.run([pio, "project", "config", "--json-output"],
                         check=True, capture_output=True, text=True).stdout
    envs = {}
    for section, items in json.loads(out):
        if section.startswith("env:"):
            envs[section[4:]] = {k: v for k, v in items}
    return envs


def env_slot(opts, pio_home):
    part = opts.get("board_build.partitions")
    if part:
        return app_slot_from_csv(part), part
    ld = opts.get("board_build.ldscript")
    if ld:
        return app_slot_from_ld(ld, pio_home), ld
    raise ValueError("env sets neither board_build.partitions nor "
                     "board_build.ldscript, no slot size to read")


def cmd_size(args):
    pio_home = args.pio_home or os.environ.get("PLATFORMIO_CORE_DIR") \
        or os.path.join(os.path.expanduser("~"), ".platformio")
    envs = load_envs(args.pio)
    names = args.envs.split(",") if args.envs else list(envs)
    rows, bad = [], []
    for name in names:
        if name not in envs:
            bad.append("%s: not an env in platformio.ini" % name)
            continue
        try:
            slot, source = env_slot(envs[name], pio_home)
        except (ValueError, OSError) as e:
            bad.append("%s: %s" % (name, e))
            continue
        binp = os.path.join(args.build_dir, name, "firmware.bin")
        if not os.path.isfile(binp):
            if args.allow_missing:
                rows.append((name, None, slot, None, source, "skipped (no firmware.bin)"))
            else:
                bad.append("%s: %s is missing" % (name, binp))
            continue
        size = os.path.getsize(binp)
        free = slot - size
        status = "ok"
        if free < args.min_free:
            status = "FAIL"
            bad.append("%s: %d B free in a %d B slot (%s), need at least %d B"
                       % (name, free, slot, source, args.min_free))
        rows.append((name, size, slot, free, source, status))

    hdr = ("image", "size", "slot", "free", "free %", "slot source", "status")
    table = [hdr]
    for name, size, slot, free, source, status in rows:
        if size is None:
            table.append((name, "-", str(slot), "-", "-", source, status))
        else:
            table.append((name, str(size), str(slot), str(free),
                          "%.1f" % (100.0 * free / slot), source, status))
    widths = [max(len(r[i]) for r in table) for i in range(len(hdr))]
    for i, r in enumerate(table):
        print("  ".join(c.ljust(widths[j]) if j in (0, 5, 6) else c.rjust(widths[j])
                        for j, c in enumerate(r)))
        if i == 0:
            print("  ".join("-" * w for w in widths))
    print("minimum free: %d B" % args.min_free)
    for b in bad:
        print("::error::size gate: " + b)
    return 1 if bad else 0


def cmd_assets(args):
    with open(args.config_h, encoding="utf-8") as f:
        wanted = re.findall(r'#\s*define\s+UPDATE_ASSET\s+"([^"]+)"', f.read())
    with open(args.workflow, encoding="utf-8") as f:
        staged = set(re.findall(r"^\s*copy\s+\S+\s+dist/(\S+)\s*$", f.read(), re.M))
    if not wanted:
        print("::error::asset check: no UPDATE_ASSET found in %s" % args.config_h)
        return 1
    if not staged:
        print("::error::asset check: no `copy <src> dist/<name>` lines found in %s"
              % args.workflow)
        return 1
    bad = False
    for a in wanted:
        ok = a in staged
        print("%-40s %s" % (a, "staged" if ok else "NOT STAGED"))
        if not ok:
            bad = True
            print("::error::asset check: UPDATE_ASSET \"%s\" in %s is not staged "
                  "into dist/ by %s (staged: %s). A device on that variant would "
                  "find no matching release asset and could never self-update."
                  % (a, args.config_h, args.workflow, ", ".join(sorted(staged))))
    return 1 if bad else 0


# Arduino_GFX's YCbCr tables (tools/patch_gfx_ycbcr.py). They are file-static,
# so the ELF names them _ZL<length><name>.
YCBCR_TABLES = ("Y2I16", "CR2R16", "CR2G16", "CB2G16", "CB2B16",
                "CLIPR", "CLIPG", "CLIPB", "CLIPRBE", "CLIPGBE", "CLIPBBE")
ESP8266_ENVS = "smalltv,smalltv_lean,smalltv_noupdate"
# ESP8266 memory map: DRAM is 0x3FFE8000-0x3FFFFFFF, the flash-mapped code and
# PROGMEM data (irom0) start at 0x40200000.
ESP8266_FLASH_BASE = 0x40200000


def cmd_ycbcr(args):
    pio_home = args.pio_home or os.environ.get("PLATFORMIO_CORE_DIR") \
        or os.path.join(os.path.expanduser("~"), ".platformio")
    nm = args.nm or os.path.join(pio_home, "packages", "toolchain-xtensa",
                                 "bin", "xtensa-lx106-elf-nm")
    sym = re.compile(r"^([0-9a-fA-F]+) ([0-9a-fA-F]+) \w _ZL\d+(%s)$"
                     % "|".join(YCBCR_TABLES))
    bad = []
    for name in args.envs.split(","):
        elf = os.path.join(args.build_dir, name, "firmware.elf")
        if not os.path.isfile(elf):
            bad.append("%s: %s is missing (build the env first)" % (name, elf))
            continue
        out = subprocess.run([nm, "-S", elf], check=True,
                             capture_output=True, text=True).stdout
        found = []
        for line in out.splitlines():
            m = sym.match(line.strip())
            if m:
                found.append((m.group(3), int(m.group(1), 16), int(m.group(2), 16)))
        if not found:
            # Nothing to look at means the check is blind (a library change
            # renamed or dropped the tables), not that all is well.
            bad.append("%s: no YCbCr table symbol in the ELF; the check cannot "
                       "see the tables. Look at tools/patch_gfx_ycbcr.py." % name)
            continue
        in_dram = [(t, a, s) for t, a, s in found if a < ESP8266_FLASH_BASE]
        flash = sum(s for t, a, s in found if a >= ESP8266_FLASH_BASE)
        dram = sum(s for t, a, s in in_dram)
        print("%-18s %2d tables, %5d B in flash, %5d B in DRAM"
              % (name, len(found), flash, dram))
        for t, a, s in in_dram:
            bad.append("%s: %s (%d B) is in DRAM at 0x%08x; the Arduino_GFX "
                       "patch (tools/patch_gfx_ycbcr.py) did not apply"
                       % (name, t, s, a))
    for b in bad:
        print("::error::ycbcr check: " + b)
    return 1 if bad else 0


# The sections PlatformIO adds up for its "RAM:" line on the ESP8266.
RAM_SECTIONS = (".data", ".rodata", ".bss")
ESP8266_DRAM = 0x14000
# One floor for all: lean and noupdate only leave code out of smalltv, so what
# grows them grows smalltv, which has the least left. Policy: 3.22.0 left
# 35,168 B on smalltv, 864 B above this. That is room for features (the
# calendar release, 3.20.0, took 200 B) and not for a 1 KB static buffer.
DEFAULT_MIN_LEFT = 34304


def cmd_ram(args):
    pio_home = args.pio_home or os.environ.get("PLATFORMIO_CORE_DIR") \
        or os.path.join(os.path.expanduser("~"), ".platformio")
    size = args.size or os.path.join(pio_home, "packages", "toolchain-xtensa",
                                     "bin", "xtensa-lx106-elf-size")
    bad = []
    for name in args.envs.split(","):
        elf = os.path.join(args.build_dir, name, "firmware.elf")
        if not os.path.isfile(elf):
            bad.append("%s: %s is missing (build the env first)" % (name, elf))
            continue
        out = subprocess.run([size, "-A", "-d", elf], check=True,
                             capture_output=True, text=True).stdout
        found = {m.group(1): int(m.group(2)) for m in
                 re.finditer(r"^(\.\S+)\s+(\d+)\s", out, re.M)}
        missing = [s for s in RAM_SECTIONS if s not in found]
        if missing:
            # A sum without them would be too low and pass.
            bad.append("%s: no %s section in the ELF; the check cannot see the "
                       "static RAM" % (name, ", ".join(missing)))
            continue
        used = sum(found[s] for s in RAM_SECTIONS)
        left = ESP8266_DRAM - used
        print("%-18s %5d B static RAM (%s), %5d B left"
              % (name, used, ", ".join("%s %d" % (s, found[s]) for s in RAM_SECTIONS), left))
        if left < args.min_left:
            bad.append("%s: %d B of static RAM leave %d B of the %d B DRAM, "
                       "need at least %d B" % (name, used, left, ESP8266_DRAM, args.min_left))
    print("minimum left: %d B" % args.min_left)
    for b in bad:
        print("::error::ram gate: " + b)
    return 1 if bad else 0


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = p.add_subparsers(dest="cmd", required=True)

    s = sub.add_parser("size", help="firmware.bin vs app slot")
    s.add_argument("--build-dir", default=".pio/build")
    s.add_argument("--min-free", type=int, default=DEFAULT_MIN_FREE)
    s.add_argument("--envs", help="comma separated; default: every env in platformio.ini")
    s.add_argument("--pio", default="pio")
    s.add_argument("--pio-home", help="PlatformIO core dir (default ~/.platformio)")
    s.add_argument("--allow-missing", action="store_true",
                   help="skip envs without a firmware.bin (local use)")
    s.set_defaults(fn=cmd_size)

    a = sub.add_parser("assets", help="UPDATE_ASSET names vs dist/ copy lines")
    a.add_argument("--config-h", default="src/config.h")
    a.add_argument("--workflow", default=".github/workflows/build.yml")
    a.set_defaults(fn=cmd_assets)

    y = sub.add_parser("ycbcr", help="Arduino_GFX YCbCr tables in flash, not DRAM")
    y.add_argument("--build-dir", default=".pio/build")
    y.add_argument("--envs", default=ESP8266_ENVS, help="comma separated ESP8266 envs")
    y.add_argument("--pio-home", help="PlatformIO core dir (default ~/.platformio)")
    y.add_argument("--nm", help="xtensa-lx106-elf-nm (default: from the PlatformIO toolchain)")
    y.set_defaults(fn=cmd_ycbcr)

    r = sub.add_parser("ram", help="static RAM of the ESP8266 images")
    r.add_argument("--build-dir", default=".pio/build")
    r.add_argument("--min-left", type=int, default=DEFAULT_MIN_LEFT)
    r.add_argument("--envs", default=ESP8266_ENVS, help="comma separated ESP8266 envs")
    r.add_argument("--pio-home", help="PlatformIO core dir (default ~/.platformio)")
    r.add_argument("--size", help="xtensa-lx106-elf-size (default: from the PlatformIO toolchain)")
    r.set_defaults(fn=cmd_ram)

    args = p.parse_args()
    sys.exit(args.fn(args))


if __name__ == "__main__":
    main()
