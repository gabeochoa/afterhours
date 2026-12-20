#!/usr/bin/env python3
"""The MCP client and interactivity probe against a fixture game.

The fixture speaks src/plugins/mcp_server.h as it stands: newline JSON-RPC
over stdio, log noise sharing stdout, callback refusals as ordinary result
text, and -32601 for unknown tools and methods. There is no socket in the
real server, so there is no port here either.

Run: python3 -m unittest test_mcp_client (in tools/).
"""

import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import interactivity_probe as probe
from mcp_client import MCPClient, MCPError, MCPTimeout, MCPUnavailable

GAME = r'''
import base64, json, sys, time

mode = sys.argv[1] if len(sys.argv) > 1 else ""
state = {"music": "off", "shots": 0, "hover": None}
print("[game] booting, and logging to the protocol's stdout", flush=True)

def tree():
    def node(name, x, y, w=100, h=40, label=None, visible=True):
        out = {"id": abs(hash(name)) % 1000, "name": name, "visible": visible,
               "clickable": True, "children": [],
               "rect": {"x": x, "y": y, "width": w, "height": h}}
        if label:
            out["label"] = label
        return out
    return {"tree": [{"name": "root", "visible": True,
                      "rect": {"x": 0, "y": 0, "width": 800, "height": 600},
                      "children": [
                          node("toggle_0", 10, 10, label="Music " + state["music"]),
                          node("dead_btn", 10, 100, label="Notifications"),
                          node("hidden_btn", 10, 200, visible=False),
                          node("volume_slider_200", 10, 300, w=200, h=20,
                               label="Volume " + state["music"]),
                      ]}]}

def text(value):
    return {"content": [{"type": "text", "text": value}]}

for line in sys.stdin:
    line = line.strip()
    if not line:
        continue
    req = json.loads(line)
    method = req.get("method", "")
    if method == "notifications/initialized":
        continue
    response = {"jsonrpc": "2.0"}
    if "id" in req:
        response["id"] = req["id"]
    if method == "initialize":
        response["result"] = {
            "protocolVersion": "2024-11-05",
            "capabilities": {"tools": {}},
            "serverInfo": {"name": "afterhours-game", "version": "1.0.0"}}
    elif method == "tools/list":
        names = ["ping", "screenshot", "mouse_move", "mouse_click",
                 "key_press", "key_down", "key_up", "get_screen_size",
                 "exit", "dump_ui_tree"]
        response["result"] = {"tools": [{"name": n} for n in names]}
    elif method == "tools/call":
        params = req.get("params", {})
        name = params.get("name", "")
        args = params.get("arguments", {})
        if name == "ping":
            if mode == "hang":
                time.sleep(60)
            response["result"] = text("pong")
        elif name == "screenshot":
            if mode == "no-screenshot":
                response["result"] = text("Screenshot not available")
            else:
                state["shots"] += 1
                # Hover ink and animation are both real pixels; only a
                # baseline taken after aiming can tell them from a click.
                frame = state["shots"] if mode == "animated" else 0
                png = b"\x89PNG" + f"{state['music']}:{state['hover']}:{frame}".encode()
                response["result"] = {"content": [
                    {"type": "image", "mimeType": "image/png",
                     "data": base64.b64encode(png).decode()}]}
        elif name == "mouse_move":
            state["hover"] = (args.get("x", 0), args.get("y", 0))
            response["result"] = text("Mouse moved")
        elif name == "mouse_click":
            x, y = args.get("x", 0), args.get("y", 0)
            if 10 <= x <= 110 and 10 <= y <= 50:
                state["music"] = "on" if state["music"] == "off" else "off"
            # dead_btn and the slider wire up no handler at all
            response["result"] = text("Mouse clicked")
        elif name in ("key_press", "key_down", "key_up"):
            response["result"] = text(
                "Key pressed" if args.get("key") else "Invalid key")
        elif name == "get_screen_size":
            response["result"] = text(json.dumps({"width": 800, "height": 600}))
        elif name == "dump_ui_tree":
            response["result"] = text(
                "UI tree dump not available" if mode == "no-tree"
                else json.dumps(tree()))
        elif name == "exit":
            response["result"] = text("Exit requested")
            print(json.dumps(response), flush=True)
            break
        else:
            response["error"] = {"code": -32601,
                                 "message": "Unknown tool: " + name}
    else:
        response["error"] = {"code": -32601,
                             "message": "Unknown method: " + method}
    print(json.dumps(response), flush=True)
'''


class Fixture(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.game = Path(self.tmp.name) / "game.py"
        self.game.write_text(GAME)

    def tearDown(self):
        self.tmp.cleanup()

    def client(self, mode="", timeout=5.0):
        client = MCPClient([sys.executable, str(self.game), mode],
                           timeout=timeout)
        self.addCleanup(client.close)
        client.initialize()
        return client


class ClientTests(Fixture):
    def test_a_round_trip_through_the_real_protocol(self):
        with MCPClient([sys.executable, str(self.game)], timeout=5) as client:
            info = client.initialize()
            self.assertEqual(info["serverInfo"]["name"], "afterhours-game")
            self.assertTrue(client.ping())
            self.assertEqual(client.screen_size(), (800, 600))
            self.assertIn("dump_ui_tree",
                          [tool["name"] for tool in client.tools()])
            self.assertTrue(client.screenshot().startswith(b"\x89PNG"))
            tree = client.ui_tree()
            self.assertEqual(probe.find(tree, "toggle_*")[0].name, "toggle_0")
            client.mouse_click(60, 30)
            self.assertEqual(probe.find(client.ui_tree(), "toggle_0")[0]
                             .node["label"], "Music on")

    def test_errors_raise_instead_of_returning_none(self):
        client = self.client()
        with self.assertRaises(MCPError) as caught:
            client.call_tool("list_screens")
        self.assertEqual(caught.exception.code, -32601)
        with self.assertRaises(MCPError):
            client.request("bogus/method")
        with self.assertRaises(MCPUnavailable):
            client.key_press("")

    def test_an_unwired_callback_is_not_success(self):
        client = self.client("no-tree")
        with self.assertRaises(MCPUnavailable):
            client.ui_tree()
        other = self.client("no-screenshot")
        with self.assertRaises(MCPUnavailable):
            other.screenshot()

    def test_a_hung_game_times_out(self):
        client = self.client("hang", timeout=0.3)
        with self.assertRaises(MCPTimeout):
            client.ping()


class ProbeTests(Fixture):
    def run_probe(self, controls, mode="", **kwargs):
        client = self.client(mode)
        return probe.probe_controls(client, controls, settle=0,
                                    sleep=lambda *_: None, **kwargs)

    def test_a_working_toggle_passes_and_a_dead_button_fails(self):
        results = self.run_probe([
            probe.Control("Music Toggle", "toggle_0"),
            probe.Control("Notifications", "dead_btn"),
            probe.Control("Ghost", "no_such_thing"),
            probe.Control("Hidden", "hidden_btn"),
        ])
        by_name = {r.control: r for r in results}
        self.assertEqual(by_name["Music Toggle"].status, "pass")
        self.assertIn("tree", by_name["Music Toggle"].changed)
        # Hover ink is in the baseline, so the dead button can't ride it.
        self.assertEqual(by_name["Notifications"].status, "fail")
        self.assertIn("did nothing", by_name["Notifications"].reason)
        self.assertEqual(by_name["Ghost"].status, "fail")
        self.assertEqual(by_name["Hidden"].status, "fail")
        self.assertEqual(probe.exit_code(results), 1)

    def test_an_animated_screen_cant_vouch_for_a_click(self):
        results = self.run_probe([
            probe.Control("Dead, any", "dead_btn"),
            probe.Control("Dead, pixels", "dead_btn", observe="screenshot"),
            probe.Control("Music", "toggle_0"),
        ], mode="animated")
        self.assertEqual([r.status for r in results],
                         ["fail", "inconclusive", "pass"])

    def test_declared_blind_spots_and_caller_checks(self):
        results = self.run_probe([
            probe.Control("Chime", "dead_btn",
                          no_change_reason="it only plays a sound"),
            probe.Control("Slider", "volume_slider_*", action="drag_full"),
            probe.Control("Music", "toggle_0",
                          verify=lambda before, after: before != after),
        ])
        self.assertEqual([r.status for r in results],
                         ["pass", "fail", "pass"])
        self.assertIn("only plays a sound", results[0].reason)

    def test_a_game_without_a_tree_is_inconclusive(self):
        results = self.run_probe([probe.Control("Music", "toggle_0")],
                                 mode="no-tree")
        self.assertEqual(results[0].status, "inconclusive")
        self.assertEqual(probe.exit_code(results), 2)

    def test_the_json_spec_runs_a_session_per_screen(self):
        spec = Path(self.tmp.name) / "screens.json"
        spec.write_text(json.dumps({"sessions": [
            {"name": "settings",
             "command": [sys.executable, str(self.game)],
             "settle": 0,
             "controls": [
                 {"name": "Music", "pattern": "toggle_0"},
                 {"name": "Notifications", "pattern": "dead_btn"}]},
        ]}))
        results = probe.run_spec(probe.load_spec(spec),
                                 sleep=lambda *_: None, log=lambda *_: None)
        self.assertEqual([r.status for r in results], ["pass", "fail"])
        self.assertEqual(probe.main([str(spec)]), 1)

    def test_empty_specs_are_refused(self):
        for payload in ('{"sessions": []}',
                        '{"sessions": [{"command": ["x"], "controls": []}]}',
                        '{"sessions": [{"command": ["x"], "controls": '
                        '[{"name": "a", "pattern": "b", "sleep": 3}]}]}'):
            spec = Path(self.tmp.name) / "bad.json"
            spec.write_text(payload)
            with self.assertRaises(probe.SpecError):
                probe.load_spec(spec)
        with self.assertRaises(probe.SpecError):
            probe.probe_controls(self.client(), [])


if __name__ == "__main__":
    unittest.main()
