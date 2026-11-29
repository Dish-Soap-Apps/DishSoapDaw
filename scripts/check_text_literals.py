#!/usr/bin/env python3
"""Fail on C++ string literals with non-ASCII text that JUCE would garble.

juce::String (const char*) reads its argument as single-byte text, so a
literal such as "Exported mix →" shows up as "Exported mix â†’". Text with
characters beyond ASCII must go through juce::String::fromUTF8 (...) (or
CharPointer_UTF8). Comments and #include lines are ignored.

Usage: check_text_literals.py [source root]   (default: <repo>/src)
"""

from __future__ import annotations

import pathlib
import re
import sys

LITERAL = re.compile(r'(?<![A-Za-z0-9_])"((?:[^"\\]|\\.)*)"')
DECODED_BEFORE = re.compile(r'(fromUTF8|CharPointer_UTF8)\s*\(\s*$')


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
            if stripped.startswith (("//", "*", "/*", "#include")):
                continue
            code = code_part (line)
            for match in LITERAL.finditer (code):
                text = match.group (1)
                if any (ord (c) > 127 for c in text) and not DECODED_BEFORE.search (code[:match.start()]):
                    yield path, number, text


def main() -> int:
    root = pathlib.Path (sys.argv[1]) if len (sys.argv) > 1 else pathlib.Path (__file__).resolve().parents[1] / "src"
    found = list (problems (root))
    for path, number, text in found:
        print (f"{path}:{number}: non-ASCII literal not decoded as UTF-8: \"{text[:60]}\"")
    if found:
        print (f"{len (found)} literal(s): wrap them in juce::String::fromUTF8 (...)")
        return 1
    print ("All non-ASCII string literals are decoded as UTF-8.")
    return 0


if __name__ == "__main__":
    sys.exit (main())
