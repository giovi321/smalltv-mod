"""Release tables use the same binaries and RAM sections as the build."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import release_sizes as sizes


class ReleaseSizes(unittest.TestCase):
    def setUp(self):
        self.workflow = (ROOT / ".github/workflows/build.yml").read_text()
        self.envs = sizes.published_envs(self.workflow)
        self.bases = sizes.switches((ROOT / "src/config.h").read_text())
        self.images = [["smalltv", 100000, 40000], ["smalltv_lean", 90000, 38000]]
        self.disabled = [["WITH_RAIN", "smalltv", 99888, 40004],
                         ["WITH_MINER", "smalltv_lean", 80000, 37000]]

    def test_published_environments_follow_staging(self):
        self.assertIn("smalltv_loader", self.envs)
        self.assertNotIn("smalltv_noupdate", self.envs)
        self.assertEqual(self.envs.count("smalltv_c2"), 1)
        extra = "\n  copy  .pio/build/smalltv_clock/firmware.bin\t dist/clock.bin\n"
        self.assertIn("smalltv_clock", sizes.published_envs(self.workflow + extra))
        with self.assertRaises(ValueError):
            sizes.published_envs(self.workflow + extra + extra)

        with self.assertRaises(ValueError):
            sizes.published_envs(self.workflow + extra.replace("firmware.bin", "other.bin"))

    def test_new_switches(self):
        config = "#  ifndef  WITH_NEW\n# define WITH_NEW 1\n#endif\n"
        self.assertEqual(sizes.switches(config), {"WITH_NEW": "smalltv"})
        with self.assertRaises(ValueError):
            sizes.switches(config + "#define WITH_OTHER 1\n")

    def test_release_does_not_depend_on_the_report(self):
        self.assertIn("\n  release:\n    needs: firmware\n", self.workflow)
        self.assertEqual(self.workflow.count("contents: write"), 1)
        self.assertNotIn("release_sizes.py", self.workflow.split("\n  release:\n")[1])
        for name in ("Measure published images", "module-sizes:"):
            self.assertIn("refs/tags/v", self.workflow.split(name)[1].splitlines()[1])

    def test_binary_length_and_static_ram(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            (directory / "firmware.bin").write_bytes(b"x" * 123)
            with patch.object(subprocess, "check_output") as run:
                run.return_value = ".data 10 0\n.bss 20 0\n.rodata 5 0\n.noinit 7 0\n"
                self.assertEqual(sizes.measure(directory), [123, 35])
                run.return_value = ".dram0.data 16 0\n.dram0.bss 20 0\n.noinit 7 0\n"
                self.assertEqual(sizes.measure(directory), [123, 43])
                run.return_value = ".data 12 0\n.bss 3 0\n"
                with self.assertRaisesRegex(ValueError, "rodata"):
                    sizes.measure(directory)

    def test_one_flag_at_a_time(self):
        with patch.object(subprocess, "run") as run, patch.object(
                sizes, "measure", return_value=[10, 5]):
            self.assertEqual(sizes.modules(), [[k, v, 10, 5] for k, v in self.bases.items()])
        self.assertEqual(run.call_count, len(self.bases))
        self.assertEqual(self.bases["WITH_MINER"], "smalltv_lean")
        for (flag, env), call in zip(self.bases.items(), run.call_args_list):
            self.assertEqual(call.args[0], ["pio", "run", "-e", env])
            self.assertEqual(call.kwargs["env"]["PLATFORMIO_BUILD_FLAGS"], f"-D{flag}=0")
            self.assertTrue(call.kwargs["check"])

    def test_deltas(self):
        report = sizes.render("v3.28.1", self.images, self.disabled)
        self.assertIn("| `WITH_RAIN=0` | `smalltv` | 99,888 | 40,004 | 112 | -4 |", report)
        self.assertIn("| `WITH_MINER=0` | `smalltv_lean` | 80,000 | 37,000 | 10,000 | 1,000 |", report)
        self.assertIn("| `smalltv` | 100,000 | 40,000 |", report)

    def test_invalid_or_duplicate_measurements(self):
        for rows in ([], self.disabled * 2, [["<script>", "smalltv", 10, 20]],
                     [["WITH_TEST", "smalltv", 100, "bad"]]):
            with self.assertRaises(ValueError):
                sizes.render("v3.28.1", self.images, rows)
        with self.assertRaises(ValueError):
            sizes.render("bad\ntag", self.images, self.disabled)
        with self.assertRaises(KeyError):
            sizes.render("v3.28.1", self.images[:1], self.disabled)

    def test_guide_keeps_manual_heap_notes(self):
        guide = ROOT / "docs/src/content/docs/reference/building.md"
        page = guide.read_text()
        with patch.object(Path, "read_text", side_effect=[
                json.dumps(self.images), json.dumps(self.disabled), page]), patch.object(
                Path, "write_text") as write:
            sizes.docs("v3.28.1", Path("artifacts"))
        report, result = [call.args[0] for call in write.call_args_list]
        self.assertIn(report, result)
        self.assertIn("### Free heap after boot", result)
        self.assertIn(page.split("<!-- release-sizes -->")[1], result)
