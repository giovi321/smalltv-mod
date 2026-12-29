#!/usr/bin/env python3
"""Measure release images and ESP8266 feature switches for the building guide.

The tag build uploads two JSON files. Docs renders them together, even
if main has since added or removed a profile.
"""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from ci_checks import RAM_SECTIONS

# The ESP32 platform's SIZEDATAREGEXP includes .noinit. ESP8266's does not.
ESP32_RAM = (".dram0.data", ".dram0.bss", ".noinit")


def measure(directory):
    image = directory / "firmware.bin"
    length = image.stat().st_size
    if not length:
        raise ValueError(f"{image} is empty")
    # GNU size on Ubuntu can read the ELF section headers for all three CPUs.
    listing = subprocess.check_output(["size", "-A", "-d", directory / "firmware.elf"],
                                      text=True)
    sections = {name: int(n) for name, n in re.findall(
        r"^(\.\S+)\s+(\d+)\s", listing, re.M)}
    keys = ESP32_RAM if ".dram0.data" in sections else RAM_SECTIONS
    missing = set(keys) - sections.keys()
    if missing:
        raise ValueError(f"{directory}: missing RAM sections {sorted(missing)}")
    return [length, sum(sections[key] for key in keys)]


def published_envs(workflow):
    # Same source of truth as the release asset check. Include the loader,
    # skip factory copies and CI-only environments.
    envs = []
    for src, dst in re.findall(r"^\s*copy\s+(\S+)\s+dist/(\S+)", workflow, re.M):
        if not dst.endswith(".bin") or dst.endswith(".factory.bin"):
            continue
        match = re.fullmatch(r"\.pio/build/([\w-]+)/firmware\.bin", src)
        if not match or match[1] in envs:
            raise ValueError(f"Check the staging line for {dst}")
        envs.append(match[1])
    if not {"smalltv", "smalltv_lean"}.issubset(envs):
        raise ValueError("Missing ESP8266 baseline in build.yml")
    return envs


def switches(config):
    flags = re.findall(r"^\s*#\s*ifndef\s+(WITH_\w+)\b", config, re.M)
    defined = set(re.findall(r"^\s*#\s*define\s+(WITH_\w+)\b", config, re.M))
    if not flags or len(set(flags)) != len(flags) or set(flags) != defined:
        raise ValueError("Check the WITH_* defaults in src/config.h")
    # The miner is already off in standard, so measure its removal from lean.
    return {flag: "smalltv_lean" if flag == "WITH_MINER" else "smalltv"
            for flag in flags}


def modules():
    results = []
    # Leave .pio/build (including any release images) untouched on local runs.
    with tempfile.TemporaryDirectory() as build:
        for flag, env in switches(Path("src/config.h").read_text()).items():
            options = dict(os.environ, PLATFORMIO_BUILD_DIR=build,
                           PLATFORMIO_BUILD_FLAGS=f"-D{flag}=0")
            print(f"Building {env} without {flag}", file=sys.stderr, flush=True)
            subprocess.run(["pio", "run", "-e", env], check=True,
                           env=options, stdout=sys.stderr)
            results.append([flag, env, *measure(Path(build) / env)])
    return results


def render(tag, images, modules):
    # The artifact only supplies identifiers and numbers. Only this script
    # supplies Markdown, including on a later deploy from a newer main.
    if not re.fullmatch(r"v[0-9][A-Za-z0-9._-]*", tag) or not images or not modules:
        raise ValueError("Missing release tag or measurements")
    for rows in (images, modules):
        if len({row[0] for row in rows}) != len(rows):
            raise ValueError("Duplicate measurement")
        for row in rows:
            if not re.fullmatch(r"[A-Za-z0-9_-]+", row[0]) or not all(
                    type(n) is int and n > 0 for n in row[-2:]):
                raise ValueError("Invalid measurement")

    lines = [f"**Published images for {tag}**", "",
             "| PlatformIO environment | Image (bytes) | Static RAM (bytes) |",
             "| --- | ---: | ---: |"]
    bases = {}
    for env, flash, ram in images:
        bases[env] = flash, ram
        lines.append(f"| `{env}` | {flash:,} | {ram:,} |")
    lines += ["", "**ESP8266 with one module disabled**", "",
              "| Build flag | Baseline | Image (bytes) | Static RAM (bytes) | Flash saved (bytes) | Static RAM saved (bytes) |",
              "| --- | --- | ---: | ---: | ---: | ---: |"]
    for flag, env, flash, ram in modules:
        base_flash, base_ram = bases[env]
        lines.append(f"| `{flag}=0` | `{env}` | {flash:,} | {ram:,} "
                     f"| {base_flash - flash:,} | {base_ram - ram:,} |")
    return "\n".join(lines) + "\n"


def docs(tag, directory):
    images = json.loads((directory / "size-images/images.json").read_text())
    disabled = json.loads((directory / "size-modules/modules.json").read_text())
    report = render(tag, images, disabled)
    guide = Path("docs/src/content/docs/reference/building.md")
    page = guide.read_text()
    marker = "<!-- release-sizes -->"
    if page.count(marker) != 1:
        raise ValueError("Expected one release-sizes marker")
    Path("docs/public/firmware-sizes.md").write_text(report)
    link = "[Download the tables as Markdown](/smalltv-mod/firmware-sizes.md)"
    guide.write_text(page.replace(marker, report + "\n" + link))


if __name__ == "__main__":
    if sys.argv[1:] == ["images"]:
        envs = published_envs(Path(".github/workflows/build.yml").read_text())
        print(json.dumps([[e, *measure(Path(".pio/build") / e)] for e in envs]))
    elif sys.argv[1:] == ["modules"]:
        print(json.dumps(modules()))
    elif len(sys.argv) == 4 and sys.argv[1] == "docs":
        docs(sys.argv[2], Path(sys.argv[3]))
    else:
        sys.exit("Usage: release_sizes.py images | modules | docs TAG ARTIFACT_DIR")
