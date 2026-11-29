#!/usr/bin/env python3
"""Capture deterministic macOS window baselines for Dish Soap applications.

The script launches a fresh process for the DAW, companion editor, and each
built standalone plugin. It finds the new process's largest normal window via
CoreGraphics and captures only that window (without the desktop or shadow).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import signal
import struct
import subprocess
import sys
import time
import wave

import Quartz
import AppKit


def window_list() -> list[dict]:
    options = Quartz.kCGWindowListOptionOnScreenOnly | Quartz.kCGWindowListExcludeDesktopElements
    return list(Quartz.CGWindowListCopyWindowInfo(options, Quartz.kCGNullWindowID) or [])


def owner_pids(name: str) -> set[int]:
    return {
        int(window.get(Quartz.kCGWindowOwnerPID, 0))
        for window in window_list()
        if window.get(Quartz.kCGWindowOwnerName) == name
    }


def find_new_window(name: str, old_pids: set[int], timeout: float) -> dict:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        candidates = []
        for window in window_list():
            pid = int(window.get(Quartz.kCGWindowOwnerPID, 0))
            bounds = window.get(Quartz.kCGWindowBounds, {})
            width = int(bounds.get("Width", 0))
            height = int(bounds.get("Height", 0))
            if window.get(Quartz.kCGWindowOwnerName) != name or pid in old_pids:
                continue
            if int(window.get(Quartz.kCGWindowLayer, -1)) != 0 or width < 160 or height < 120:
                continue
            candidates.append((width * height, window))
        if candidates:
            return max(candidates, key=lambda item: item[0])[1]
        time.sleep(0.15)
    raise TimeoutError(f"no normal window appeared for {name!r} within {timeout:g}s")


def find_process_window(pid: int, excluded_ids: set[int], timeout: float) -> dict:
    """Wait for a new normal window owned by an already-running process."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        candidates = []
        for window in window_list():
            window_id = int(window.get(Quartz.kCGWindowNumber, 0))
            bounds = window.get(Quartz.kCGWindowBounds, {})
            width = int(bounds.get("Width", 0))
            height = int(bounds.get("Height", 0))
            if int(window.get(Quartz.kCGWindowOwnerPID, 0)) != pid or window_id in excluded_ids:
                continue
            if int(window.get(Quartz.kCGWindowLayer, -1)) != 0 or width < 160 or height < 120:
                continue
            candidates.append((width * height, window))
        if candidates:
            return max(candidates, key=lambda item: item[0])[1]
        time.sleep(0.15)
    raise TimeoutError(f"no additional normal window appeared for pid {pid} within {timeout:g}s")


def current_window(window_id: int, timeout: float) -> dict:
    """Return fresh bounds for a window that may have resized in place."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        for window in window_list():
            if int(window.get(Quartz.kCGWindowNumber, 0)) == window_id:
                return window
        time.sleep(0.15)
    raise TimeoutError(f"window {window_id} disappeared while waiting for its resized bounds")


def slug(text: str) -> str:
    return re.sub(r"[^a-z0-9]+", "-", text.lower()).strip("-")


def terminate(pid: int) -> None:
    try:
        os.kill(pid, signal.SIGTERM)
    except ProcessLookupError:
        return
    for _ in range(30):
        try:
            os.kill(pid, 0)
        except ProcessLookupError:
            return
        time.sleep(0.1)


def click_window_point(window: dict, x: float, y: float) -> None:
    bounds = window[Quartz.kCGWindowBounds]
    point = Quartz.CGPoint(float(bounds["X"]) + x, float(bounds["Y"]) + y)
    move = Quartz.CGEventCreateMouseEvent(None, Quartz.kCGEventMouseMoved, point, 0)
    down = Quartz.CGEventCreateMouseEvent(None, Quartz.kCGEventLeftMouseDown, point, 0)
    up = Quartz.CGEventCreateMouseEvent(None, Quartz.kCGEventLeftMouseUp, point, 0)
    for event in (move, down, up):
        Quartz.CGEventPost(Quartz.kCGHIDEventTap, event)
    time.sleep(0.7)


def drag_window_point(
    window: dict, start_x: float, start_y: float, end_x: float, end_y: float, flags: int = 0
) -> None:
    """Perform a deterministic modifier-aware drag in window coordinates."""
    bounds = window[Quartz.kCGWindowBounds]
    start = Quartz.CGPoint(float(bounds["X"]) + start_x, float(bounds["Y"]) + start_y)
    end = Quartz.CGPoint(float(bounds["X"]) + end_x, float(bounds["Y"]) + end_y)
    move = Quartz.CGEventCreateMouseEvent(None, Quartz.kCGEventMouseMoved, start, 0)
    down = Quartz.CGEventCreateMouseEvent(None, Quartz.kCGEventLeftMouseDown, start, 0)
    Quartz.CGEventSetFlags(down, flags)
    Quartz.CGEventPost(Quartz.kCGHIDEventTap, move)
    Quartz.CGEventPost(Quartz.kCGHIDEventTap, down)
    for step in range(1, 13):
        fraction = step / 12.0
        point = Quartz.CGPoint(
            start.x + (end.x - start.x) * fraction,
            start.y + (end.y - start.y) * fraction,
        )
        drag = Quartz.CGEventCreateMouseEvent(None, Quartz.kCGEventLeftMouseDragged, point, 0)
        Quartz.CGEventSetFlags(drag, flags)
        Quartz.CGEventPost(Quartz.kCGHIDEventTap, drag)
        time.sleep(0.015)
    up = Quartz.CGEventCreateMouseEvent(None, Quartz.kCGEventLeftMouseUp, end, 0)
    Quartz.CGEventSetFlags(up, flags)
    Quartz.CGEventPost(Quartz.kCGHIDEventTap, up)
    time.sleep(0.7)


def press_key(key_code: int) -> None:
    down = Quartz.CGEventCreateKeyboardEvent(None, key_code, True)
    up = Quartz.CGEventCreateKeyboardEvent(None, key_code, False)
    Quartz.CGEventPost(Quartz.kCGHIDEventTap, down)
    Quartz.CGEventPost(Quartz.kCGHIDEventTap, up)
    time.sleep(0.35)


def capture_window(output: Path, filename: str, window_id: int) -> str:
    destination = output / filename
    temporary = output / (filename + ".tmp.png")
    subprocess.run(
        ["/usr/sbin/screencapture", "-x", "-o", "-l", str(window_id), str(temporary)],
        check=True,
    )
    temporary.replace(destination)
    return hashlib.sha256(destination.read_bytes()).hexdigest()


def make_audio_editor_fixture() -> Path:
    """Create deterministic harmonic sections plus a chirp for spectral QA."""
    path = Path("/tmp/dish-soap-visual-spectrum.wav")
    sample_rate = 44100
    duration = 3.0
    with wave.open(str(path), "wb") as output:
        output.setnchannels(1)
        output.setsampwidth(2)
        output.setframerate(sample_rate)
        frames = bytearray()
        for index in range(int(sample_rate * duration)):
            t = index / sample_rate
            if t < 1.0:
                value = 0.50 * math.sin(2.0 * math.pi * 220.0 * t)
                value += 0.25 * math.sin(2.0 * math.pi * 440.0 * t)
            elif t < 2.0:
                value = 0.45 * math.sin(2.0 * math.pi * 1000.0 * t)
                value += 0.22 * math.sin(2.0 * math.pi * 2000.0 * t)
            else:
                local = t - 2.0
                phase = 2.0 * math.pi * (300.0 * local + 3850.0 * local * local)
                value = 0.58 * math.sin(phase)
            frames.extend(struct.pack("<h", max(-32767, min(32767, round(value * 32767.0)))))
        output.writeframes(frames)
    return path


def app_paths(repo: Path, build: Path) -> list[Path]:
    primary = [
        build / "src/app/DishSoapApp_artefacts/Debug/Dish Soap.app",
        build / "src/audio/DishSoapAudio_artefacts/Debug/Dish Soap Audio.app",
    ]
    plugins = sorted(
        (build / "src/plugins").glob("*_artefacts/Debug/Standalone/*.app"),
        key=lambda path: path.stem.casefold(),
    )
    apps = [path for path in primary + plugins if path.is_dir()]
    if len(apps) < 3:
        raise FileNotFoundError(
            f"expected built apps below {build}; run `cmake --build {build.relative_to(repo)}` first"
        )
    return apps


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", default="build", help="CMake build directory")
    parser.add_argument(
        "--output", default="tests/visual-baseline/macos", help="baseline output directory"
    )
    parser.add_argument("--match", help="capture only app names containing this text")
    parser.add_argument("--exact", help="capture only the application with this exact name")
    parser.add_argument("--timeout", type=float, default=20.0, help="window timeout per app")
    args = parser.parse_args()

    repo = Path(__file__).resolve().parents[1]
    build = (repo / args.build).resolve()
    output = (repo / args.output).resolve()
    output.mkdir(parents=True, exist_ok=True)

    apps = app_paths(repo, build)
    if args.exact:
        apps = [app for app in apps if app.stem.casefold() == args.exact.casefold()]
    if args.match:
        apps = [app for app in apps if args.match.casefold() in app.stem.casefold()]
    if not apps:
        parser.error("the name filter did not select any built applications")

    captures = []
    failures = []
    selected_applications = {str(app.relative_to(repo)) for app in apps}
    for index, app in enumerate(apps, 1):
        name = app.stem
        print(f"[{index:02d}/{len(apps):02d}] {name}", flush=True)
        previous = owner_pids(name)
        pid = 0
        fixture = None
        try:
            command = ["/usr/bin/open", "-n", str(app)]
            if name == "Dish Soap Audio":
                fixture = make_audio_editor_fixture()
                command += ["--args", str(fixture)]
            subprocess.run(command, check=True)
            window = find_new_window(name, previous, args.timeout)
            pid = int(window[Quartz.kCGWindowOwnerPID])
            running = AppKit.NSRunningApplication.runningApplicationWithProcessIdentifier_(pid)
            if running is not None:
                running.activateWithOptions_(AppKit.NSApplicationActivateIgnoringOtherApps)
            window_id = int(window[Quartz.kCGWindowNumber])
            bounds = window[Quartz.kCGWindowBounds]
            # The DAW begins with a full-window branded splash while its audio
            # engine and first-run plugin scan start. SplashScreen guarantees a
            # transition after its 12-second safety timeout plus a short hold;
            # wait beyond that bound so workspace captures cannot retain a
            # fading splash or send their first tab click into the overlay.
            # Other apps need only a short asynchronous layout settle.
            time.sleep(15.0 if name == "Dish Soap" else 0.8)

            filename = slug(name) + ".png"
            digest = capture_window(output, filename, window_id)
            captures.append(
                {
                    "name": name + (" — Arrange" if name == "Dish Soap" else ""),
                    "application": str(app.relative_to(repo)),
                    "image": filename,
                    "windowPoints": {
                        "width": int(bounds["Width"]),
                        "height": int(bounds["Height"]),
                    },
                    "sha256": digest,
                }
            )

            # The DAW's other primary surfaces are captured from the same fresh
            # process, so project state, theme, scale, and window size agree.
            # Its points match the Linux script's, moved down by the 32 pt
            # macOS title bar.
            if name == "Dish Soap":

                def capture_daw_surface(surface: str, surface_file: str) -> None:
                    captures.append(
                        {
                            "name": f"Dish Soap — {surface}",
                            "application": str(app.relative_to(repo)),
                            "image": surface_file,
                            "windowPoints": {
                                "width": int(bounds["Width"]),
                                "height": int(bounds["Height"]),
                            },
                            "sha256": capture_window(output, surface_file, window_id),
                        }
                    )

                # Arrange / Mix / Edit sit right of Sounds / Devices and Keys
                # in the row below the transport.
                for surface, x in (("Mix", 356.0), ("Edit", 440.0)):
                    click_window_point(window, x, 105.0)
                    capture_daw_surface(surface, f"dish-soap-{surface.lower()}.png")

                # Back to Arrange; a Shift-drag along the ruler makes a time
                # selection.
                click_window_point(window, 272.0, 105.0)
                drag_window_point(
                    window, 500.0, 136.0, 820.0, 136.0, Quartz.kCGEventFlagMaskShift
                )
                capture_daw_surface("Time Selection", "dish-soap-time-selection.png")

                # Track 1's FX button opens its chain in the Devices column.
                click_window_point(window, 360.0, 683.0)
                time.sleep(0.3)
                capture_daw_surface("Devices", "dish-soap-devices.png")

                # "Plugins..." at the foot of the column opens the plug-in
                # manager; its close button puts the column back.
                click_window_point(window, 147.0, 705.0)
                time.sleep(0.3)
                capture_daw_surface("Plugin Manager", "dish-soap-plugin-manager.png")
                click_window_point(window, 934.0, 167.0)

                # "+ Effect" opens the plug-in browser aimed at the first
                # audio-effect slot.
                click_window_point(window, 100.0, 555.0)
                time.sleep(0.3)
                capture_daw_surface(
                    "Plugin Browser · Effect Destination", "dish-soap-plugin-browser-effect.png"
                )

            # Keys has two intentionally different primary editor surfaces.
            # Switch its engine selector to Organ and pin both layouts.
            if name == "Dish Soap Keys":
                click_window_point(window, 940.0, 55.0)
                press_key(125)  # Down Arrow
                press_key(36)   # Return
                organ_file = "dish-soap-keys-organ.png"
                captures.append(
                    {
                        "name": "Dish Soap Keys — Organ",
                        "application": str(app.relative_to(repo)),
                        "image": organ_file,
                        "windowPoints": {
                            "width": int(bounds["Width"]),
                            "height": int(bounds["Height"]),
                        },
                        "sha256": capture_window(output, organ_file, window_id),
                    }
                )

            # Sampler's grain engine uses progressive disclosure. Pin the
            # enabled advanced cloud controls as a primary surface as well as
            # the compact default editor.
            if name == "Dish Soap Sampler":
                click_window_point(window, 435.0, 383.0)  # Granular
                click_window_point(window, 82.0, 473.0)   # Advanced
                time.sleep(0.8)
                advanced_window = current_window(window_id, args.timeout)
                advanced_bounds = advanced_window[Quartz.kCGWindowBounds]
                advanced_file = "dish-soap-sampler-granular.png"
                captures.append(
                    {
                        "name": "Dish Soap Sampler — Granular",
                        "application": str(app.relative_to(repo)),
                        "image": advanced_file,
                        "windowPoints": {
                            "width": int(advanced_bounds["Width"]),
                            "height": int(advanced_bounds["Height"]),
                        },
                        "sha256": capture_window(output, advanced_file, window_id),
                    }
                )

            # Batch processing is a primary companion-editor surface of its
            # own. Open it from the deterministic audio fixture and capture the
            # dialog as well as the main window.
            if name == "Dish Soap Audio":
                click_window_point(window, 470.0, 71.0)
                time.sleep(1.0)
                spectral_file = "dish-soap-audio-spectral.png"
                captures.append(
                    {
                        "name": "Dish Soap Audio — Spectral",
                        "application": str(app.relative_to(repo)),
                        "image": spectral_file,
                        "windowPoints": {
                            "width": int(bounds["Width"]),
                            "height": int(bounds["Height"]),
                        },
                        "sha256": capture_window(output, spectral_file, window_id),
                    }
                )

                click_window_point(window, 671.0, 71.0)
                batch = find_process_window(pid, {window_id}, args.timeout)
                batch_id = int(batch[Quartz.kCGWindowNumber])
                batch_bounds = batch[Quartz.kCGWindowBounds]
                batch_file = "dish-soap-audio-batch.png"
                captures.append(
                    {
                        "name": "Dish Soap Audio — Batch",
                        "application": str(app.relative_to(repo)),
                        "image": batch_file,
                        "windowPoints": {
                            "width": int(batch_bounds["Width"]),
                            "height": int(batch_bounds["Height"]),
                        },
                        "sha256": capture_window(output, batch_file, batch_id),
                    }
                )
        except Exception as error:  # continue so one plugin cannot hide the rest
            failures.append({"name": name, "error": str(error)})
            print(f"  FAILED: {error}", file=sys.stderr, flush=True)
        finally:
            if pid:
                terminate(pid)
            if fixture is not None:
                fixture.unlink(missing_ok=True)

    manifest_path = output / "manifest.json"
    if (args.match or args.exact) and manifest_path.exists():
        previous_manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        captures = [
            item
            for item in previous_manifest.get("captures", [])
            if item.get("application") not in selected_applications
        ] + captures
        selected_names = {app.stem for app in apps}
        failures = [
            item
            for item in previous_manifest.get("failures", [])
            if item.get("name") not in selected_names
        ] + failures

    captures.sort(key=lambda item: item["name"].casefold())
    manifest = {
        "schemaVersion": 1,
        "platform": "macOS",
        "capture": "CoreGraphics window, no desktop or shadow",
        "captures": captures,
        "failures": failures,
    }
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"Captured {len(captures)} surface(s) from {len(apps)} application(s) in {output}")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
