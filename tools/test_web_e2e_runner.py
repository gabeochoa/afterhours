#!/usr/bin/env python3
"""web_e2e_runner without a browser. The browser run is the PR's evidence;
these are the parts a machine without Chrome can still hold.

Run: python3 -m unittest test_web_e2e_runner (in tools/).
"""
import socket
import struct
import sys
import tempfile
import threading
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import script_headers as sh  # noqa: E402
import web_e2e_runner as web  # noqa: E402


class Runner(unittest.TestCase):
    def test_requires(self):
        h = sh.parse_script_headers_text(
            "# requires: native, webgl2, os:web, env:AH_DEFINITELY_UNSET_X\nwait 1\n")
        missing = web.unmet_requires(h, {"web", "browser", "webgl2"})
        self.assertEqual(missing, ["native", "env:AH_DEFINITELY_UNSET_X"])

    def test_anti_throttle_flags_are_not_optional(self):
        for flag in ("--disable-background-timer-throttling",
                     "--disable-renderer-backgrounding",
                     "--disable-backgrounding-occluded-windows"):
            self.assertIn(flag, web.CHROME_FLAGS)

    def test_report_says_who_answered_and_escapes(self):
        results = [
            web.Result("passes", "a.e2e", "PASS", 1.2, answered_by="hook"),
            web.Result("breaks", "b.e2e", "FAIL", 2.0,
                       reason="<script>alert(1)</script>",
                       answered_by="console", console_tail=["[FAIL] breaks"]),
            web.Result("desktop", "c.e2e", "SKIP",
                       reason="missing requires: native"),
        ]
        page = web.render_report(results, "Web E2E report")
        self.assertIn("hook", page)
        self.assertIn("console", page)
        self.assertNotIn("<script>alert", page)
        self.assertIn("missing requires: native", page)

    def test_all_skipped_needs_no_chrome(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "web").mkdir()
            (root / "web" / "index.html").write_text("<html></html>")
            (root / "tests").mkdir()
            (root / "tests" / "desktop.e2e").write_text(
                "# requires: native\nwait 1\n")
            report = root / "report.html"
            code = web.main(["--web-dir", str(root / "web"),
                             "--script-dir", str(root / "tests"),
                             "--chrome", "/nonexistent/chrome",
                             "--report", str(report)])
            self.assertEqual(code, 0)
            self.assertIn("SKIP", report.read_text())

    def test_websocket_roundtrip(self):
        server = socket.socket()
        server.bind(("127.0.0.1", 0))
        server.listen(1)
        port = server.getsockname()[1]
        seen = {}

        def serve():
            conn, _ = server.accept()
            data = b""
            while b"\r\n\r\n" not in data:
                data += conn.recv(4096)
            conn.sendall(b"HTTP/1.1 101 Switching Protocols\r\n"
                         b"Upgrade: websocket\r\nConnection: Upgrade\r\n\r\n")
            first, second = conn.recv(2)
            length = second & 0x7F
            if length == 126:
                length = struct.unpack(">H", conn.recv(2))[0]
            mask = conn.recv(4)
            payload = b""
            while len(payload) < length:
                payload += conn.recv(length - len(payload))
            seen["text"] = bytes(
                b ^ mask[i % 4] for i, b in enumerate(payload)).decode()
            seen["masked"] = bool(second & 0x80)
            reply = b'{"id":1,"result":{"ok":true}}'
            # Two fragments, the way Chrome sends a long console line.
            conn.sendall(bytes([0x01, 10]) + reply[:10])
            conn.sendall(bytes([0x80, len(reply) - 10]) + reply[10:])
            conn.close()
            server.close()

        thread = threading.Thread(target=serve)
        thread.start()
        ws = web.WebSocket(f"ws://127.0.0.1:{port}/devtools/page/1")
        ws.send_text('{"id":1,"method":"Runtime.enable","params":{}}')
        self.assertEqual(ws.recv_text(), '{"id":1,"result":{"ok":true}}')
        ws.close()
        thread.join()
        self.assertTrue(seen["masked"], "client frames are masked")
        self.assertIn("Runtime.enable", seen["text"])


if __name__ == "__main__":
    unittest.main()
