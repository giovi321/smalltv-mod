"""Tests for tools/check_doc_anchors.py, on fake docs trees (no Node, no network).

A fake docs folder has a few .md/.mdx pages; each test writes the pages it needs
and checks what the script reports.
Run: python3 -m unittest discover -s tests/docs -p 'test_check_doc_anchors.py'
"""
import contextlib
import io
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..", "..")
TOOL = os.path.join(ROOT, "tools", "check_doc_anchors.py")
sys.path.insert(0, os.path.join(ROOT, "tools"))
import check_doc_anchors as chk  # noqa: E402


def write(root, rel, text):
    path = os.path.join(root, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


class AnchorTest(unittest.TestCase):
    def setUp(self):
        self._t = tempfile.TemporaryDirectory()
        self.root = self._t.name

    def tearDown(self):
        self._t.cleanup()

    def page(self, rel, text):
        write(self.root, rel, text)

    def check(self):
        return chk.check(self.root)

    def test_good_tree_has_no_failures(self):
        self.page("a.md", "# Start\n\n## Install it\n\n"
                  "[here](#install-it) [b](b) [b2](b#details) "
                  "[b3](/site/b/#details) [b4](../b.mdx#details)\n")
        self.page("b.mdx", "# B\n\n## Details\n")
        total, bad = self.check()
        self.assertEqual((total, bad), (4, []))

    def test_broken_anchor_in_same_page(self):
        self.page("a.md", "# A\n\ntext\n[x](#no-such-heading)\n")
        total, bad = self.check()
        self.assertEqual(total, 1)
        self.assertEqual(len(bad), 1)
        self.assertIn("a.md:4", bad[0])
        self.assertIn("#no-such-heading", bad[0])

    def test_broken_anchor_on_another_page(self):
        self.page("a.md", "[x](b#missing)\n")
        self.page("b.md", "# B\n\n## Present\n")
        total, bad = self.check()
        self.assertEqual(total, 1)
        self.assertEqual(len(bad), 1)
        self.assertNotIn("no such page", bad[0])

    def test_link_to_missing_page(self):
        self.page("a.md", "[x](/site/gone/#intro)\n")
        total, bad = self.check()
        self.assertEqual(total, 1)
        self.assertEqual(len(bad), 1)
        self.assertIn("no such page", bad[0])
        self.assertIn("a.md:1", bad[0])

    def test_anchor_must_be_on_the_linked_page(self):
        self.page("a.md", "# A\n\n## Only here\n\n[x](b#only-here)\n")
        self.page("b.md", "# B\n")
        total, bad = self.check()
        self.assertEqual((total, len(bad)), (1, 1))

    def test_same_page_name_in_two_folders_matches_either(self):
        self.page("a.md", "[x](/site/guide/#second)\n")
        self.page("one/guide.md", "# First\n")
        self.page("two/guide.md", "# Second\n")
        self.assertEqual(self.check(), (1, []))

    def test_page_found_in_a_subfolder(self):
        self.page("a.md", "[x](/site/deep/b/#top)\n")
        self.page("deep/b.md", "# Top\n")
        self.assertEqual(self.check(), (1, []))

    def test_links_with_a_scheme_are_skipped(self):
        self.page("a.md", "[x](https://example.com/p#nothing) "
                  "[y](http://example.com#nothing) [z](mailto:user@example.com#x) "
                  "[w](ftp://example.com/f#x)\n")
        self.assertEqual(self.check(), (0, []))

    def test_links_without_an_anchor_are_not_counted(self):
        self.page("a.md", "# A\n\n[x](b) [y](https://example.com) [z](/site/b/)\n")
        self.page("b.md", "# B\n")
        self.assertEqual(self.check(), (0, []))

    def test_repeated_headings_get_a_number(self):
        self.page("a.md", "# A\n\n## Setup\n\n## Other\n\n## Setup\n\n## Setup\n\n"
                  "[1](#setup) [2](#setup-1) [3](#setup-2)\n")
        self.assertEqual(self.check(), (3, []))

    def test_repeated_headings_stop_at_the_last_one(self):
        self.page("a.md", "## Setup\n\n## Setup\n\n[x](#setup-2)\n")
        total, bad = self.check()
        self.assertEqual((total, len(bad)), (1, 1))

    def test_heading_with_backticks(self):
        self.page("a.md", "## The `max_layers` option\n\n[x](#the-max_layers-option)\n")
        self.assertEqual(self.check(), (1, []))

    def test_slug_drops_punctuation_and_keeps_hyphens(self):
        self.page("a.md", "## Wi-Fi & MQTT (v2)!\n\n## 3.5\" display, e.g. it's\n\n"
                  "[1](#wi-fi--mqtt-v2) [2](#35-display-eg-its)\n")
        self.assertEqual(self.check(), (2, []))

    def test_slug_is_lower_case(self):
        self.page("a.md", "## ESP32 And HTTP\n\n[x](#esp32-and-http)\n")
        self.assertEqual(self.check(), (1, []))

    def test_slug_of_a_heading_with_a_link(self):
        self.page("a.md", "## See [the guide](/site/b/) now\n\n[x](#see-the-guide-now)\n")
        self.page("b.md", "# B\n")
        self.assertEqual(self.check(), (1, []))

    def test_closing_hashes_are_not_part_of_the_slug(self):
        self.page("a.md", "## Title ##\n\n[x](#title)\n")
        self.assertEqual(self.check(), (1, []))

    def test_headings_inside_a_code_fence_do_not_count(self):
        self.page("a.md", "# A\n\n```sh\n# a comment, not a heading\n```\n\n"
                  "[x](#a-comment-not-a-heading)\n")
        total, bad = self.check()
        self.assertEqual((total, len(bad)), (1, 1))

    def test_heading_after_a_code_fence_counts(self):
        self.page("a.md", "```\n# inside\n```\n\n## After\n\n[x](#after)\n")
        self.assertEqual(self.check(), (1, []))

    def test_two_links_on_one_line(self):
        self.page("a.md", "# A\n\n[x](#a) and [y](#nope)\n")
        total, bad = self.check()
        self.assertEqual((total, len(bad)), (2, 1))
        self.assertIn("#nope", bad[0])

    def test_files_that_are_not_pages_are_ignored(self):
        self.page("a.md", "# A\n\n[x](#a)\n")
        self.page("notes.txt", "# Heading\n[y](#nope)\n")
        self.assertEqual(self.check(), (1, []))


class CommandTest(unittest.TestCase):
    def setUp(self):
        self._t = tempfile.TemporaryDirectory()
        self.root = self._t.name

    def tearDown(self):
        self._t.cleanup()

    def run_tool(self, *args):
        return subprocess.run([sys.executable, TOOL, self.root, *args],
                              capture_output=True, text=True)

    def test_exit_0_when_every_link_resolves(self):
        write(self.root, "a.md", "# A\n\n[x](#a)\n")
        r = self.run_tool()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("1 anchor links, 0 not resolved", r.stdout)

    def test_exit_1_and_a_line_per_failure(self):
        write(self.root, "a.md", "# A\n\n[x](#a) [y](#b)\n")
        r = self.run_tool()
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertIn("BAD a.md:3: #b", r.stdout)
        self.assertIn("2 anchor links, 1 not resolved", r.stdout)

    def test_list_shows_the_good_links_too(self):
        write(self.root, "a.md", "# A\n\n[x](#a)\n")
        r = self.run_tool("--list")
        self.assertEqual(r.returncode, 0)
        self.assertIn("ok  a.md:3: #a", r.stdout)

    def test_without_list_good_links_are_not_printed(self):
        write(self.root, "a.md", "# A\n\n[x](#a)\n")
        self.assertNotIn("a.md:3", self.run_tool().stdout)

    def test_missing_folder_is_an_error(self):
        r = subprocess.run([sys.executable, TOOL, os.path.join(self.root, "nope")],
                           capture_output=True, text=True)
        self.assertNotEqual(r.returncode, 0)

    def test_main_returns_the_exit_code(self):
        write(self.root, "a.md", "# A\n\n[x](#a)\n")
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(chk.main([self.root]), 0)
        write(self.root, "b.md", "[y](#zzz)\n")
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(chk.main([self.root]), 1)


class RealDocsTest(unittest.TestCase):
    """The docs of this repository: every anchor link resolves."""

    def test_repository_docs(self):
        docs = os.path.join(ROOT, "docs", "src", "content", "docs")
        if not os.path.isdir(docs):
            self.skipTest("no docs folder")
        total, bad = chk.check(docs)
        self.assertGreater(total, 0)
        self.assertEqual(bad, [])


if __name__ == "__main__":
    unittest.main()
