#!/usr/bin/env python3
"""Check that a release is written up, and write its GitHub release notes.

Every release has a section of its own in CHANGELOG.md, and the roadmap is
read through for every release. This is what makes sure of both: the release
workflow (.github/workflows/release.yml) runs it before it builds anything,
and cannot make a draft release until it passes.

  release_notes.py --check           the changelog has a section, with at least
                                     one entry, for the version in
                                     CMakeLists.txt, and the roadmap says which
                                     release it was last reviewed for
  release_notes.py --check --final   ... and it is ready to publish: the
                                     section has a date instead of
                                     "forthcoming", nothing is left under
                                     Unreleased, and the roadmap was reviewed
                                     for this version
  release_notes.py [--final]         print the release notes: how to install,
                                     then this version's changelog section
  release_notes.py --print version   print 0.1.0
  release_notes.py --print title     print "0.1.0 alpha"

A changelog heading is "## 0.1.0 alpha — forthcoming" until the release, then
"## 0.1.0 alpha — 2026-12-31". "alpha" or "beta" is left out of a stable one.
The roadmap's line is "**Last reviewed for:** 0.1.0".
"""

from __future__ import annotations

import argparse
import datetime
import pathlib
import re
import sys

REPOSITORY_URL = "https://github.com/Dish-Soap-Apps/DishSoapDaw"
INTRODUCTION = "packaging/release-notes-intro.md"

# GitHub refuses notes over 125,000 characters, and nobody reads that many. A
# longer section is cut to its summary, with a link to the rest.
LONGEST_SECTION = 20_000

PROJECT_VERSION = re.compile (r"^project\(DishSoap\s+VERSION\s+(\d+\.\d+\.\d+)\b", re.MULTILINE)
VERSION_HEADING = re.compile (
    r"^(?P<version>\d+\.\d+\.\d+)(?: (?P<stage>alpha|beta))? — (?P<date>forthcoming|\d{4}-\d{2}-\d{2})$")
REVIEWED = re.compile (r"^\*\*Last reviewed for:\*\* (\d+\.\d+\.\d+)$", re.MULTILINE)
ENTRY = re.compile (r"^- \S", re.MULTILINE)


class NotReady (Exception):
    """Something has to be written before this version can be released."""


def project_version (root: pathlib.Path) -> str:
    found = PROJECT_VERSION.search ((root / "CMakeLists.txt").read_text (encoding="utf-8"))
    if found is None:
        raise NotReady ("CMakeLists.txt has no project(DishSoap VERSION x.y.z ...)")
    return found.group (1)


def changelog_sections (text: str) -> list[tuple[str, str]]:
    """Each "## " heading with the text under it, in order."""
    parts = re.split (r"^## (.+)$", text, flags=re.MULTILINE)[1:]
    return [(heading.strip(), body.strip()) for heading, body in zip (parts[0::2], parts[1::2])]


def version_section (root: pathlib.Path, version: str) -> tuple[re.Match[str], str]:
    sections = changelog_sections ((root / "CHANGELOG.md").read_text (encoding="utf-8"))
    matches = [(found, body) for heading, body in sections
               if (found := VERSION_HEADING.match (heading)) and found["version"] == version]
    if len (matches) != 1:
        raise NotReady (f'CHANGELOG.md needs exactly one "## {version} — ..." section; found {len (matches)}')
    heading, body = matches[0]
    if not ENTRY.search (body):
        raise NotReady (f"CHANGELOG.md says nothing about {version}: its section has no entries")
    return heading, body


def check (root: pathlib.Path, final: bool) -> None:
    version = project_version (root)
    heading, _ = version_section (root, version)

    reviewed = REVIEWED.findall ((root / "ROADMAP.md").read_text (encoding="utf-8"))
    if len (reviewed) != 1:
        raise NotReady ('ROADMAP.md needs one line reading "**Last reviewed for:** x.y.z"')
    if not final:
        return

    if heading["date"] == "forthcoming":
        raise NotReady (f"CHANGELOG.md still says {version} is forthcoming: give it the release date")
    try:
        datetime.date.fromisoformat (heading["date"])
    except ValueError:
        raise NotReady (f"CHANGELOG.md gives {version} a date that does not exist: {heading['date']}") from None
    for name, body in changelog_sections ((root / "CHANGELOG.md").read_text (encoding="utf-8")):
        if name == "Unreleased" and ENTRY.search (body):
            raise NotReady (f"CHANGELOG.md still has entries under Unreleased: move them into {version}")
    if reviewed[0] != version:
        raise NotReady (f"ROADMAP.md was last reviewed for {reviewed[0]}. Bring it up to date for "
                        f"{version}, then change that line")


def title (root: pathlib.Path) -> str:
    version = project_version (root)
    heading, _ = version_section (root, version)
    return f"{version} {heading['stage']}" if heading["stage"] else version


def notes (root: pathlib.Path) -> str:
    version = project_version (root)
    _, body = version_section (root, version)
    changelog = f"{REPOSITORY_URL}/blob/v{version}/CHANGELOG.md"
    if len (body) > LONGEST_SECTION:
        body = re.split (r"^### ", body, maxsplit=1, flags=re.MULTILINE)[0].strip()
        body += f"\n\nThe [changelog]({changelog}) has every change in detail."

    # Links in the changelog are relative to the repository, which a release
    # page is not.
    body = re.sub (r"\]\((?!https?://|#|mailto:)([^)]+)\)",
                   rf"]({REPOSITORY_URL}/blob/v{version}/\1)", body)
    introduction = (root / INTRODUCTION).read_text (encoding="utf-8").replace ("{version}", version)
    return f"{introduction.strip()}\n\n## What's in {title (root)}\n\n{body}\n"


def main() -> int:
    parser = argparse.ArgumentParser (description=__doc__,
                                      formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument ("--check", action="store_true", help="only check; print nothing but problems")
    parser.add_argument ("--final", action="store_true", help="hold it to what publishing needs")
    parser.add_argument ("--print", choices=("version", "title"), dest="value", help="print one value")
    parser.add_argument ("--root", type=pathlib.Path, default=pathlib.Path (__file__).resolve().parent.parent,
                         help="the repository (default: the one this script is in)")
    arguments = parser.parse_args()
    root = arguments.root

    try:
        if arguments.value:
            print (project_version (root) if arguments.value == "version" else title (root))
            return 0
        check (root, arguments.final)
        if arguments.check:
            print (f"{title (root)}: the changelog and roadmap are "
                   + ("ready to publish." if arguments.final else "in place."))
        else:
            print (notes (root), end="")
    except NotReady as problem:
        print (f"Not ready: {problem}.", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit (main())
