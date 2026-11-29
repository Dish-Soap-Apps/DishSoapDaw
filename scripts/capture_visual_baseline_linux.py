#!/usr/bin/env python3
"""Capture deterministic Linux window baselines for Dish Soap applications.

Every application runs on a private Xvfb display of its own, so nothing opens
on the desktop and no window manager adds decorations. Each launch gets a fresh
throwaway home folder (no settings, recent files or plugin lists from the
person running the script), a private agent socket, and a silent ALSA "null"
sound device with no route to PipeWire, PulseAudio or JACK, so nothing plays
through the speakers.

For each application the script finds the new process's largest top-level
window by its _NET_WM_PID, waits until the window's pixels stop changing, and
writes them as a PNG. The same surfaces as the macOS set are captured: the
DAW's workspaces and plug-in flows, Dish Soap Audio and its batch window, and
every built standalone plugin, plus extra editor states for Keys and Sampler.

Needs Xvfb (xorg-server-xvfb / xvfb) and python-xlib (python-xlib /
python3-xlib).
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
import stat
import struct
import subprocess
import sys
import tempfile
import time
import wave
import zlib

try:
    from Xlib import X, XK, display as xdisplay
    from Xlib.error import XError
    from Xlib.ext import xtest
except ImportError:  # pragma: no cover - depends on the machine
    sys.exit("python-xlib is required: install python-xlib (Arch) or python3-xlib (Debian/Ubuntu)")


SCREEN_WIDTH, SCREEN_HEIGHT = 2000, 1200

# An ALSA configuration with nothing in it but a silent default device. With
# ALSA_CONFIG_PATH pointing here, JUCE sees no sound cards and plays into
# "null"; with a private XDG_RUNTIME_DIR, PipeWire, PulseAudio and JACK clients
# find no server to connect to.
SILENT_ALSA_CONFIG = """\
pcm.!default {
    type null
}
"""


# --------------------------------------------------------------------------
# Private X server


class PrivateDisplay:
    """An Xvfb server on a free display number, stopped on exit."""

    def __init__(self, width: int, height: int):
        self.width, self.height = width, height
        self.process: subprocess.Popen | None = None
        self.name = ""
        self.connection = None

    def __enter__(self) -> "PrivateDisplay":
        read_end, write_end = os.pipe()
        self.process = subprocess.Popen(
            [
                "Xvfb", "-displayfd", str(write_end),
                "-screen", "0", f"{self.width}x{self.height}x24",
                "-nolisten", "tcp", "-noreset",
            ],
            pass_fds=(write_end,),
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            start_new_session=True,
        )
        os.close(write_end)
        number = b""
        with os.fdopen(read_end, "rb") as pipe:
            while not number.endswith(b"\n"):
                chunk = pipe.read(1)
                if not chunk:
                    break
                number += chunk
        if not number.strip():
            self.__exit__(None, None, None)
            raise RuntimeError("Xvfb did not start")
        self.name = ":" + number.decode().strip()
        self.connection = xdisplay.Display(self.name)
        return self

    def __exit__(self, *_exc) -> None:
        if self.connection is not None:
            self.connection.close()
            self.connection = None
        if self.process is not None:
            stop_process(self.process)
            self.process = None


# --------------------------------------------------------------------------
# Throwaway environment for each launch


class Sandbox:
    """A fresh home folder, runtime folder and silent sound setup."""

    def __init__(self, display_name: str):
        # Unix socket paths are limited to 108 bytes, so keep the root short.
        base = tempfile.gettempdir()
        if len(base) > 40:
            base = "/tmp"
        self.root = Path(tempfile.mkdtemp(prefix="dsvb-", dir=base))
        self.home = self.root / "home"
        self.runtime = self.root / "run"
        for folder in (self.home, self.runtime, self.home / ".config",
                       self.home / ".local/share", self.home / ".cache"):
            folder.mkdir(parents=True, exist_ok=True)
        self.runtime.chmod(0o700)
        self.alsa_config = self.root / "alsa.conf"
        self.alsa_config.write_text(SILENT_ALSA_CONFIG, encoding="utf-8")
        self.log = self.root / "app.log"

        env = {
            key: value
            for key, value in os.environ.items()
            if key not in {"WAYLAND_DISPLAY", "WAYLAND_SOCKET", "PULSE_SERVER", "PIPEWIRE_REMOTE", "JACK_DEFAULT_SERVER",
                           "XAUTHORITY", "SESSION_MANAGER", "DESKTOP_STARTUP_ID"}
        }
        env.update(
            {
                "DISPLAY": display_name,
                "QT_QPA_PLATFORM": "xcb",
                "GDK_BACKEND": "x11",
                "HOME": str(self.home),
                "XDG_CONFIG_HOME": str(self.home / ".config"),
                "XDG_DATA_HOME": str(self.home / ".local/share"),
                "XDG_CACHE_HOME": str(self.home / ".cache"),
                "XDG_RUNTIME_DIR": str(self.runtime),
                "ALSA_CONFIG_PATH": str(self.alsa_config),
                "DISHSOAP_AGENT_SOCKET": str(self.runtime / "agent.sock"),
                "DBUS_SESSION_BUS_ADDRESS": "disabled:",  # no desktop session bus
                "LANG": "C.UTF-8",
                "LC_ALL": "C.UTF-8",
            }
        )
        self.env = env

    def seed_daw_settings(self) -> None:
        """Skip the DAW's first-run welcome and guided tour."""
        folder = self.home / "Dish Soap"
        folder.mkdir(parents=True, exist_ok=True)
        (folder / "Dish Soap.settings").write_text(
            '<?xml version="1.0" encoding="UTF-8"?>\n\n'
            "<PROPERTIES>\n"
            '  <VALUE name="hasSeenWelcome" val="1"/>\n'
            '  <VALUE name="hasSeenGuidedTour" val="1"/>\n'
            "</PROPERTIES>\n",
            encoding="utf-8",
        )

    def log_tail(self, lines: int = 8) -> str:
        try:
            text = self.log.read_text(encoding="utf-8", errors="replace").strip().splitlines()
        except OSError:
            return ""
        return "\n".join(text[-lines:])

    def remove(self) -> None:
        subprocess.run(["rm", "-rf", "--", str(self.root)], check=False)


def launch(path: Path, args: list[str], sandbox: Sandbox) -> subprocess.Popen:
    with open(sandbox.log, "wb") as log:
        return subprocess.Popen(
            [str(path), *args],
            cwd=sandbox.home,
            env=sandbox.env,
            stdin=subprocess.DEVNULL,
            stdout=log,
            stderr=subprocess.STDOUT,
            start_new_session=True,  # its own process group: helpers stop with it
        )


def stop_process(process: subprocess.Popen) -> None:
    """Stop a process this script started, and anything it started."""
    if process.poll() is None:
        try:
            os.killpg(process.pid, signal.SIGTERM)
        except ProcessLookupError:
            pass
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            pass
    try:
        os.killpg(process.pid, signal.SIGKILL)  # helpers left in the group
    except ProcessLookupError:
        pass
    if process.poll() is None:
        process.wait(timeout=5)


# --------------------------------------------------------------------------
# Windows, input and pixels


class Screen:
    def __init__(self, connection):
        self.d = connection
        self.root = connection.screen().root
        self.pid_atom = connection.intern_atom("_NET_WM_PID")
        self._format = self._pixel_format()

    # -- windows --------------------------------------------------------

    def windows(self, pid: int) -> list[tuple[object, tuple[int, int, int, int]]]:
        """Viewable top-level windows owned by `pid`, as (window, rectangle)."""
        found = []
        for window in self.root.query_tree().children:
            try:
                if window.get_attributes().map_state != X.IsViewable:
                    continue
                prop = window.get_full_property(self.pid_atom, X.AnyPropertyType)
                if prop is None or not prop.value or int(prop.value[0]) != pid:
                    continue
                found.append((window, self.rectangle(window)))
            except XError:
                continue  # the window went away while being looked at
        return found

    def rectangle(self, window) -> tuple[int, int, int, int]:
        geometry = window.get_geometry()
        origin = window.translate_coords(self.root, 0, 0)
        return (-origin.x, -origin.y, geometry.width, geometry.height)

    def wait_for_window(self, process: subprocess.Popen, timeout: float,
                        exclude: set[int] = frozenset()):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if process.poll() is not None:
                raise RuntimeError(f"exited with status {process.returncode} before opening a window")
            candidates = [
                (rect[2] * rect[3], window)
                for window, rect in self.windows(process.pid)
                if window.id not in exclude and rect[2] >= 160 and rect[3] >= 120
            ]
            if candidates:
                return max(candidates, key=lambda item: item[0])[1]
            time.sleep(0.15)
        raise TimeoutError(f"no window appeared within {timeout:g}s")

    def keep_on_screen(self, window) -> None:
        x, y, width, height = self.rectangle(window)
        if x < 0 or y < 0 or x + width > SCREEN_WIDTH or y + height > SCREEN_HEIGHT:
            window.configure(x=0, y=0)
            self.d.sync()
            time.sleep(0.3)

    # -- input ----------------------------------------------------------

    def _move(self, x: int, y: int) -> None:
        xtest.fake_input(self.d, X.MotionNotify, x=x, y=y)
        self.d.sync()

    def park_pointer(self) -> None:
        """Move the pointer off every window, so nothing shows a hover state."""
        self._move(SCREEN_WIDTH - 1, SCREEN_HEIGHT - 1)

    def click(self, window, x: int, y: int, settle: float = 0.7) -> None:
        left, top, _, _ = self.rectangle(window)
        self._move(left + x, top + y)
        time.sleep(0.08)
        xtest.fake_input(self.d, X.ButtonPress, 1)
        self.d.sync()
        time.sleep(0.05)
        xtest.fake_input(self.d, X.ButtonRelease, 1)
        self.d.sync()
        time.sleep(settle)

    def drag(self, window, start: tuple[int, int], end: tuple[int, int], shift: bool = False) -> None:
        left, top, _, _ = self.rectangle(window)
        shift_key = self.d.keysym_to_keycode(XK.string_to_keysym("Shift_L"))
        self._move(left + start[0], top + start[1])
        time.sleep(0.08)
        if shift:
            xtest.fake_input(self.d, X.KeyPress, shift_key)
        xtest.fake_input(self.d, X.ButtonPress, 1)
        self.d.sync()
        for step in range(1, 13):
            fraction = step / 12.0
            self._move(round(left + start[0] + (end[0] - start[0]) * fraction),
                       round(top + start[1] + (end[1] - start[1]) * fraction))
            time.sleep(0.015)
        xtest.fake_input(self.d, X.ButtonRelease, 1)
        if shift:
            xtest.fake_input(self.d, X.KeyRelease, shift_key)
        self.d.sync()
        time.sleep(0.7)

    def key(self, name: str) -> None:
        code = self.d.keysym_to_keycode(XK.string_to_keysym(name))
        xtest.fake_input(self.d, X.KeyPress, code)
        self.d.sync()
        time.sleep(0.03)
        xtest.fake_input(self.d, X.KeyRelease, code)
        self.d.sync()
        time.sleep(0.35)

    # -- pixels ---------------------------------------------------------

    def _pixel_format(self) -> tuple[int, int, int, int]:
        """Byte offsets of red, green and blue in a root-window pixel, and its size."""
        screen = self.d.screen()
        visual = next(
            v for depth in screen.allowed_depths for v in depth.visuals
            if v.visual_id == screen.root_visual
        )
        bits = next(f.bits_per_pixel for f in self.d.display.info.pixmap_formats
                    if f.depth == screen.root_depth)
        if bits != 32:
            raise RuntimeError(f"unsupported {bits}-bit root window pixels")
        lsb_first = self.d.display.info.image_byte_order == X.LSBFirst

        def offset(mask: int) -> int:
            shift = (mask & -mask).bit_length() - 1
            byte = shift // 8
            return byte if lsb_first else 3 - byte

        return offset(visual.red_mask), offset(visual.green_mask), offset(visual.blue_mask), 4

    def grab(self, window) -> tuple[int, int, bytes]:
        """The window's pixels as packed RGB, read from the screen."""
        x, y, width, height = self.rectangle(window)
        raw = self.root.get_image(x, y, width, height, X.ZPixmap, 0xFFFFFFFF).data
        red, green, blue, size = self._format
        rgb = bytearray(width * height * 3)
        rgb[0::3] = raw[red::size]
        rgb[1::3] = raw[green::size]
        rgb[2::3] = raw[blue::size]
        return width, height, bytes(rgb)

    def grab_settled(self, window, timeout: float, still_for: float = 1.2) -> tuple[int, int, bytes, bool]:
        """Grab once the window's pixels have held still for `still_for` seconds.

        The span is long enough to see a text caret blink. If the window is
        still changing when `timeout` ends, the last grab is returned as
        unsettled.
        """
        self.park_pointer()
        time.sleep(0.3)
        deadline = time.monotonic() + timeout
        previous = self.grab(window)
        still_since = time.monotonic()
        while True:
            time.sleep(0.3)
            current = self.grab(window)
            now = time.monotonic()
            if current != previous:
                previous, still_since = current, now
            elif now - still_since >= still_for:
                return (*current, True)
            if now >= deadline:
                return (*current, False)


def write_png(path: Path, width: int, height: int, rgb: bytes) -> None:
    stride = width * 3
    rows = b"".join(b"\x00" + rgb[row * stride:(row + 1) * stride] for row in range(height))

    def chunk(kind: bytes, body: bytes) -> bytes:
        return (struct.pack(">I", len(body)) + kind + body
                + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF))

    temporary = path.with_name(path.name + ".tmp")
    temporary.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(rows, 9))
        + chunk(b"IEND", b"")
    )
    temporary.replace(path)


# --------------------------------------------------------------------------
# Fixtures and application list


def slug(text: str) -> str:
    return re.sub(r"[^a-z0-9]+", "-", text.lower()).strip("-")


# Dish Soap Audio's Batch window shows its output folder, next to the open
# file, so the fixture lives at the same path on every run and every machine.
FIXTURE_FOLDER = Path("/tmp/dish-soap-visual-baseline")


def fixture_folder() -> Path:
    try:
        FIXTURE_FOLDER.mkdir(mode=0o700)
    except FileExistsError:
        info = FIXTURE_FOLDER.lstat()
        if not stat.S_ISDIR(info.st_mode) or info.st_uid != os.getuid():
            raise RuntimeError(f"{FIXTURE_FOLDER} exists and is not a folder of yours") from None
    return FIXTURE_FOLDER


def make_audio_editor_fixture() -> Path:
    """Deterministic harmonic sections plus a chirp, as the macOS set uses."""
    path = fixture_folder() / "dish-soap-visual-spectrum.wav"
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


def find_config(build: Path, wanted: str | None) -> str:
    configs = [wanted] if wanted is not None else ["Release", "RelWithDebInfo", "Debug", "MinSizeRel", ""]
    for config in configs:
        if (build / "src/app/DishSoapApp_artefacts" / config / "Dish Soap").is_file():
            return config
    raise FileNotFoundError(
        f"no built Dish Soap below {build}; build it first, e.g. `cmake --build {build.name}`"
    )


def app_paths(build: Path, config: str) -> list[Path]:
    primary = [
        build / "src/app/DishSoapApp_artefacts" / config / "Dish Soap",
        build / "src/audio/DishSoapAudio_artefacts" / config / "Dish Soap Audio",
    ]
    standalone = "/".join(part for part in (config, "Standalone") if part)
    plugins = sorted(
        (path for path in (build / "src/plugins").glob(f"*_artefacts/{standalone}/*")
         if path.is_file() and os.access(path, os.X_OK)),
        key=lambda path: path.name.casefold(),
    )
    return [path for path in primary + plugins if path.is_file()]


# --------------------------------------------------------------------------
# Capture


class Recorder:
    def __init__(self, screen: Screen, output: Path, repo: Path, settle: float):
        self.screen = screen
        self.output = output
        self.repo = repo
        self.settle = settle
        self.captures: list[dict] = []
        self.unsettled: list[str] = []

    def capture(self, app: Path, window, name: str, filename: str) -> None:
        self.screen.keep_on_screen(window)
        width, height, rgb, settled = self.screen.grab_settled(window, self.settle)
        write_png(self.output / filename, width, height, rgb)
        if not settled:
            self.unsettled.append(name)
            print(f"  note: {name} was still changing after {self.settle:g}s", flush=True)
        try:
            application = str(app.relative_to(self.repo))
        except ValueError:
            application = str(app)
        entry = {
            "name": name,
            "application": application,
            "image": filename,
            "windowPoints": {"width": width, "height": height},
            "sha256": hashlib.sha256((self.output / filename).read_bytes()).hexdigest(),
        }
        if not settled:
            # Something on it keeps moving (Keys' rotary speaker, say), so a
            # fresh capture will not match this one pixel for pixel.
            entry["animated"] = True
        self.captures.append(entry)


# Window coordinates below are inside the client area: there is no window
# manager, so there is no title bar above it. JUCE standalone plugins draw their
# own title bar inside the window, so their coordinates match the macOS script.

# Every place the DAW capture run clicks, in one table. These follow the shell
# layout, so a change to the shell means new numbers here and nowhere else.
DAW_POINTS = {
    # Arrange / Mix / Edit on the rail down the left edge.
    "workspace_arrange": (32, 96),
    "workspace_mix": (32, 152),
    "workspace_edit": (32, 208),
    # A Shift-drag along the ruler makes a time selection.
    "ruler_drag_start": (818, 120),
    "ruler_drag_end": (1138, 120),
    # Track 1's FX button, in its mixer strip in the dock.
    "track1_fx": (530, 648),
    # "Plugins..." at the foot of the Devices panel, and the manager's close button.
    "devices_plugins": (299, 697),
    "plugin_manager_close": (966, 118),
    # "+ Effect" in the Devices panel.
    "devices_add_effect": (208, 532),
}


def capture_daw(rec: Recorder, app: Path, window) -> None:
    screen = rec.screen
    at = DAW_POINTS
    rec.capture(app, window, "Dish Soap — Arrange", "dish-soap.png")

    for surface in ("Mix", "Edit"):
        screen.click(window, *at[f"workspace_{surface.lower()}"])
        rec.capture(app, window, f"Dish Soap — {surface}", f"dish-soap-{surface.lower()}.png")

    # Back to Arrange for the time selection.
    screen.click(window, *at["workspace_arrange"])
    screen.drag(window, at["ruler_drag_start"], at["ruler_drag_end"], shift=True)
    rec.capture(app, window, "Dish Soap — Time Selection", "dish-soap-time-selection.png")

    # Track 1's FX button opens its chain in the Devices column.
    screen.click(window, *at["track1_fx"], settle=1.0)
    rec.capture(app, window, "Dish Soap — Devices", "dish-soap-devices.png")

    # "Plugins..." opens the plug-in manager.
    screen.click(window, *at["devices_plugins"], settle=1.0)
    rec.capture(app, window, "Dish Soap — Plugin Manager", "dish-soap-plugin-manager.png")
    screen.click(window, *at["plugin_manager_close"])

    # "+ Effect" opens the plug-in browser aimed at the first effect slot.
    screen.click(window, *at["devices_add_effect"], settle=1.0)
    rec.capture(app, window, "Dish Soap — Plugin Browser · Effect Destination",
                "dish-soap-plugin-browser-effect.png")


def capture_audio_editor(rec: Recorder, app: Path, window, process: subprocess.Popen,
                         timeout: float) -> None:
    screen = rec.screen
    screen.click(window, 470, 39, settle=1.0)  # View: Spectral
    rec.capture(app, window, "Dish Soap Audio — Spectral", "dish-soap-audio-spectral.png")

    screen.click(window, 671, 39)  # Process: Batch opens a window of its own
    batch = screen.wait_for_window(process, timeout, exclude={window.id})
    time.sleep(0.8)
    rec.capture(app, batch, "Dish Soap Audio — Batch", "dish-soap-audio-batch.png")


def capture_keys(rec: Recorder, app: Path, window) -> None:
    rec.screen.click(window, 940, 55)  # the engine menu
    rec.screen.key("Down")             # Organ
    rec.screen.key("Return")
    rec.capture(app, window, "Dish Soap Keys — Organ", "dish-soap-keys-organ.png")


def capture_sampler(rec: Recorder, app: Path, window) -> None:
    rec.screen.click(window, 440, 456)  # Granular
    rec.screen.click(window, 85, 553)   # Advanced: the window grows
    time.sleep(0.8)
    rec.capture(app, window, "Dish Soap Sampler — Granular", "dish-soap-sampler-granular.png")


def capture_application(rec: Recorder, app: Path, sandbox: Sandbox, timeout: float) -> None:
    name = app.name
    args: list[str] = []
    if name == "Dish Soap":
        sandbox.seed_daw_settings()
    fixture = None
    if name == "Dish Soap Audio":
        fixture = make_audio_editor_fixture()
        args = [str(fixture)]

    process = launch(app, args, sandbox)
    try:
        try:
            window = rec.screen.wait_for_window(process, timeout)
        except RuntimeError as error:
            if name == "Dish Soap Audio":
                raise RuntimeError(
                    f"{error}; Dish Soap Audio allows one copy at a time, so close any open one"
                ) from error
            raise
        # The DAW starts behind a splash while its engine and first plug-in
        # scan start; SplashScreen always hands over within its 12 s safety
        # timeout plus a short hold. Other apps only need layout to settle.
        time.sleep(15.0 if name == "Dish Soap" else 0.8)
        window = rec.screen.wait_for_window(process, timeout)

        if name == "Dish Soap":
            capture_daw(rec, app, window)
            return
        rec.capture(app, window, name, slug(name) + ".png")
        if name == "Dish Soap Audio":
            capture_audio_editor(rec, app, window, process, timeout)
        elif name == "Dish Soap Keys":
            capture_keys(rec, app, window)
        elif name == "Dish Soap Sampler":
            capture_sampler(rec, app, window)
    finally:
        stop_process(process)
        if fixture is not None:
            fixture.unlink(missing_ok=True)
            try:
                fixture.parent.rmdir()
            except OSError:
                pass


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", default="build", help="CMake build directory (default: build)")
    parser.add_argument("--config", help="build configuration folder, e.g. Release (default: found)")
    parser.add_argument("--output", default="tests/visual-baseline/linux",
                        help="baseline output directory")
    parser.add_argument("--match", help="capture only app names containing this text")
    parser.add_argument("--exact", help="capture only the application with this exact name")
    parser.add_argument("--timeout", type=float, default=20.0, help="window timeout per app")
    parser.add_argument("--settle", type=float, default=6.0,
                        help="longest wait for a window's pixels to stop changing")
    args = parser.parse_args()

    repo = Path(__file__).resolve().parents[1]
    build = (repo / args.build).resolve()
    output = (repo / args.output).resolve()

    config = find_config(build, args.config)
    apps = app_paths(build, config)
    if args.exact:
        apps = [app for app in apps if app.name.casefold() == args.exact.casefold()]
    if args.match:
        apps = [app for app in apps if args.match.casefold() in app.name.casefold()]
    if not apps:
        parser.error("the name filter did not select any built applications")
    output.mkdir(parents=True, exist_ok=True)

    failures = []
    with PrivateDisplay(SCREEN_WIDTH, SCREEN_HEIGHT) as server:
        print(f"Private display {server.name} ({SCREEN_WIDTH}x{SCREEN_HEIGHT})", flush=True)
        rec = Recorder(Screen(server.connection), output, repo, args.settle)
        for index, app in enumerate(apps, 1):
            print(f"[{index:02d}/{len(apps):02d}] {app.name}", flush=True)
            sandbox = Sandbox(server.name)
            try:
                capture_application(rec, app, sandbox, args.timeout)
            except Exception as error:  # continue so one app cannot hide the rest
                detail = sandbox.log_tail()
                failures.append({"name": app.name, "error": str(error)})
                print(f"  FAILED: {error}", file=sys.stderr, flush=True)
                if detail:
                    print("  " + detail.replace("\n", "\n  "), file=sys.stderr, flush=True)
            finally:
                sandbox.remove()

    captures = rec.captures
    manifest_path = output / "manifest.json"
    if (args.match or args.exact) and manifest_path.exists():
        previous = json.loads(manifest_path.read_text(encoding="utf-8"))
        selected_names = {app.name for app in apps}

        # The same application built into another folder (build, build-linux)
        # is still the same application: match on its name, not its path, and
        # keep the path the manifest already records for it so a focused
        # refresh does not rewrite unrelated lines.
        def app_name(item: dict) -> str:
            return Path(item.get("application", "")).name

        recorded_paths = {app_name(item): item.get("application")
                          for item in previous.get("captures", [])}
        for item in captures:
            item["application"] = recorded_paths.get(app_name(item)) or item["application"]
        captures = [
            item for item in previous.get("captures", [])
            if app_name(item) not in selected_names
        ] + captures
        failures = [
            item for item in previous.get("failures", [])
            if item.get("name") not in selected_names
        ] + failures

    captures.sort(key=lambda item: item["name"].casefold())
    manifest = {
        "schemaVersion": 1,
        "platform": "Linux",
        "capture": "Xvfb top-level window client area, no window manager",
        "captures": captures,
        "failures": failures,
    }
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"Captured {len(rec.captures)} surface(s) from {len(apps)} application(s) in {output}")
    if rec.unsettled:
        print("Still changing when captured: " + ", ".join(rec.unsettled))
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
