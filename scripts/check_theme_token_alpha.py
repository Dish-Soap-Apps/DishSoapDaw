#!/usr/bin/env python3
"""Fail when a translucent theme colour is given a fixed alpha.

Some theme tokens carry their strength in their alpha: lineSoft is 7% white
in Graphite but opaque grey in High Contrast, and the shadows, sheen, focus
ring and disabled colours are all partly transparent. juce::Colour::withAlpha
replaces that alpha, so lineSoft.withAlpha (0.40f) is a strong 40% white
line in Graphite and a faded one in High Contrast, the opposite of what each
theme asks for. Scale the token's own alpha with withMultipliedAlpha, or use
the token as it is. Comments are ignored.

Usage: check_theme_token_alpha.py [source root]   (default: <repo>/src)
"""

from __future__ import annotations

import pathlib
import re
import sys

TRANSLUCENT_TOKENS = ("lineSoft", "sheen", "shadow", "shadowSm", "shadowMd", "shadowLg",
                      "focusRing", "textDisabled", "surfaceDisabled")
FIXED_ALPHA = re.compile (r"\b(" + "|".join (TRANSLUCENT_TOKENS) + r")\s*\.\s*withAlpha\s*\(")


def code_part (line: str) -> str:
    """The line with any trailing // comment removed (quotes respected)."""
    in_string = escaped = False
    for index, char in enumerate (line):
        if escaped:
            escaped = False
            continue
        if char == "\\":
            escaped = True
            continue
        if char == '"':
            in_string = not in_string
            continue
        if not in_string and line.startswith ("//", index):
            return line[:index]
    return line


def problems (root: pathlib.Path):
    for path in sorted (root.rglob ("*")):
        if path.suffix not in {".cpp", ".h", ".mm"} or not path.is_file():
            continue
        try:
            lines = path.read_text (encoding="utf-8").split ("\n")
        except UnicodeDecodeError:
            continue
        in_block_comment = False
        for number, line in enumerate (lines, 1):
            stripped = line.strip()
            if in_block_comment:
                if "*/" in stripped:
                    in_block_comment = False
                continue
            if stripped.startswith ("/*") and "*/" not in stripped:
                in_block_comment = True
                continue
            if stripped.startswith (("//", "*", "/*")):
                continue
            for match in FIXED_ALPHA.finditer (code_part (line)):
                yield path, number, match.group (1)


def main() -> int:
    root = pathlib.Path (sys.argv[1]) if len (sys.argv) > 1 else pathlib.Path (__file__).resolve().parents[1] / "src"
    found = list (problems (root))
    for path, number, token in found:
        print (f"{path}:{number}: {token}.withAlpha replaces the token's own alpha")
    if found:
        print (f"{len (found)} use(s): scale with withMultipliedAlpha (...) or use the token as it is")
        return 1
    print ("No translucent theme colour is given a fixed alpha.")
    return 0


if __name__ == "__main__":
    sys.exit (main())
