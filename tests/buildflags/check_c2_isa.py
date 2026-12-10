#!/usr/bin/env python3
"""Checks that the ESP32-C2 image has no atomic instructions.

    python3 tests/buildflags/check_c2_isa.py [firmware.elf]
        (default .pio/build/smalltv_c2/firmware.elf)

The ESP32-C2 core (RV32IMC) has no "A" extension. An image that holds
amoadd.w, lr.w, sc.w and the like stops at boot with "Illegal instruction".
Two things are checked, both on the linked ELF, so nothing a library or the
toolchain brings in can pass unseen:

  1. The disassembly of the code sections has no A-extension instruction
     (amo*.w/d, lr.w/d, sc.w/d). Each hit is printed with its function.
  2. Tag_RISCV_arch (readelf -A) names no atomic extension (a, g, zaamo,
     zalrsc, zacas). One object file built for RV32GC is enough to put it
     there, even an empty one, and the linker merges it into the ELF.

The RISC-V tools come from the PlatformIO package toolchain-riscv32-esp, in
$PLATFORMIO_CORE_DIR or ~/.platformio. A missing tool or image is a failure.
If the disassembly shows fewer than MIN_INSTRUCTIONS lines of code the check
fails too: it would see nothing, and "no atomics" would mean nothing.

For tests: --objdump FILE --readelf FILE read the two tool outputs from files
instead of running the tools on an image.

Exit 0 when the image is clean, 1 when it is not, and a message when a tool or
the image is missing.
"""
import argparse
import os
import re
import subprocess
import sys

DEFAULT_ELF = ".pio/build/smalltv_c2/firmware.elf"
PACKAGE = "toolchain-riscv32-esp"
PREFIX = "riscv32-esp-elf-"
# The C2 image holds ~430,000 instruction lines; a few thousand would be a
# disassembly of the wrong thing.
MIN_INSTRUCTIONS = 100000

ATOMIC = re.compile(r"^(amo[a-z]+|lr|sc)\.[wd](\.(aq|rl|aqrl))?$")
SECTION = re.compile(r"^Disassembly of section (.*):$")
FUNCTION = re.compile(r"^[0-9a-f]+ <(.*)>:$")
ARCH = re.compile(r'Tag_RISCV_arch:\s*"([^"]*)"')


def find_tool(name, core_dir=None):
    """Path of a tool of the PlatformIO RISC-V toolchain; exits when it is not there."""
    core_dir = core_dir or os.environ.get("PLATFORMIO_CORE_DIR") or os.path.join(os.path.expanduser("~"), ".platformio")
    bin_dir = os.path.join(core_dir, "packages", PACKAGE, "bin")
    for suffix in ("", ".exe"):
        path = os.path.join(bin_dir, PREFIX + name + suffix)
        if os.path.isfile(path):
            return path
    raise SystemExit("FAIL: %s%s not found in %s (is %s installed? build smalltv_c2 first)"
                     % (PREFIX, name, bin_dir, PACKAGE))


def find_atomics(lines):
    """(hits, instruction count) of `objdump -d` text.

    A hit is (section, function, address, mnemonic). An instruction line is
    "address:<TAB>bytes<TAB>mnemonic<TAB>operands"."""
    hits = []
    instructions = 0
    section = function = ""
    for line in lines:
        line = line.rstrip("\n")
        match = SECTION.match(line)
        if match:
            section = match.group(1)
            continue
        match = FUNCTION.match(line)
        if match:
            function = match.group(1)
            continue
        fields = line.split("\t")
        if len(fields) < 3:
            continue
        instructions += 1
        mnemonic = fields[2].split()[0] if fields[2].split() else ""
        if ATOMIC.match(mnemonic):
            hits.append((section, function, fields[0].rstrip(":").strip(), mnemonic))
    return hits, instructions


def atomic_extensions(arch):
    """The atomic extensions named by an architecture string, e.g. 'rv32i2p1_m2p0_a2p1_zaamo1p0'."""
    found = []
    head, *rest = arch.split("_")
    # The first part is "rv32" or "rv64" and single-letter extensions, with or
    # without versions: rv32imac, rv32i2p1.
    for letter in re.findall(r"([a-z])(?:\d+p\d+)?", re.sub(r"^rv(32|64)", "", head)):
        if letter in ("a", "g"):
            found.append(letter)
    for part in rest:
        if re.match(r"^a(\d+p\d+)?$", part):
            found.append("a")
        elif re.match(r"^z(aamo|alrsc|acas)", part):
            found.append(re.match(r"^z[a-z]+", part).group(0))
    return found


def check(objdump_lines, readelf_text, min_instructions=MIN_INSTRUCTIONS):
    """The list of problems (empty: the image has no atomics)."""
    problems = []
    hits, instructions = find_atomics(objdump_lines)
    if instructions < min_instructions:
        problems.append("only %d instruction lines in the disassembly (want at least %d): the check sees no code"
                        % (instructions, min_instructions))
    for section, function, address, mnemonic in hits:
        problems.append("atomic instruction %s at %s in function %s (section %s)" % (mnemonic, address, function, section))
    match = ARCH.search(readelf_text)
    if not match:
        problems.append("no Tag_RISCV_arch in the readelf -A output: the architecture cannot be checked")
    else:
        extensions = atomic_extensions(match.group(1))
        if extensions:
            problems.append("Tag_RISCV_arch \"%s\" names an atomic extension (%s): an object file was built for RV32GC"
                            % (match.group(1), ", ".join(extensions)))
    return problems


def run_tool(name, *args):
    return subprocess.Popen([find_tool(name), *args], stdout=subprocess.PIPE, text=True, errors="replace")


def main(argv):
    parser = argparse.ArgumentParser(description="Fail when the ESP32-C2 image has atomic instructions.")
    parser.add_argument("elf", nargs="?", default=DEFAULT_ELF)
    parser.add_argument("--objdump", help="read `objdump -d -C` text from this file (for tests)")
    parser.add_argument("--readelf", help="read `readelf -A` text from this file (for tests)")
    parser.add_argument("--min-instructions", type=int, default=MIN_INSTRUCTIONS)
    args = parser.parse_args(argv[1:])
    if bool(args.objdump) != bool(args.readelf):
        raise SystemExit("FAIL: --objdump and --readelf go together")
    if args.objdump:
        with open(args.objdump, encoding="utf-8") as f:
            objdump_lines = f.read().splitlines()
        with open(args.readelf, encoding="utf-8") as f:
            readelf_text = f.read()
        name = args.objdump
    else:
        if not os.path.isfile(args.elf):
            raise SystemExit("FAIL: %s is missing (build the smalltv_c2 env first)" % args.elf)
        name = args.elf
        readelf = run_tool("readelf", "-A", args.elf)
        readelf_text = readelf.communicate()[0]
        if readelf.returncode:
            raise SystemExit("FAIL: readelf -A %s failed" % args.elf)
        objdump = run_tool("objdump", "-d", "-C", args.elf)
        objdump_lines = list(objdump.stdout)
        objdump.stdout.close()
        if objdump.wait():
            raise SystemExit("FAIL: objdump -d %s failed" % args.elf)
    problems = check(objdump_lines, readelf_text, args.min_instructions)
    hits, instructions = find_atomics(objdump_lines)
    print("%s: %d instruction lines, %d atomic" % (name, instructions, len(hits)))
    match = ARCH.search(readelf_text)
    print("Tag_RISCV_arch: %s" % (match.group(1) if match else "(none)"))
    for problem in problems:
        print("::error::" + problem)
    if not problems:
        print("no atomic instructions, no atomic extension in the attribute")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
