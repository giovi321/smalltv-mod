"""The build options for forks are set only where they are meant to be.

platformio.ini: the env that builds with the GitHub update off (so CI builds
that code path), and no other env with an option set. .github/workflows/
build.yml: the build step builds that env and the image check runs after it.
tests/buildflags/check_images.py: sees the download code in an image that has
it and its absence in one that has not (a check that could not see both
would prove nothing).
platformio.ini [env:smalltv_c2] and tools/c2_link_rv32imc.py: the C2 image is
built, linked and assembled for RV32IMC (it has no atomic instructions).
tests/buildflags/check_c2_isa.py: sees an atomic instruction, and an atomic
extension in the architecture attribute, in a C2 image that has them, and
passes one that has not.
"""
import importlib.util
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CHECK = ROOT / "tests" / "buildflags" / "check_images.py"
CHECK_ISA = ROOT / "tests" / "buildflags" / "check_c2_isa.py"
MARKERS = (b"server reported no update", b"not enough heap even at boot")


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


def envs():
    """{env name: its section text} of platformio.ini."""
    text = read("platformio.ini")
    return {m.group(1): m.group(2) for m in re.finditer(r"^\[env:([^\]]+)\]\n(.*?)(?=^\[|\Z)", text, re.S | re.M)}


def flags(section):
    """The -D flags of a section, comments removed."""
    lines = [l.split(";")[0] for l in section.splitlines()]
    return set(re.findall(r"-D\s*([^\s]+)", "\n".join(lines)))


class EnvTest(unittest.TestCase):
    def test_noupdate_env_extends_the_standard_image(self):
        section = envs()["smalltv_noupdate"]
        self.assertRegex(section, r"(?m)^extends\s*=\s*env:smalltv\s*$")
        # The parent's flags are interpolated, so this image cannot drift from it.
        self.assertIn("${env:smalltv.build_flags}", section)
        self.assertEqual(flags(section), {"FW_NO_GITHUB_UPDATE"})

    def test_esp8266_images_keep_the_32_kb_flash_cache(self):
        # A PIO_FRAMEWORK_ARDUINO_MMU_* option halves the flash cache for the
        # whole image, and theme clocks then draw at about half their frame
        # rate (#285). The second heap (src/IramHeap.h) stays off until that
        # cost is won back.
        for name, section in envs().items():
            for flag in flags(section):
                self.assertFalse(flag.startswith("PIO_FRAMEWORK_ARDUINO_MMU_"), "%s: %s" % (name, flag))

    def test_no_other_env_sets_a_fork_option(self):
        for name, section in envs().items():
            if name == "smalltv_noupdate":
                continue
            got = " ".join(flags(section))
            self.assertNotIn("FW_NO_GITHUB_UPDATE", got, name)
            self.assertNotIn("FW_VERSION_SUFFIX", got, name)

    def test_ci_builds_every_env(self):
        run = re.search(r"(?m)^\s*run: pio run (.*)$", read(".github/workflows/build.yml"))
        self.assertTrue(run, "no pio run line in the build step")
        built = set(re.findall(r"-e\s+(\S+)", run.group(1)))
        self.assertEqual(built, set(envs()))

    def test_ci_checks_the_images_after_the_build(self):
        text = read(".github/workflows/build.yml")
        self.assertIn("python3 tests/buildflags/check_images.py", text)
        self.assertLess(text.index("run: pio run"), text.index("tests/buildflags/check_images.py"))
        self.assertIn("sh tests/buildflags/run.sh", text)

    def test_ci_checks_the_c2_image_for_atomics_after_the_build(self):
        text = read(".github/workflows/build.yml")
        self.assertRegex(text, r"(?m)^\s*run: python3 tests/buildflags/check_c2_isa\.py\s*$")
        self.assertLess(text.index("run: pio run"), text.index("tests/buildflags/check_c2_isa.py"))

    def test_c2_check_reads_the_c2_image_by_default(self):
        # The CI step passes no argument, so the default has to be the C2 image.
        self.assertIn('DEFAULT_ELF = ".pio/build/smalltv_c2/firmware.elf"', read("tests/buildflags/check_c2_isa.py"))

    def test_noupdate_image_is_not_a_release_asset(self):
        # The image is built and size-checked, never published: no staging
        # line, so a release has no file a device could update itself to.
        self.assertNotIn("smalltv_noupdate", read(".github/workflows/build.yml").split("- name: Stage artifacts")[1]
                         .split("- name: Check image headroom")[0])


C2_FLAGS = ["-march=rv32imc_zicsr_zifencei", "-mabi=ilp32"]
C2_SCRIPT = "tools/c2_link_rv32imc.py"


def uncommented(section):
    """A section's text with the ; comments removed."""
    return "\n".join(l.split(";")[0] for l in section.splitlines())


class FakeEnv:
    """Stands in for the SCons environment: records what Append() gets."""

    def __init__(self):
        self.vars = {}

    def Append(self, **kw):
        for key, values in kw.items():
            self.vars.setdefault(key, []).extend(values)


def run_c2_script():
    env = FakeEnv()
    source = read(C2_SCRIPT)
    exec(compile(source, C2_SCRIPT, "exec"), {"Import": lambda name: None, "env": env})
    return env.vars


class C2Rv32imcTest(unittest.TestCase):
    """The ESP32-C2 has no atomic (A) extension, so the whole image is built
    and linked for RV32IMC: compile flags, link flags, assembler flags."""

    def test_c2_env_compiles_for_rv32imc(self):
        text = uncommented(envs()["smalltv_c2"])
        for flag in C2_FLAGS:
            self.assertRegex(text, r"(?m)^\s*" + re.escape(flag) + r"\s*$", flag)

    def test_c2_env_runs_the_flag_script_before_the_build_script(self):
        # "pre:", not "post:": PlatformIO clones the environment for every
        # library while the platform script runs (BuildProgram), before any
        # post: script. A flag added in a post: script reaches the link, but
        # not the compile or assembler step of a library such as libsodium.
        text = uncommented(envs()["smalltv_c2"])
        self.assertRegex(text, r"(?m)^extra_scripts\s*=\s*pre:" + re.escape(C2_SCRIPT) + r"\s*$")
        self.assertTrue((ROOT / C2_SCRIPT).is_file())

    def test_no_other_env_sets_the_flags(self):
        for name, section in envs().items():
            if name == "smalltv_c2":
                continue
            text = uncommented(section)
            self.assertNotIn("-march", text, name)
            self.assertNotIn("-mabi", text, name)
            self.assertNotIn("c2_link_rv32imc", text, name)

    def test_script_adds_exactly_the_two_flags_to_the_link(self):
        self.assertEqual(run_c2_script()["LINKFLAGS"], C2_FLAGS)

    def test_script_adds_exactly_the_two_flags_to_the_assembler(self):
        # The .S files go through the assembler step ("-x assembler-with-cpp"),
        # which build_flags do not reach. An empty one (libsodium's x86
        # salsa20_xmm6-asm.S) still leaves a Tag_RISCV_arch with the A
        # extension in the object file, and the linker merges it into the ELF.
        # ASFLAGS only: SCons starts ASPPFLAGS (the .S command) with "$ASFLAGS",
        # and the framework script appends to it, so a second copy in
        # ASPPFLAGS would only put the flags on the command twice.
        self.assertEqual(run_c2_script()["ASFLAGS"], C2_FLAGS)

    def test_script_sets_nothing_else(self):
        self.assertEqual(sorted(run_c2_script()), ["ASFLAGS", "LINKFLAGS"])

    def test_sdc2_env_is_the_c2_build_with_its_own_pins(self):
        # The second ESP8684 board (#173) runs on the rev v2.0 chip that stops
        # on atomics, so it must inherit the RV32IMC flags and the flag script,
        # not restate them; its only own flag picks the pins and update asset.
        section = envs()["smalltv_c2_sdc2"]
        self.assertRegex(section, r"(?m)^extends\s*=\s*env:smalltv_c2\s*$")
        self.assertIn("${env:smalltv_c2.build_flags}", section)
        self.assertEqual(flags(section), {"SMALLTV_C2_SDC2"})
        self.assertNotRegex(uncommented(section), r"(?m)^(extra_scripts|custom_sdkconfig)\s*=")

    def test_ci_checks_the_sdc2_image_for_atomics(self):
        text = read(".github/workflows/build.yml")
        self.assertIn("run: python3 tests/buildflags/check_c2_isa.py .pio/build/smalltv_c2_sdc2/firmware.elf", text)


ASSERT_LINE = "CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_SILENT=y"


def sdkconfig_lines(section):
    """The lines of a section's custom_sdkconfig list, comments removed."""
    lines = uncommented(section).splitlines()
    out = []
    inside = False
    for line in lines:
        if re.match(r"^custom_sdkconfig\s*=", line):
            inside = True
            continue
        if inside and not line.strip():
            continue  # a comment line or a blank line inside the list
        if inside and re.match(r"^\s+\S", line):
            out.append(line.strip())
        elif inside:
            inside = False
    return out


class AssertSilentTest(unittest.TestCase):
    """A failed assert() in the IDF libraries aborts without its text.

    The two envs with their own custom_sdkconfig set the option; the three that
    extend them inherit it, so the five ESP32-family images cannot drift."""

    OWN = ("smalltv_c2", "smalltv_esp32")
    CHILDREN = ("smalltv_c2_sdc2", "smalltv_esp32_wg", "smalltv_esp32_8mb")

    def test_the_envs_with_their_own_list_set_the_option(self):
        for name in self.OWN:
            lines = sdkconfig_lines(envs()[name])
            self.assertEqual(lines.count(ASSERT_LINE), 1, name)

    def test_the_option_is_not_switched_off_anywhere(self):
        for name, section in envs().items():
            lines = sdkconfig_lines(section)
            self.assertNotIn("CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_SILENT=n", lines, name)
            self.assertNotIn("CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_ENABLE=y", lines, name)

    def test_the_other_envs_do_not_set_it(self):
        for name, section in envs().items():
            if name in self.OWN:
                continue
            self.assertNotIn("ASSERTIONS_SILENT", uncommented(section), name)

    def test_the_child_envs_inherit_the_list(self):
        for name in self.CHILDREN:
            section = envs()[name]
            self.assertEqual(sdkconfig_lines(section), [], name)
            self.assertNotRegex(uncommented(section), r"(?m)^custom_sdkconfig\s*=", name)
        self.assertRegex(envs()["smalltv_c2_sdc2"], r"(?m)^extends\s*=\s*env:smalltv_c2\s*$")
        self.assertRegex(envs()["smalltv_esp32_wg"], r"(?m)^extends\s*=\s*env:smalltv_esp32\s*$")
        self.assertRegex(envs()["smalltv_esp32_8mb"], r"(?m)^extends\s*=\s*env:smalltv_esp32\s*$")

    def test_the_pro_env_adds_only_its_own_flags(self):
        # The SmallTV Pro is the classic ESP32 build with another flash size,
        # partition table and pin map, and the WireGuard client. The shared
        # flags and libraries are interpolated, not restated.
        section = envs()["smalltv_esp32_8mb"]
        self.assertIn("${env:smalltv_esp32.build_flags}", section)
        self.assertIn("${env:smalltv_esp32.lib_deps}", section)
        self.assertEqual(flags(section), {
            "SMALLTV_ESP32_PRO", "SMALLTV_WIREGUARD=1",
            "CONFIG_WIREGUARD_MAX_PEERS=1", "CONFIG_WIREGUARD_MAX_SRC_IPS=5"})
        self.assertRegex(section, r"(?m)^board_build\.flash_size\s*=\s*8MB\s*$")
        self.assertRegex(section, r"(?m)^board_build\.partitions\s*=\s*partitions/smalltv_8mb_ota\.csv\s*$")

    def test_the_helper_reads_a_list_and_ignores_comments(self):
        section = "custom_sdkconfig =\n\tCONFIG_A=y\n\t; CONFIG_B=y\n\tCONFIG_C=n ; note\n\nother = 1\n"
        self.assertEqual(sdkconfig_lines(section), ["CONFIG_A=y", "CONFIG_C=n"])


class CheckImagesTest(unittest.TestCase):
    def build_dir(self, tmp, standard, noupdate):
        for name, content in (("smalltv", standard), ("smalltv_noupdate", noupdate)):
            folder = Path(tmp) / name
            folder.mkdir()
            (folder / "firmware.bin").write_bytes(b"\x00junk\x00" + content + b"\x00more\x00")
        return tmp

    def run_check(self, tmp):
        return subprocess.run([sys.executable, "-I", str(CHECK), tmp], capture_output=True, text=True)

    def test_good_pair_passes(self):
        with tempfile.TemporaryDirectory() as tmp:
            run = self.run_check(self.build_dir(tmp, b"\x00".join(MARKERS), b"nothing of the kind"))
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_download_code_in_the_noupdate_image_fails(self):
        for marker in MARKERS:
            with tempfile.TemporaryDirectory() as tmp:
                run = self.run_check(self.build_dir(tmp, b"\x00".join(MARKERS), b"xx" + marker + b"xx"))
            self.assertNotEqual(run.returncode, 0, marker)
            self.assertIn(marker.decode(), run.stdout + run.stderr)

    def test_standard_image_without_the_code_fails(self):
        # The markers moved or were renamed: the check must say so, not pass
        # on an image where it can no longer see anything.
        for missing in MARKERS:
            have = b"\x00".join(m for m in MARKERS if m != missing)
            with tempfile.TemporaryDirectory() as tmp:
                run = self.run_check(self.build_dir(tmp, have, b"nothing of the kind"))
            self.assertNotEqual(run.returncode, 0, missing)
            self.assertIn(missing.decode(), run.stdout + run.stderr)

    def test_missing_image_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertNotEqual(self.run_check(tmp).returncode, 0)

    def test_markers_are_in_the_source(self):
        # The markers must be literals of the download code, or the check proves nothing.
        source = read("src/OtaUpdate.cpp")
        for marker in MARKERS:
            self.assertIn(marker.decode(), source)


def load_check_isa():
    spec = importlib.util.spec_from_file_location("check_c2_isa", CHECK_ISA)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def objdump_text(*instructions):
    """What `objdump -d -C` prints for one function: (mnemonic, operands)."""
    lines = [
        "firmware.elf:     file format elf32-littleriscv",
        "",
        "",
        "Disassembly of section .flash.text:",
        "",
        "42000020 <app_main()>:",
        "42000020:\t1141                \taddi\tsp,sp,-16",
        "42000022:\tc606                \tsw\tra,12(sp)",
    ]
    address = 0x42000024
    for mnemonic, operands in instructions:
        lines.append("%x:\t00b6252f          \t%s\t%s" % (address, mnemonic, operands))
        address += 4
    lines += ["%x:\t8082                \tret" % address, ""]
    return "\n".join(lines)


def readelf_text(arch):
    return "\n".join([
        "Attribute Section: riscv",
        "File Attributes",
        "  Tag_RISCV_stack_align: 16-bytes",
        '  Tag_RISCV_arch: "%s"' % arch,
        "",
    ])


GOOD_ARCH = "rv32i2p1_m2p0_c2p0_zicsr2p0_zifencei2p0_zmmul1p0"
ATOMIC_INSTRUCTIONS = (
    ("amoadd.w", "a0,a1,(a2)"),
    ("amoadd.w.aqrl", "a0,a1,(a2)"),
    ("amoswap.w.aq", "a0,a1,(a2)"),
    ("amoor.w.rl", "a0,a1,(a2)"),
    ("amomaxu.w", "a0,a1,(a2)"),
    ("lr.w", "a3,(a2)"),
    ("lr.w.aqrl", "a3,(a2)"),
    ("sc.w", "a4,a3,(a2)"),
    ("sc.w.rl", "a4,a3,(a2)"),
)
ATOMIC_ARCHS = (
    "rv32i2p1_m2p0_a2p1_c2p0_zicsr2p0",
    "rv32i2p1_m2p0_c2p0_zaamo1p0_zicsr2p0",
    "rv32i2p1_m2p0_c2p0_zalrsc1p0_zicsr2p0",
    "rv32i2p1_m2p0_a2p1_f2p2_d2p2_c2p0_zicsr2p0_zaamo1p0_zalrsc1p0",
    "rv32imac",
    "rv32gc",
)


class CheckC2IsaTest(unittest.TestCase):
    """tests/buildflags/check_c2_isa.py on canned objdump and readelf text.

    The check has to see an atomic instruction of every kind and an atomic
    extension in the attribute, and it has to pass an image with neither
    (a check that could not see both would prove nothing)."""

    @classmethod
    def setUpClass(cls):
        cls.isa = load_check_isa()

    def check(self, objdump, readelf, min_instructions=1):
        return self.isa.check(objdump.splitlines(), readelf, min_instructions)

    def test_good_image_passes(self):
        problems = self.check(objdump_text(("add", "a0,a0,a1"), ("lw", "a2,0(a3)")), readelf_text(GOOD_ARCH))
        self.assertEqual(problems, [])

    def test_every_atomic_instruction_kind_fails_and_names_the_function(self):
        for mnemonic, operands in ATOMIC_INSTRUCTIONS:
            problems = self.check(objdump_text(("add", "a0,a0,a1"), (mnemonic, operands)), readelf_text(GOOD_ARCH))
            self.assertEqual(len(problems), 1, mnemonic)
            self.assertIn(mnemonic, problems[0])
            self.assertIn("app_main()", problems[0])
            self.assertIn("42000028", problems[0])

    def test_two_atomic_instructions_are_two_problems(self):
        problems = self.check(objdump_text(("lr.w", "a3,(a2)"), ("sc.w", "a4,a3,(a2)")), readelf_text(GOOD_ARCH))
        self.assertEqual(len(problems), 2)

    def test_words_that_only_look_like_atomics_pass(self):
        # An atomic's name in the operands or a comment, and mnemonics that
        # only begin like one (no width, or a width no atomic has).
        problems = self.check(
            objdump_text(("ecall", ""), ("sw", "a0,0(a1)"), ("jal", "ra,42000100 <lr.w_helper>"),
                         ("li", "a0,0 # amoadd.w"), ("sext.w", "a0,a1"), ("scall", ""),
                         ("amoadd", "a0,a1"), ("lr.h", "a0,(a1)")),
            readelf_text(GOOD_ARCH))
        self.assertEqual(problems, [])

    def test_atomic_extension_in_the_attribute_fails(self):
        for arch in ATOMIC_ARCHS:
            problems = self.check(objdump_text(("add", "a0,a0,a1")), readelf_text(arch))
            self.assertEqual(len(problems), 1, arch)
            self.assertIn("Tag_RISCV_arch", problems[0])
            self.assertIn(arch, problems[0])

    def test_no_attribute_fails(self):
        # No Tag_RISCV_arch to read: the check sees nothing, so it must not pass.
        problems = self.check(objdump_text(("add", "a0,a0,a1")), "Attribute Section: riscv\n")
        self.assertEqual(len(problems), 1)
        self.assertIn("Tag_RISCV_arch", problems[0])

    def test_attribute_and_instruction_problems_are_both_reported(self):
        problems = self.check(objdump_text(("lr.w", "a3,(a2)")), readelf_text(ATOMIC_ARCHS[0]))
        self.assertEqual(len(problems), 2)

    def test_too_little_code_fails(self):
        # An objdump that shows (almost) no code would pass anything.
        problems = self.check(objdump_text(("add", "a0,a0,a1")), readelf_text(GOOD_ARCH), min_instructions=100)
        self.assertEqual(len(problems), 1)
        self.assertIn("instruction", problems[0])

    def test_tool_missing_fails_loudly(self):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(SystemExit) as raised:
                self.isa.find_tool("objdump", tmp)
            self.assertIn("toolchain-riscv32-esp", str(raised.exception))
            self.assertIn("objdump", str(raised.exception))

    def test_tool_is_found_in_the_platformio_packages(self):
        with tempfile.TemporaryDirectory() as tmp:
            bin_dir = Path(tmp) / "packages" / "toolchain-riscv32-esp" / "bin"
            bin_dir.mkdir(parents=True)
            for name in ("riscv32-esp-elf-objdump", "riscv32-esp-elf-objdump.exe"):
                (bin_dir / name).write_bytes(b"")
            self.assertTrue(Path(self.isa.find_tool("objdump", tmp)).name.startswith("riscv32-esp-elf-objdump"))

    def run_cli(self, *args, **env):
        return subprocess.run([sys.executable, "-I", str(CHECK_ISA), *args], capture_output=True, text=True,
                              env={"PATH": "", **env})

    def test_cli_on_canned_text(self):
        with tempfile.TemporaryDirectory() as tmp:
            good = Path(tmp) / "good.dis"
            bad = Path(tmp) / "bad.dis"
            arch_good = Path(tmp) / "good.attr"
            arch_bad = Path(tmp) / "bad.attr"
            good.write_text(objdump_text(("add", "a0,a0,a1")))
            bad.write_text(objdump_text(("amoadd.w.aqrl", "a0,a1,(a2)")))
            arch_good.write_text(readelf_text(GOOD_ARCH))
            arch_bad.write_text(readelf_text(ATOMIC_ARCHS[0]))
            common = ["--min-instructions", "1"]
            run = self.run_cli("--objdump", str(good), "--readelf", str(arch_good), *common)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            for objdump, readelf, text in ((bad, arch_good, "amoadd.w.aqrl"), (good, arch_bad, "Tag_RISCV_arch")):
                run = self.run_cli("--objdump", str(objdump), "--readelf", str(readelf), *common)
                self.assertEqual(run.returncode, 1, run.stdout + run.stderr)
                self.assertIn("::error::", run.stdout)
                self.assertIn(text, run.stdout)

    def test_cli_without_the_image_or_the_tools_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            run = self.run_cli(str(Path(tmp) / "firmware.elf"), PLATFORMIO_CORE_DIR=tmp)
            self.assertNotEqual(run.returncode, 0)
            self.assertIn("firmware.elf", run.stdout + run.stderr)
            elf = Path(tmp) / "firmware.elf"
            elf.write_bytes(b"\x7fELF")
            run = self.run_cli(str(elf), PLATFORMIO_CORE_DIR=tmp)
            self.assertNotEqual(run.returncode, 0)
            self.assertIn("toolchain-riscv32-esp", run.stdout + run.stderr)


class RamGateTest(unittest.TestCase):
    """tools/ci_checks.py ram, with a stand-in that prints like `size -A -d`."""

    def run_gate(self, sections, *args, elf=True):
        with tempfile.TemporaryDirectory() as tmp:
            size = Path(tmp) / "size"
            rows = "".join("%s %d 1073610752\n" % s for s in sections)
            size.write_text("#!/bin/sh\ncat <<'END'\nsection size addr\n%sEND\n" % rows)
            size.chmod(0o755)
            if elf:
                (Path(tmp) / "smalltv").mkdir()
                (Path(tmp) / "smalltv" / "firmware.elf").touch()
            return subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "ci_checks.py"), "ram", "--envs", "smalltv",
                                   "--build-dir", tmp, "--size", str(size), *args], capture_output=True, text=True)

    def assert_fails(self, run, text):
        self.assertEqual(run.returncode, 1, run.stdout + run.stderr)
        self.assertIn("::error::", run.stdout)
        self.assertIn(text, run.stdout)

    def test_the_limit_is_on_the_sum_of_the_three_sections(self):
        # 81920 - (1000 + 2000 + 3000) = 75920; .text is not RAM.
        sections = [(".data", 1000), (".rodata", 2000), (".bss", 3000), (".text", 90000)]
        run = self.run_gate(sections, "--min-left", "75920")
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assert_fails(self.run_gate(sections, "--min-left", "75921"), "leave 75920 B")

    def test_a_missing_section_or_image_fails(self):
        for gone in (".data", ".rodata", ".bss"):
            sections = [(s, 8) for s in (".data", ".rodata", ".bss") if s != gone]
            self.assert_fails(self.run_gate(sections), "no %s section" % gone)
        self.assert_fails(self.run_gate([], elf=False), "firmware.elf is missing")

    def test_ci_runs_the_gate_after_the_build(self):
        text = read(".github/workflows/build.yml")
        self.assertRegex(text, r"(?m)^\s*run: python3 tools/ci_checks\.py ram\s*$")
        self.assertLess(text.index("run: pio run"), text.index("tools/ci_checks.py ram"))


if __name__ == "__main__":
    unittest.main()
