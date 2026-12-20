#!/usr/bin/env python3
"""Tests for web_smoke_test and the sokol branch of web.mk.

Chrome is a fake executable here: it really fetches the page and the wasm
from the smoke test's own server on port 0, then writes the screenshot and
browser profile the test asked for. That keeps CI free of a browser and a
toolchain while still running the detection logic end to end, including the
ways a web build actually breaks.

Run: python3 -m unittest test_web_smoke (in tools/).
"""

from __future__ import annotations

import os
import stat
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
sys.path.insert(0, str(TOOLS))

import web_smoke_test as smoke  # noqa: E402


def png(width, height, pixel, filter_type=0, channels=3):
    """Encode a PNG, applying one filter the way Chrome's encoder would."""
    rows = [[pixel(x, y) for x in range(width)] for y in range(height)]
    raw = bytearray()
    previous = bytearray(width * channels)
    for y in range(height):
        line = bytearray()
        for color in rows[y]:
            line += bytes(color[:channels] if channels == 3
                          else (*color[:3], 255))
        encoded = bytearray(line)
        for i in range(len(line)):
            left = line[i - channels] if i >= channels else 0
            up = previous[i]
            up_left = previous[i - channels] if i >= channels else 0
            if filter_type == 1:
                encoded[i] = (line[i] - left) & 0xFF
            elif filter_type == 2:
                encoded[i] = (line[i] - up) & 0xFF
            elif filter_type == 3:
                encoded[i] = (line[i] - (left + up) // 2) & 0xFF
            elif filter_type == 4:
                guess = left + up - up_left
                distances = (abs(guess - left), abs(guess - up),
                             abs(guess - up_left))
                encoded[i] = (line[i] - (left, up, up_left)[
                    distances.index(min(distances))]) & 0xFF
        raw.append(filter_type)
        raw += encoded
        previous = line

    def chunk(kind, body):
        return (struct.pack(">I", len(body)) + kind + body
                + struct.pack(">I", zlib.crc32(kind + body)))

    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8,
                                         2 if channels == 3 else 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw)))
            + chunk(b"IEND", b""))


FAKE_CHROME = r'''#!/usr/bin/env python3
import os, sys, urllib.request, urllib.error
from pathlib import Path

args = sys.argv[1:]
url = args[-1]
shot = next(a.split("=", 1)[1] for a in args if a.startswith("--screenshot="))
profile = Path(next(a.split("=", 1)[1] for a in args
                    if a.startswith("--user-data-dir=")))
mode = os.environ.get("FAKE_CHROME_MODE", "good")
base = url.split("?")[0].rsplit("/", 1)[0]
def get(name):
    try:
        urllib.request.urlopen(base + "/" + name, timeout=5).read()
    except urllib.error.HTTPError:
        pass
get("index.html")
if mode != "no-wasm":
    get("index.wasm")
if mode == "404":
    get("missing.data")
if mode == "exception":
    print("Uncaught RuntimeError: unreachable", file=sys.stderr)
if mode != "no-shot":
    Path(shot).write_bytes(Path(os.environ["FAKE_CHROME_PNG"]).read_bytes())
profile.mkdir(parents=True, exist_ok=True)
if mode != "no-save":
    (profile / "localstorage").write_bytes(b"my_save_v2\x00UlBMMg==")
'''


class SmokeTest(unittest.TestCase):
    def setUp(self):
        self.work = Path(tempfile.mkdtemp(prefix="web-smoke-test-"))
        self.web = self.work / "web"
        self.web.mkdir()
        (self.web / "index.html").write_text("<canvas id=canvas></canvas>")
        (self.web / "index.js").write_text("// glue")
        (self.web / "index.wasm").write_bytes(b"\x00asm\x01\x00\x00\x00")
        self.chrome = self.work / "fake-chrome"
        self.chrome.write_text(FAKE_CHROME)
        self.chrome.chmod(self.chrome.stat().st_mode | stat.S_IEXEC)
        self.colorful = self.work / "colorful.png"
        self.colorful.write_bytes(png(40, 30, lambda x, y: (x * 6, y * 8, 90)))

    def run_smoke(self, mode="good", image=None, extra=()):
        os.environ["FAKE_CHROME_MODE"] = mode
        os.environ["FAKE_CHROME_PNG"] = str(image or self.colorful)
        return smoke.main(["--dir", str(self.web), "--chrome", str(self.chrome),
                           *extra])

    def test_good_build_passes(self):
        self.assertEqual(self.run_smoke(extra=["--query", "testsave=1",
                                               "--expect-storage", "my_save_v2",
                                               "--expect-storage", "UlBMM"]), 0)

    def test_blank_canvas_fails(self):
        blank = self.work / "blank.png"
        blank.write_bytes(png(40, 30, lambda x, y: (0, 0, 0)))
        self.assertEqual(self.run_smoke(image=blank), 1)

    def test_js_exception_fails(self):
        self.assertEqual(self.run_smoke(mode="exception"), 1)

    def test_missing_wasm_request_fails(self):
        self.assertEqual(self.run_smoke(mode="no-wasm"), 1)

    def test_http_error_fails(self):
        self.assertEqual(self.run_smoke(mode="404"), 1)

    def test_missing_save_fails_only_when_expected(self):
        self.assertEqual(self.run_smoke(mode="no-save"), 0)
        self.assertEqual(
            self.run_smoke(mode="no-save",
                           extra=["--expect-storage", "my_save_v2"]), 1)

    def test_no_screenshot_fails(self):
        self.assertEqual(self.run_smoke(mode="no-shot"), 1)

    def test_missing_or_fake_artifact_fails(self):
        (self.web / "index.wasm").write_bytes(b"not wasm at all")
        self.assertEqual(self.run_smoke(), 1)
        (self.web / "index.wasm").unlink()
        self.assertEqual(self.run_smoke(), 1)

    def test_missing_chrome_fails(self):
        self.assertEqual(smoke.main(["--dir", str(self.web), "--chrome",
                                     str(self.work / "nope")]), 1)

    def test_markers_must_share_a_file(self):
        profile = self.work / "profile"
        profile.mkdir()
        (profile / "a").write_bytes(b"my_save_v2")
        (profile / "b").write_bytes(b"UlBMM")
        self.assertFalse(smoke.profile_contains(
            profile, [b"my_save_v2", b"UlBMM"]))
        (profile / "a").write_bytes(b"my_save_v2 UlBMM")
        self.assertTrue(smoke.profile_contains(
            profile, [b"my_save_v2", b"UlBMM"]))


class PngTest(unittest.TestCase):
    def setUp(self):
        self.work = Path(tempfile.mkdtemp(prefix="web-smoke-png-"))

    def test_every_filter_decodes_to_the_same_colors(self):
        for filter_type in range(5):
            for channels in (3, 4):
                path = self.work / f"f{filter_type}-{channels}.png"
                path.write_bytes(png(17, 11, lambda x, y: (x * 13 % 256,
                                                           y * 29 % 256,
                                                           (x + y) % 7),
                                     filter_type, channels))
                colors, width, height = smoke.count_png_colors(path)
                self.assertEqual((width, height), (17, 11))
                self.assertEqual(colors, len({(x * 13 % 256, y * 29 % 256,
                                               (x + y) % 7)
                                              for x in range(17)
                                              for y in range(11)}))

    def test_garbage_is_refused(self):
        path = self.work / "x.png"
        path.write_bytes(b"GIF89a not a png")
        with self.assertRaises(smoke.Failure):
            smoke.count_png_colors(path)


class WebMkTest(unittest.TestCase):
    """What make would run, since CI has no Emscripten."""

    def make(self, text, target="-n web-test"):
        work = Path(tempfile.mkdtemp(prefix="web-mk-test-"))
        (work / "src").mkdir()
        (work / "src" / "main.cpp").write_text("int main() {}\n")
        (work / "src" / "sokol_impl.cpp").write_text("// impl\n")
        (work / "vendor").mkdir()
        (work / "vendor" / "yyjson.c").write_text("int x;\n")
        (work / "raylib-src" / "src").mkdir(parents=True)
        (work / "raylib-src" / "src" / "libraylib.a").write_bytes(b"!<arch>")
        (work / "Makefile").write_text(
            text + f"\ninclude {ROOT / 'tools' / 'web.mk'}\n")
        return subprocess.run(["make", "-C", str(work), *target.split()],
                              capture_output=True, text=True)

    def test_sokol_branch(self):
        result = self.make("WEB_BACKEND := sokol\nWEB_NAME := demo\n"
                           "WEB_SRCS := src/main.cpp vendor/yyjson.c\n"
                           "WEB_RESOURCES_DIR :=\n")
        out = result.stdout + result.stderr
        self.assertEqual(result.returncode, 0, out)
        self.assertIn("-DAFTER_HOURS_USE_SOKOL", out)
        self.assertIn("-sUSE_WEBGL2=1", out)
        self.assertIn("-sALLOW_MEMORY_GROWTH=1", out)
        self.assertIn("sokol_impl.cc", out)
        self.assertIn("-std=c99", out)
        self.assertIn("-MD -MP -MF", out)
        self.assertIn("web_smoke_test.py", out)
        self.assertNotIn("ASYNCIFY", out)
        self.assertNotIn("libraylib", out)
        self.assertNotIn("--preload-file", out)

    def test_raylib_flags_are_unchanged(self):
        result = self.make("WEB_NAME := demo\nWEB_SRCS := src/main.cpp\n"
                           "WEB_RESOURCES_DIR :=\n"
                           "RAYLIB_WEB_SRC := raylib-src\n")
        out = result.stdout + result.stderr
        self.assertEqual(result.returncode, 0, out)
        self.assertIn("-sASYNCIFY", out)
        self.assertIn("HEAPF32", out)
        self.assertIn("-DAFTER_HOURS_USE_RAYLIB", out)
        self.assertNotIn("ALLOW_MEMORY_GROWTH", out)
        self.assertNotIn("sokol_impl", out)

    def test_bad_backend_and_sources_are_refused(self):
        for text in ("WEB_BACKEND := vulkan\nWEB_SRCS := src/main.cpp\n",
                     "WEB_BACKEND := sokol\nWEB_SRCS := src/main.h\n",
                     "WEB_BACKEND := sokol\n"):
            result = self.make(text)
            self.assertNotEqual(result.returncode, 0, text)

    def test_a_named_impl_is_not_added_twice(self):
        result = self.make("WEB_BACKEND := sokol\n"
                           "WEB_SRCS := src/main.cpp src/sokol_impl.cpp\n"
                           "WEB_RESOURCES_DIR :=\n")
        out = result.stdout + result.stderr
        self.assertEqual(result.returncode, 0, out)
        self.assertNotIn("examples/web/sokol_impl.cc", out)


if __name__ == "__main__":
    unittest.main()
