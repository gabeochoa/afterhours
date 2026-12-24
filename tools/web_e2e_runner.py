#!/usr/bin/env python3
"""Run E2E scripts against a web build, one Chrome per worker.

    python3 tools/web_e2e_runner.py --web-dir output/web --jobs 4 \
        --script-dir tests --default-spawn valley --fast-forward \
        --report output/web-report.html

Multiple tabs in one window hit Chrome's background rAF throttling, which
turns valid waits into timeouts, so a worker is a whole headless Chrome
with its own profile and the anti-throttling flags. Scripts are read with
tools/script_headers.py, the mirror of the C++ parser, so spawn, flags,
timeout and requires mean what they mean natively. Unmet requirements are
SKIP with a reason: a script that says `# requires: native` is not a
failure on the web, it is a script about something else.

The answer comes from window.__afterhoursE2E when the build publishes it.
Older builds fall back to the console PASS/FAIL lines, and the report says
which one answered, because a scraped log and a hook do not deserve the
same trust.

Standard library only. CDP needs a websocket, which is a handshake and
framing, not a dependency worth making every game install.
"""

from __future__ import annotations

import argparse
import base64
import concurrent.futures
import hashlib
import html
import http.server
import json
import os
import queue
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from dataclasses import dataclass, field
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import script_headers as sh  # noqa: E402

CHROME_FLAGS = [
    "--headless=new",
    "--disable-background-timer-throttling",
    "--disable-renderer-backgrounding",
    "--disable-backgrounding-occluded-windows",
    "--disable-dev-shm-usage",
    "--no-first-run",
    "--mute-audio",
    "--window-size=1280,720",
]


def find_chrome(explicit: str = "") -> str:
    candidates = [
        explicit,
        os.environ.get("CHROME_BIN", ""),
        "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
        shutil.which("google-chrome") or "",
        shutil.which("chromium") or "",
        shutil.which("chromium-browser") or "",
    ]
    for path in candidates:
        if path and os.path.exists(path):
            return path
    raise SystemExit("web_e2e_runner: Chrome not found; set --chrome or CHROME_BIN")


def free_port() -> int:
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def unmet_requires(headers: sh.ScriptHeaders, provides: set[str]) -> list[str]:
    missing = []
    for req in headers.requirements:
        kind, sep, arg = req.partition(":")
        if sep and kind == "file":
            ok = Path(arg).exists()
        elif sep and kind == "env":
            ok = bool(os.environ.get(arg))
        elif sep and kind == "cmd":
            ok = shutil.which(arg) is not None
        elif sep and kind == "os":
            ok = arg == "web"
        else:
            ok = req in provides
        if not ok:
            missing.append(req)
    return missing


# --------------------------------------------------------------- websocket

class WebSocket:
    """Enough RFC 6455 for CDP: text frames, fragmentation, ping."""

    def __init__(self, url: str, timeout: float = 30.0):
        match = re.match(r"ws://([^:/]+):(\d+)(/.*)", url)
        if not match:
            raise ValueError(f"not a ws url: {url}")
        host, port, path = match.group(1), int(match.group(2)), match.group(3)
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.buffer = b""
        key = base64.b64encode(os.urandom(16)).decode()
        self.sock.sendall(
            (f"GET {path} HTTP/1.1\r\nHost: {host}:{port}\r\n"
             "Upgrade: websocket\r\nConnection: Upgrade\r\n"
             f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n"
             ).encode())
        while b"\r\n\r\n" not in self.buffer:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise ConnectionError("websocket handshake closed")
            self.buffer += chunk
        head, self.buffer = self.buffer.split(b"\r\n\r\n", 1)
        if b" 101" not in head.split(b"\r\n")[0]:
            raise ConnectionError(f"websocket handshake: {head[:200]!r}")

    def _read(self, n: int) -> bytes:
        while len(self.buffer) < n:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise ConnectionError("websocket closed")
            self.buffer += chunk
        out, self.buffer = self.buffer[:n], self.buffer[n:]
        return out

    def send_text(self, text: str) -> None:
        payload = text.encode()
        mask = os.urandom(4)
        header = bytes([0x81])
        if len(payload) < 126:
            header += bytes([0x80 | len(payload)])
        elif len(payload) < 65536:
            header += bytes([0x80 | 126]) + struct.pack(">H", len(payload))
        else:
            header += bytes([0x80 | 127]) + struct.pack(">Q", len(payload))
        masked = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        self.sock.sendall(header + mask + masked)

    def recv_text(self) -> str:
        message = b""
        while True:
            first, second = self._read(2)
            fin, opcode = first & 0x80, first & 0x0F
            length = second & 0x7F
            if length == 126:
                length = struct.unpack(">H", self._read(2))[0]
            elif length == 127:
                length = struct.unpack(">Q", self._read(8))[0]
            mask = self._read(4) if second & 0x80 else b""
            payload = self._read(length) if length else b""
            if mask:
                payload = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
            if opcode == 0x9:      # ping
                self.sock.sendall(bytes([0x8A, 0x80]) + os.urandom(4))
                continue
            if opcode == 0x8:
                raise ConnectionError("websocket close frame")
            message += payload
            if fin:
                return message.decode("utf-8", "replace")

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass


class Cdp:
    def __init__(self, url: str):
        self.ws = WebSocket(url)
        self.next_id = 1
        self.console: list[str] = []

    def call(self, method: str, **params):
        call_id = self.next_id
        self.next_id += 1
        self.ws.send_text(json.dumps(
            {"id": call_id, "method": method, "params": params}))
        while True:
            message = json.loads(self.ws.recv_text())
            if message.get("id") == call_id:
                if "error" in message:
                    raise RuntimeError(f"{method}: {message['error']}")
                return message.get("result", {})
            if message.get("method") == "Runtime.consoleAPICalled":
                args = message["params"].get("args", [])
                self.console.append(" ".join(
                    str(a.get("value", a.get("description", ""))) for a in args))
            elif message.get("method") == "Runtime.exceptionThrown":
                detail = message["params"].get("exceptionDetails", {})
                self.console.append(
                    "EXCEPTION " + str(detail.get("text", "")) + " " +
                    str(detail.get("exception", {}).get("description", "")))

    def evaluate(self, expression: str):
        result = self.call("Runtime.evaluate", expression=expression,
                           returnByValue=True)
        return result.get("result", {}).get("value")


# ------------------------------------------------------------------ chrome

@dataclass
class Result:
    name: str
    path: str
    status: str = "ERROR"     # PASS FAIL TIMEOUT SKIP ERROR
    duration: float = 0.0
    reason: str = ""
    answered_by: str = ""
    console_tail: list[str] = field(default_factory=list)
    screenshot: str = ""


class Chrome:
    def __init__(self, binary: str, extra_flags: list[str]):
        self.port = free_port()
        self.profile = tempfile.mkdtemp(prefix="ah-web-e2e-")
        self.process = subprocess.Popen(
            [binary, *CHROME_FLAGS, *extra_flags,
             f"--remote-debugging-port={self.port}",
             f"--user-data-dir={self.profile}", "about:blank"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.cdp = self._connect()

    def _connect(self) -> Cdp:
        deadline = time.time() + 30
        while time.time() < deadline:
            try:
                with urllib.request.urlopen(
                        f"http://127.0.0.1:{self.port}/json/list",
                        timeout=2) as response:
                    targets = json.load(response)
                page = next(t for t in targets if t.get("type") == "page")
                cdp = Cdp(page["webSocketDebuggerUrl"])
                cdp.call("Page.enable")
                cdp.call("Runtime.enable")
                return cdp
            except Exception:
                if self.process.poll() is not None:
                    raise RuntimeError("Chrome exited during startup")
                time.sleep(0.1)
        raise RuntimeError("Chrome DevTools never answered")

    def close(self) -> None:
        try:
            self.cdp.ws.close()
        except Exception:
            pass
        self.process.terminate()
        try:
            self.process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.process.kill()
        shutil.rmtree(self.profile, ignore_errors=True)


def run_script(chrome: Chrome, base_url: str, script: Path, rel: str,
               headers: sh.ScriptHeaders, args) -> Result:
    result = Result(name=script.stem, path=rel)
    extra = []
    if args.fast_forward:
        extra.append("--fast-forward")
    extra += args.game_arg or []
    argv = sh.script_argv(rel, headers, default_spawn=args.default_spawn,
                          spawn_flag=args.spawn_flag,
                          script_flag=args.script_flag, extra=extra)
    url = f"{base_url}/{args.page}?{sh.args_query(argv)}"
    timeout = headers.timeout_seconds or args.timeout
    chrome.cdp.console = []
    started = time.time()
    chrome.cdp.call("Page.navigate", url=url)
    status = None
    while time.time() - started < timeout:
        hook = chrome.cdp.evaluate("window.__afterhoursE2E || null")
        if isinstance(hook, dict) and hook.get("status") in ("passed", "failed"):
            result.answered_by = "hook"
            status = "PASS" if hook["status"] == "passed" else "FAIL"
            result.reason = "; ".join(hook.get("errors") or [])
            break
        # Older builds: the console lines, and the report says so.
        joined = "\n".join(chrome.cdp.console)
        if re.search(rf"\[PASS\] {re.escape(script.stem)}\b", joined):
            result.answered_by, status = "console", "PASS"
            break
        if re.search(rf"\[FAIL\] {re.escape(script.stem)}\b", joined) or \
                "[TIMEOUT]" in joined:
            result.answered_by, status = "console", "FAIL"
            break
        time.sleep(args.poll_seconds)
    result.duration = time.time() - started
    result.status = status or "TIMEOUT"
    if status is None:
        result.reason = f"no answer in {timeout:g}s"
    result.console_tail = chrome.cdp.console[-args.tail:]
    if args.screenshot_dir and (result.status != "PASS" or args.screenshot_all):
        try:
            shot = chrome.cdp.call("Page.captureScreenshot", format="png")
            path = Path(args.screenshot_dir) / f"{script.stem}.png"
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(base64.b64decode(shot["data"]))
            result.screenshot = str(path)
        except Exception as error:      # a missing picture is not the verdict
            result.reason += f" (screenshot failed: {error})"
    return result


def serve(web_dir: Path) -> tuple[http.server.ThreadingHTTPServer, str]:
    class Handler(http.server.SimpleHTTPRequestHandler):
        def __init__(self, *a, **kw):
            super().__init__(*a, directory=str(web_dir), **kw)

        def log_message(self, *a):
            pass

        def end_headers(self):
            # A stale wasm from cache is a suite testing last week's build.
            self.send_header("Cache-Control", "no-store")
            super().end_headers()

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server, f"http://127.0.0.1:{server.server_address[1]}"


def render_report(results: list[Result], title: str) -> str:
    counts = {s: sum(r.status == s for r in results)
              for s in ("PASS", "FAIL", "TIMEOUT", "SKIP", "ERROR")}
    colours = {"PASS": "#2e7d4f", "FAIL": "#c0392b", "TIMEOUT": "#b7791f",
               "SKIP": "#6b7280", "ERROR": "#7d3c98"}
    rows = []
    for r in results:
        tail = ""
        if r.console_tail and r.status != "PASS":
            tail = ("<pre>" + html.escape("\n".join(r.console_tail[-12:]))
                    + "</pre>")
        rows.append(
            f"<tr><td><span class='pill' style='background:{colours[r.status]}'>"
            f"{r.status}</span></td><td class='name'>{html.escape(r.name)}"
            f"{tail}</td><td>{r.duration:.2f}s</td>"
            f"<td>{html.escape(r.answered_by)}</td>"
            f"<td>{html.escape(r.reason)}</td></tr>")
    summary = " &nbsp; ".join(f"<b>{n}</b> {s.lower()}"
                              for s, n in counts.items() if n)
    return f"""<!doctype html><meta charset="utf-8">
<title>{html.escape(title)}</title>
<style>
body{{font:15px/1.5 system-ui,sans-serif;margin:40px;background:#14181f;color:#e8ecf3}}
h1{{font-size:26px;margin:0 0 6px}} .summary{{color:#aab4c4;margin-bottom:24px}}
table{{border-collapse:collapse;width:100%}}
td,th{{padding:9px 12px;border-bottom:1px solid #262d3a;text-align:left;vertical-align:top}}
th{{color:#8b96a8;font-size:12px;text-transform:uppercase;letter-spacing:.08em}}
.pill{{color:white;border-radius:999px;padding:2px 10px;font-size:12px;font-weight:650}}
.name{{font-weight:600}} pre{{font:12px/1.45 ui-monospace,monospace;color:#c8d0de;
background:#0d1015;padding:10px;border-radius:8px;white-space:pre-wrap;max-width:640px}}
</style>
<h1>{html.escape(title)}</h1><div class="summary">{summary}</div>
<table><tr><th></th><th>script</th><th>time</th><th>answered by</th><th>reason</th></tr>
{''.join(rows)}</table>
"""


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--web-dir", required=True)
    parser.add_argument("--page", default="index.html")
    parser.add_argument("--script-dir", default="")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--timeout", type=float, default=60)
    parser.add_argument("--poll-seconds", type=float, default=0.1)
    parser.add_argument("--tail", type=int, default=30)
    parser.add_argument("--chrome", default="")
    parser.add_argument("--chrome-flag", action="append", default=[])
    parser.add_argument("--default-spawn", default="")
    parser.add_argument("--spawn-flag", default="--spawn")
    parser.add_argument("--script-flag", default="--test-script")
    parser.add_argument("--game-arg", action="append", default=[])
    parser.add_argument("--fast-forward", action="store_true")
    parser.add_argument("--provides", default="web,browser,webgl2",
                        help="capabilities for # requires: (native is not one)")
    parser.add_argument("--report", default="")
    parser.add_argument("--json", default="")
    parser.add_argument("--screenshot-dir", default="")
    parser.add_argument("--screenshot-all", action="store_true")
    parser.add_argument("--script-root", default="",
                        help="paths in argv are relative to this (default: script dir's parent)")
    parser.add_argument("scripts", nargs="*")
    args = parser.parse_args(argv)

    scripts = [Path(s) for s in args.scripts]
    if args.script_dir:
        scripts += sorted(Path(args.script_dir).glob("*.e2e"))
    if not scripts:
        print("web_e2e_runner: no scripts", file=sys.stderr)
        return 2
    root = Path(args.script_root) if args.script_root else \
        Path(args.script_dir).parent if args.script_dir else Path.cwd()
    provides = {p for p in args.provides.split(",") if p}

    results: dict[int, Result] = {}
    work: queue.Queue = queue.Queue()
    for index, script in enumerate(scripts):
        headers = sh.parse_script_headers(script)
        try:
            rel = str(script.resolve().relative_to(root.resolve()))
        except ValueError:
            rel = str(script)
        if headers.errors:
            results[index] = Result(script.stem, rel, "ERROR",
                                    reason="; ".join(headers.errors))
            continue
        missing = unmet_requires(headers, provides)
        if missing:
            results[index] = Result(script.stem, rel, "SKIP",
                                    reason="missing requires: " + ", ".join(missing))
            continue
        work.put((index, script, rel, headers))

    if not work.empty():
        server, base_url = serve(Path(args.web_dir))
        binary = find_chrome(args.chrome)

        def worker() -> None:
            chrome = Chrome(binary, args.chrome_flag)
            try:
                while True:
                    try:
                        index, script, rel, headers = work.get_nowait()
                    except queue.Empty:
                        return
                    try:
                        results[index] = run_script(
                            chrome, base_url, script, rel, headers, args)
                    except Exception as error:
                        results[index] = Result(script.stem, rel, "ERROR",
                                                reason=str(error))
                        # A dead browser should not take the queue with it.
                        chrome.close()
                        chrome = Chrome(binary, args.chrome_flag)
            finally:
                chrome.close()

        with concurrent.futures.ThreadPoolExecutor(
                max_workers=max(1, args.jobs)) as pool:
            list(pool.map(lambda _: worker(), range(max(1, args.jobs))))
        server.shutdown()

    ordered = [results[i] for i in range(len(scripts))]
    for r in ordered:
        print(f"{r.status:<7} {r.name:<32} {r.duration:6.2f}s  {r.reason}")
        if r.status in ("FAIL", "TIMEOUT", "ERROR"):
            for line in r.console_tail[-12:]:
                print(f"        {line}")
    counts = {s: sum(r.status == s for r in ordered)
              for s in ("PASS", "FAIL", "TIMEOUT", "SKIP", "ERROR")}
    print("web e2e: " + " ".join(f"{s.lower()}={n}" for s, n in counts.items()))
    if args.report:
        Path(args.report).parent.mkdir(parents=True, exist_ok=True)
        Path(args.report).write_text(
            render_report(ordered, "Web E2E report"))
    if args.json:
        Path(args.json).parent.mkdir(parents=True, exist_ok=True)
        Path(args.json).write_text(json.dumps(
            {"counts": counts, "results": [r.__dict__ for r in ordered]},
            indent=2))
    return 0 if counts["FAIL"] == counts["TIMEOUT"] == counts["ERROR"] == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
