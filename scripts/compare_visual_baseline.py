#!/usr/bin/env python3
"""Compare freshly captured PNGs with the committed visual baseline, pixel by pixel.

verify_visual_baseline.py checks that the committed files are intact; it does
not look at pixels. This does, which is what tells an intended change from an
unintended one. PNG bytes differ between machines even when the picture is the
same, so hashes cannot answer that question.

    python3 scripts/capture_visual_baseline_linux.py --exact "Dish Soap" --output /tmp/fresh
    python3 scripts/compare_visual_baseline.py /tmp/fresh

Exit status is 1 when any image differs by more than --pixels pixels.
Needs nothing beyond the standard library. Handles 8-bit RGB and RGBA.
"""
import argparse
import struct
import sys
import zlib
from pathlib import Path


def load(path):
    d = open(path, 'rb').read()
    assert d[:8] == b'\x89PNG\r\n\x1a\n', path
    pos, idat, w = 8, b'', None
    while pos < len(d):
        n, typ = struct.unpack('>I4s', d[pos:pos + 8])
        body = d[pos + 8:pos + 8 + n]
        if typ == b'IHDR':
            w, h, depth, ctype, _, _, interlace = struct.unpack('>IIBBBBB', body)
            assert depth == 8 and ctype in (2, 6) and interlace == 0, (path, depth, ctype, interlace)
            bpp = 3 if ctype == 2 else 4
        elif typ == b'IDAT':
            idat += body
        pos += 12 + n
    raw = zlib.decompress(idat)
    stride = w * bpp
    out, prev = [], bytearray(stride)
    i = 0
    for _ in range(h):
        f = raw[i]; line = bytearray(raw[i + 1:i + 1 + stride]); i += 1 + stride
        if f == 1:
            for x in range(bpp, stride): line[x] = (line[x] + line[x - bpp]) & 255
        elif f == 2:
            for x in range(stride): line[x] = (line[x] + prev[x]) & 255
        elif f == 3:
            for x in range(stride): line[x] = (line[x] + (((line[x - bpp] if x >= bpp else 0) + prev[x]) >> 1)) & 255
        elif f == 4:
            for x in range(stride):
                a = line[x - bpp] if x >= bpp else 0; b = prev[x]; c = prev[x - bpp] if x >= bpp else 0
                p = a + b - c; pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else (b if pb <= pc else c))) & 255
        out.append(line); prev = line
    return w, h, bpp, out

def diff(a, b, tol=0):
    wa, ha, ba, ra = load(a); wb, hb, bb, rb = load(b)
    if (wa, ha) != (wb, hb):
        return wa * ha, f'size differs {wa}x{ha} vs {wb}x{hb}'
    n = 0; worst = 0; x0 = y0 = 10**9; x1 = y1 = -1
    for y in range(ha):
        la, lb = ra[y], rb[y]
        if ba == bb and la == lb: continue
        for x in range(wa):
            pa = la[x * ba:x * ba + 3]; pb = lb[x * bb:x * bb + 3]
            m = max(abs(pa[0] - pb[0]), abs(pa[1] - pb[1]), abs(pa[2] - pb[2]))
            if m > tol:
                n += 1; worst = max(worst, m)
                x0 = min(x0, x); x1 = max(x1, x); y0 = min(y0, y); y1 = max(y1, y)
    if n == 0: return 0, f'{wa}x{ha} identical pixels'
    return n, f'{wa}x{ha} {n} px differ ({100.0 * n / (wa * ha):.3f}%), worst channel delta {worst}, box x {x0}-{x1} y {y0}-{y1}'


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("fresh", help="folder of freshly captured PNGs")
    parser.add_argument("--baseline", default="tests/visual-baseline/linux",
                        help="committed baseline folder (default: tests/visual-baseline/linux)")
    parser.add_argument("--tolerance", type=int, default=0,
                        help="ignore channel differences up to this size (default: 0)")
    parser.add_argument("--pixels", type=int, default=0,
                        help="differing pixels allowed per image before it counts as changed (default: 0)")
    args = parser.parse_args()

    changed = 0
    for fresh in sorted(Path(args.fresh).glob("*.png")):
        baseline = Path(args.baseline) / fresh.name
        if not baseline.exists():
            print(f"{fresh.name}: no baseline")
            changed += 1
            continue
        count, summary = diff(str(fresh), str(baseline), args.tolerance)
        print(f"{fresh.name}: {summary}")
        if count > args.pixels:
            changed += 1
    print(f"{changed} image(s) changed")
    return 1 if changed else 0


if __name__ == "__main__":
    sys.exit(main())
