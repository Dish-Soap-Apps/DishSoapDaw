#!/usr/bin/env python3
"""Verify visual-baseline coverage, hashes, and PNG geometry."""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import struct


def png_size(path: Path) -> tuple[int, int]:
    data = path.read_bytes()[:24]
    if len(data) != 24 or data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR":
        raise ValueError("not a valid PNG")
    return struct.unpack(">II", data[16:24])


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", nargs="?", default="tests/visual-baseline/macos")
    args = parser.parse_args()

    repo = Path(__file__).resolve().parents[1]
    root = (repo / args.baseline).resolve()
    manifest_path = root / "manifest.json"
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    captures = manifest.get("captures", [])
    errors: list[str] = []

    if manifest.get("failures"):
        errors.append(f"manifest records {len(manifest['failures'])} capture failure(s)")

    names = [item.get("name", "") for item in captures]
    images = [item.get("image", "") for item in captures]
    if len(names) != len(set(names)):
        errors.append("capture names are not unique")
    if len(images) != len(set(images)):
        errors.append("capture image paths are not unique")

    for item in captures:
        image = root / item.get("image", "")
        label = item.get("name", image.name)
        if not image.is_file():
            errors.append(f"{label}: missing {image.name}")
            continue
        digest = hashlib.sha256(image.read_bytes()).hexdigest()
        if digest != item.get("sha256"):
            errors.append(f"{label}: SHA-256 mismatch")
        try:
            pixel_width, pixel_height = png_size(image)
            points = item.get("windowPoints", {})
            point_width = int(points.get("width", 0))
            point_height = int(points.get("height", 0))
            if point_width <= 0 or point_height <= 0:
                errors.append(f"{label}: invalid window point size")
            elif not (
                pixel_width in (point_width, point_width * 2)
                and pixel_height in (point_height, point_height * 2)
            ):
                errors.append(
                    f"{label}: PNG {pixel_width}x{pixel_height} does not match "
                    f"1x/2x window {point_width}x{point_height}"
                )
        except (OSError, ValueError, struct.error) as error:
            errors.append(f"{label}: {error}")

    expected = set(images)
    actual = {path.name for path in root.glob("*.png")}
    for extra in sorted(actual - expected):
        errors.append(f"untracked baseline image: {extra}")

    if errors:
        for error in errors:
            print(f"ERROR: {error}")
        return 1

    print(f"Verified {len(captures)} visual baselines in {root}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
