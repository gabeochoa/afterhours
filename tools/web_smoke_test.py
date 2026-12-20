#!/usr/bin/env python3
"""Boot a web build in headless Chrome and fail if it isn't really running.

    python3 tools/web_smoke_test.py --dir output/web
    python3 tools/web_smoke_test.py --dir output/web --query testsave=1 \\
        --expect-storage replant_save_v2 --expect-storage UlBMM

A wasm build that links proves very little: the canvas can be blank, a JS
exception can stop the first frame, and a save can quietly go nowhere. This
serves the directory itself (so it also sees the requests the page made),
loads it, and checks the artifacts, the browser log, the HTTP status of
every request, the pixels in the screenshot, and any localStorage markers
the game says its first run should leave behind.

Standard library only, including the PNG reader. The donor in
plant-the-wasteland used Pillow when it happened to be installed and fell
back to a file-size guess when it wasn't, which is exactly the sort of check
that passes on a blank canvas.
"""

from __future__ import annotations

import argparse
import glob
import http.server
import os
import shutil
import socketserver
import struct
import subprocess
import sys
import tempfile
import threading
import zlib
from pathlib import Path

BAD_LOG = ("Uncaught", "WebGL context lost", "failed to compile",
           "Aborted(", "RuntimeError")


class Failure(Exception):
    pass


def find_chrome(given: str | None = None) -> str | None:
    if given:
        return given if os.path.exists(given) or shutil.which(given) else None
    home = os.path.expanduser("~")
    candidates = [os.environ.get("CHROME", ""), "google-chrome", "chromium",
                  "chromium-browser"]
    for arch in ("chrome-mac-arm64", "chrome-mac-x64"):
        candidates += glob.glob(os.path.join(
            home, f"chrome-for-testing-*/{arch}/"
                  "Google Chrome for Testing.app/Contents/MacOS/"
                  "Google Chrome for Testing"))
    candidates.append(
        "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome")
    for candidate in candidates:
        if not candidate:
            continue
        if os.path.isabs(candidate):
            if os.path.exists(candidate):
                return candidate
        elif shutil.which(candidate):
            return shutil.which(candidate)
    return None


def check_artifacts(directory: Path, stem: str) -> None:
    for name in (f"{stem}.html", f"{stem}.js", f"{stem}.wasm"):
        if not (directory / name).is_file():
            raise Failure(f"missing {directory / name} (did make web run?)")
    if (directory / f"{stem}.wasm").read_bytes()[:4] != b"\x00asm":
        raise Failure(f"{stem}.wasm has no wasm magic")


def log_failures(log: str) -> list[str]:
    lowered = log.lower()
    return [bad for bad in BAD_LOG if bad.lower() in lowered]


def count_png_colors(path: Path) -> tuple[int, int, int]:
    """(colors, width, height) for an 8-bit RGB/RGBA non-interlaced PNG."""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise Failure(f"{path} is not a PNG")
    width = height = depth = color_type = interlace = None
    compressed = bytearray()
    offset = 8
    while offset + 12 <= len(data):
        length, kind = struct.unpack(">I4s", data[offset:offset + 8])
        body = data[offset + 8:offset + 8 + length]
        offset += 12 + length
        if kind == b"IHDR":
            width, height, depth, color_type, _, _, interlace = struct.unpack(
                ">IIBBBBB", body)
        elif kind == b"IDAT":
            compressed += body
        elif kind == b"IEND":
            break
    if width is None or not compressed:
        raise Failure(f"{path} has no image data")
    if depth != 8 or color_type not in (2, 6) or interlace:
        raise Failure(f"{path}: unsupported PNG (depth={depth} "
                      f"color_type={color_type} interlace={interlace})")
    channels = 3 if color_type == 2 else 4
    raw = zlib.decompress(bytes(compressed))
    stride = width * channels
    if len(raw) < height * (stride + 1):
        raise Failure(f"{path} is truncated")

    colors: set[bytes] = set()
    previous = bytearray(stride)
    at = 0
    for _ in range(height):
        filter_type = raw[at]
        line = bytearray(raw[at + 1:at + 1 + stride])
        at += stride + 1
        for i in range(stride):
            left = line[i - channels] if i >= channels else 0
            up = previous[i]
            up_left = previous[i - channels] if i >= channels else 0
            if filter_type == 1:
                line[i] = (line[i] + left) & 0xFF
            elif filter_type == 2:
                line[i] = (line[i] + up) & 0xFF
            elif filter_type == 3:
                line[i] = (line[i] + (left + up) // 2) & 0xFF
            elif filter_type == 4:
                guess = left + up - up_left
                distances = (abs(guess - left), abs(guess - up),
                             abs(guess - up_left))
                line[i] = (line[i] + (left, up, up_left)[
                    distances.index(min(distances))]) & 0xFF
            elif filter_type != 0:
                raise Failure(f"{path}: unknown PNG filter {filter_type}")
        for x in range(0, stride, channels):
            colors.add(bytes(line[x:x + 3]))
        previous = line
    return len(colors), width, height


def profile_contains(profile: Path, markers: list[bytes]) -> bool:
    """True when one profile file holds every marker, the way a save does."""
    for path in profile.rglob("*"):
        if not path.is_file():
            continue
        try:
            data = path.read_bytes()
        except OSError:
            continue
        if all(marker in data for marker in markers):
            return True
    return False


class RecordingHandler(http.server.SimpleHTTPRequestHandler):
    requests: list[tuple[str, int]] = []

    def log_message(self, format, *args):  # noqa: A002 - stdlib's name
        pass

    def send_response(self, code, message=None):
        # Only real requests count; send_error comes back through here too.
        if getattr(self, "path", None):
            self.requests.append((self.path, code))
        super().send_response(code, message)


class LocalServer(http.server.ThreadingHTTPServer):
    def server_bind(self):
        # HTTPServer looks the host up by name here, which took 35 seconds on
        # one machine for a server that only ever talks to 127.0.0.1.
        socketserver.TCPServer.server_bind(self)
        self.server_name, self.server_port = self.server_address[:2]


def serve(directory: Path):
    RecordingHandler.requests = []

    def handler(*args, **kwargs):
        return RecordingHandler(*args, directory=str(directory), **kwargs)

    server = LocalServer(("127.0.0.1", 0), handler)
    threading.Thread(target=server.serve_forever,
                     kwargs={"poll_interval": 0.05}, daemon=True).start()
    return server, server.server_address[1]


def run(args) -> int:
    directory = Path(args.dir).resolve()
    try:
        check_artifacts(directory, args.stem)
        chrome = find_chrome(args.chrome)
        if not chrome:
            raise Failure("no Chrome/Chromium found (set CHROME, or pass --chrome)")

        work = Path(tempfile.mkdtemp(prefix="afterhours-web-smoke-"))
        shot = Path(args.screenshot) if args.screenshot else work / "shot.png"
        profile = work / "profile"
        server, port = serve(directory)
        url = f"http://127.0.0.1:{port}/{args.stem}.html"
        if args.query:
            url += "?" + args.query.lstrip("?")
        command = [
            chrome, "--headless=new", f"--user-data-dir={profile}",
            "--disable-gpu-sandbox", "--no-sandbox", "--use-gl=angle",
            "--use-angle=swiftshader", f"--window-size={args.window_size}",
            f"--virtual-time-budget={args.virtual_time_budget}",
            "--enable-logging=stderr", "--v=0", f"--screenshot={shot}", url,
        ]
        try:
            process = subprocess.run(command, capture_output=True, text=True,
                                     timeout=args.timeout)
        except subprocess.TimeoutExpired:
            raise Failure(f"Chrome timed out after {args.timeout}s")
        finally:
            server.shutdown()
            server.server_close()
        log = (process.stdout or "") + (process.stderr or "")

        served = [path for path, _ in RecordingHandler.requests]
        if not any(args.stem + ".wasm" in path for path in served):
            raise Failure(f"the page never asked for {args.stem}.wasm; "
                          f"it asked for {served or 'nothing'}\n{log[-2000:]}")
        errors = [(path, code) for path, code in RecordingHandler.requests
                  if code >= 400 and "favicon" not in path]
        if errors:
            raise Failure(f"the server answered with errors: {errors}")
        bad = log_failures(log)
        if bad:
            raise Failure(f"browser log contains {bad}\n{log[-2000:]}")
        if not shot.is_file():
            raise Failure(f"no screenshot produced\n{log[-2000:]}")
        colors, width, height = count_png_colors(shot)
        if colors < args.min_colors:
            raise Failure(f"canvas looks blank ({colors} colors in "
                          f"{width}x{height}, wanted {args.min_colors})")
        if args.expect_storage:
            markers = [text.encode() for text in args.expect_storage]
            if not profile_contains(profile, markers):
                raise Failure("no localStorage entry holding "
                              f"{args.expect_storage} after the first run")
        print(f"WEB_SMOKE PASS: booted {args.stem}.html, {width}x{height}, "
              f"{colors} colors, {len(served)} requests"
              + (", save persists in the browser profile"
                 if args.expect_storage else ""))
        return 0
    except Failure as failure:
        print(f"WEB_SMOKE FAIL: {failure}", file=sys.stderr)
        return 1


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--dir", required=True, help="the built web directory")
    parser.add_argument("--stem", default="index",
                        help="basename of the .html/.js/.wasm (default index)")
    parser.add_argument("--query", default="",
                        help="query string, e.g. testsave=1")
    parser.add_argument("--expect-storage", action="append", default=[],
                        metavar="TEXT",
                        help="text one localStorage file must hold (repeatable)")
    parser.add_argument("--min-colors", type=int, default=20)
    parser.add_argument("--window-size", default="1280,800")
    parser.add_argument("--virtual-time-budget", type=int, default=25000)
    parser.add_argument("--timeout", type=int, default=120)
    parser.add_argument("--chrome", default=None)
    parser.add_argument("--screenshot", default=None,
                        help="keep the screenshot here")
    return run(parser.parse_args(argv))


if __name__ == "__main__":
    sys.exit(main())
