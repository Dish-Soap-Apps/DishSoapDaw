#!/usr/bin/env python3
"""Tests for scripts/release_notes.py, run on small made-up repositories."""

import pathlib
import subprocess
import sys
import tempfile
import unittest

SCRIPT = pathlib.Path (__file__).resolve().parent.parent / "scripts" / "release_notes.py"

READY = {
    "CMakeLists.txt": "project(DishSoap\n    VERSION 0.2.0\n    LANGUAGES CXX)\n",
    "ROADMAP.md": "# Roadmap\n\n**Last reviewed for:** 0.2.0\n",
    "CHANGELOG.md": ("# Changelog\n\n## Unreleased\n\nNothing yet.\n\n"
                     "## 0.2.0 alpha — 2026-12-31\n\nA summary.\n\n### Fixed\n\n"
                     "- A fix. See [the guide](docs/GUIDE.md) and [a site](https://example.com).\n\n"
                     "## 0.1.0 alpha — 2026-12-01\n\n- The first one.\n"),
    "packaging/release-notes-intro.md": "Download DishSoap-{version}-macOS.zip.\n",
}


class ReleaseNotes (unittest.TestCase):
    def run_script (self, *arguments, **changes):
        """Run it on READY with some files replaced by (before, after) edits."""
        with tempfile.TemporaryDirectory() as folder:
            root = pathlib.Path (folder)
            for name, text in READY.items():
                before, after = changes.get (pathlib.Path (name).stem.split ("-")[0].lower(), ("", ""))
                self.assertIn (before, text)
                path = root / name
                path.parent.mkdir (parents=True, exist_ok=True)
                path.write_text (text.replace (before, after, 1) if before else text, encoding="utf-8")
            return subprocess.run ([sys.executable, "-I", "-X", "utf8", str (SCRIPT), "--root", folder, *arguments],
                                   capture_output=True, encoding="utf-8", check=False)

    def assert_refused (self, result, reason):
        self.assertEqual (result.returncode, 1, result.stdout)
        self.assertIn (reason, result.stderr)

    def test_a_finished_write_up_is_ready (self):
        self.assertEqual (self.run_script ("--check", "--final").returncode, 0)
        self.assertEqual (self.run_script ("--print", "version").stdout, "0.2.0\n")
        self.assertEqual (self.run_script ("--print", "title").stdout, "0.2.0 alpha\n")

    def test_the_version_needs_a_section_with_entries (self):
        missing = ("## 0.2.0 alpha", "## 0.3.0 alpha")
        empty = ("- A fix.", "A fix.")
        for arguments in (("--check",), ("--check", "--final"), ()):
            self.assert_refused (self.run_script (*arguments, changelog=missing), "found 0")
            self.assert_refused (self.run_script (*arguments, changelog=empty), "no entries")
        self.assert_refused (self.run_script ("--check", changelog=("## 0.1.0 alpha", "## 0.2.0 alpha")), "found 2")

    def test_the_roadmap_says_what_it_was_reviewed_for (self):
        self.assert_refused (self.run_script ("--check", roadmap=("**Last reviewed for:** 0.2.0", "")), "ROADMAP.md")

    def test_work_in_progress_passes_but_cannot_be_published (self):
        for changes, reason in (
                ({"changelog": ("2026-12-31", "forthcoming")}, "still says 0.2.0 is forthcoming"),
                ({"changelog": ("Nothing yet.", "- Not moved yet.")}, "under Unreleased"),
                ({"roadmap": ("0.2.0", "0.1.0")}, "last reviewed for 0.1.0")):
            with self.subTest (reason):
                self.assertEqual (self.run_script ("--check", **changes).returncode, 0)
                self.assert_refused (self.run_script ("--check", "--final", **changes), reason)
                self.assert_refused (self.run_script ("--final", **changes), reason)
        self.assert_refused (self.run_script ("--check", "--final", changelog=("2026-12-31", "2026-13-31")),
                             "does not exist")

    def test_the_notes_hold_this_version_only (self):
        notes = self.run_script ("--final").stdout
        self.assertIn ("Download DishSoap-0.2.0-macOS.zip.", notes)
        self.assertIn ("## What's in 0.2.0 alpha", notes)
        self.assertIn ("- A fix.", notes)
        self.assertNotIn ("The first one", notes)
        self.assertIn ("](https://github.com/Dish-Soap-Apps/DishSoapDaw/blob/v0.2.0/docs/GUIDE.md)", notes)
        self.assertIn ("](https://example.com)", notes)

    def test_a_very_long_section_is_cut_to_its_summary (self):
        notes = self.run_script (changelog=("- A fix.", "- A fix." + " Long." * 5000)).stdout
        self.assertIn ("A summary.", notes)
        self.assertNotIn ("- A fix.", notes)
        self.assertIn ("blob/v0.2.0/CHANGELOG.md", notes)
        self.assertLess (len (notes), 2000)


if __name__ == "__main__":
    unittest.main()
