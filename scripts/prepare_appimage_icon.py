#!/usr/bin/env python3
"""Wrap the supplied PNG in a square, self-contained SVG for Linux packaging.

The raster artwork is embedded byte-for-byte. Only its placement on the icon
canvas changes; there is no image editing, resampling, or additional dependency.
"""

import argparse
import base64
from pathlib import Path
import struct


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.source.resolve() == args.output.resolve():
        parser.error("output must not replace the source artwork")
    data = args.source.read_bytes()
    if len(data) < 24 or data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR":
        parser.error("source must be a PNG")
    width, height = struct.unpack(">II", data[16:24])
    if not width or not height:
        parser.error("source dimensions must be positive")
    side = max(width, height)
    payload = base64.b64encode(data).decode("ascii")
    args.output.write_text(
        '<svg xmlns="http://www.w3.org/2000/svg" '
        'xmlns:xlink="http://www.w3.org/1999/xlink" '
        f'width="{side}" height="{side}" viewBox="0 0 {side} {side}">\n'
        f'  <image x="{(side - width) / 2:g}" y="{(side - height) / 2:g}" '
        f'width="{width}" height="{height}" preserveAspectRatio="xMidYMid meet" '
        f'xlink:href="data:image/png;base64,{payload}"/>\n</svg>\n',
        encoding="utf-8",
    )


if __name__ == "__main__":
    main()
