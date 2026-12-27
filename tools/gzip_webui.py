#!/usr/bin/env python3
"""Regenerate src/webui.h from src/webui.html, and src/rainmap_js.h from
src/rainmap.js (the rain map builder, served on its own at /rainmap.js).

The web UI ships as a gzip-compressed byte array in PROGMEM and is served with
`Content-Encoding: gzip` (see handleRoot in src/WebPortal.cpp). src/webui.html
and src/rainmap.js are the source of truth: edit them, then rerun:

    python tools/gzip_webui.py

For smaller headers, install the optional zopfli package pinned in
tools/requirements.txt with `python -m pip install -r tools/requirements.txt`.
Without it the script uses standard-library gzip. --check needs only the
standard library. With the same compressor, output is deterministic, so
re-running without changes leaves the headers untouched on the same machine.
Another zlib build (zlib-ng, say) can compress to other bytes, so CI runs
`python tools/gzip_webui.py --check`, which compares what each header
decompresses to with its source instead.
"""
import gzip
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent

# source, generated header, array name, what the array is
FILES = [
    ("webui.html", "webui.h", "WEBUI_HTML_GZ",
     "Gzip-compressed single-page config UI, served from PROGMEM with\n"
     "// `Content-Encoding: gzip` by handleRoot in WebPortal.cpp."),
    ("rainmap.js", "rainmap_js.h", "RAINMAP_JS_GZ",
     "Gzip-compressed rain map builder, served at /rainmap.js by\n"
     "// rainMapWebScript() in features/rain/RainMapWeb.cpp, only on a board with\n"
     "// the map, so the others do not carry it."),
]

HEADER = """\
// GENERATED FILE -- do not edit by hand.
// Produced by tools/gzip_webui.py from src/{src} (the source of truth).
// Regenerate after editing it:  python tools/gzip_webui.py
//
// {what}
#pragma once
#include <Arduino.h>

static const uint8_t {name}[] PROGMEM = {{
"""


def source(src: str) -> bytes:
    # The repo stores LF; a Windows checkout with core.autocrlf has CRLF.
    return (ROOT / "src" / src).read_bytes().replace(b"\r\n", b"\n")


def check() -> int:
    bad = 0
    for src, out, _, _ in FILES:
        body = (ROOT / "src" / out).read_text(encoding="utf-8").split("PROGMEM = {", 1)[1]
        blob = bytes(int(b, 16) for b in re.findall(r"0x([0-9a-f]{2})", body))
        if gzip.decompress(blob) == source(src):
            print(f"{out} matches {src}")
        else:
            print(f"{out} is out of date: run python tools/gzip_webui.py")
            bad = 1
    return bad


def main() -> None:
    try:
        from zopfli.gzip import compress
    except ImportError:
        print("zopfli not installed, using standard gzip (larger headers)", file=sys.stderr)

        def compress(data: bytes) -> bytes:
            return gzip.compress(data, compresslevel=9, mtime=0)

    for src, out, name, what in FILES:
        raw = source(src)
        blob = compress(raw)
        lines = [HEADER.format(src=src, what=what, name=name)]
        for i in range(0, len(blob), 16):
            chunk = blob[i:i + 16]
            lines.append("  " + ", ".join(f"0x{b:02x}" for b in chunk) + ",\n")
        lines.append("};\n")
        lines.append(f"static const size_t {name}_LEN = sizeof({name});\n")
        (ROOT / "src" / out).write_text("".join(lines), encoding="utf-8", newline="\n")
        print(f"{src}: {len(raw)} B -> gzip {len(blob)} B "
              f"({100 * len(blob) / len(raw):.1f}%) -> {out}")


if __name__ == "__main__":
    if sys.argv[1:] == ["--check"]:
        sys.exit(check())
    main()
