#!/usr/bin/env python3
"""One Python client for the afterhours MCP server.

The server in src/plugins/mcp_server.h speaks newline-delimited JSON-RPC
2.0 over the game's own stdin and stdout. There's no socket and no port,
so a client spawns the game and talks to the pipes. WM wrote this client
six times over, each copy a little different about timeouts, log noise on
stdout, and whether an error came back as None or as silence.

    from mcp_client import MCPClient

    with MCPClient(["./output/game.exe", "--mcp"]) as client:
        client.initialize()
        print(client.screen_size())
        Path("shot.png").write_bytes(client.screenshot())

Errors raise. That includes the server's plain-text refusals, because
"Mouse click not available" arrives as an ordinary result and a probe
that reads it as success is probing nothing.
"""

from __future__ import annotations

import base64
import json
import os
import select
import subprocess
import time

PROTOCOL_VERSION = "2024-11-05"

# mcp_server.h answers an unwired callback with one of these as ordinary
# result text. Anything else the game prints stays the game's business.
UNAVAILABLE = {
    "Screenshot not available",
    "Failed to capture screenshot",
    "Mouse move not available",
    "Mouse click not available",
    "Invalid key or key press not available",
    "Invalid key",
    "Screen size not available",
    "UI tree dump not available",
}


class MCPError(Exception):
    def __init__(self, message, code=None):
        super().__init__(message)
        self.code = code


class MCPTimeout(MCPError):
    pass


class MCPUnavailable(MCPError):
    pass


class MCPClient:
    def __init__(self, command, timeout=10.0, env=None, cwd=None,
                 stderr=subprocess.DEVNULL):
        if not command:
            raise ValueError("an MCP client needs a command to spawn")
        self.timeout = timeout
        self.proc = subprocess.Popen(
            list(command), stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=stderr, env=env, cwd=cwd)
        self.request_id = 0
        self.buffer = b""

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()
        return False

    def _send(self, payload):
        if self.proc.poll() is not None:
            raise MCPError(f"the game exited with {self.proc.returncode}")
        try:
            self.proc.stdin.write(json.dumps(payload).encode() + b"\n")
            self.proc.stdin.flush()
        except (BrokenPipeError, OSError) as error:
            raise MCPError(f"couldn't write to the game: {error}") from error

    def _read_line(self, deadline):
        while b"\n" not in self.buffer:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise MCPTimeout(
                    f"no MCP response within {self.timeout}s")
            ready, _, _ = select.select([self.proc.stdout], [], [], remaining)
            if not ready:
                raise MCPTimeout(
                    f"no MCP response within {self.timeout}s")
            chunk = os.read(self.proc.stdout.fileno(), 65536)
            if not chunk:
                raise MCPError(
                    f"the game closed stdout (exit {self.proc.poll()})")
            self.buffer += chunk
        line, self.buffer = self.buffer.split(b"\n", 1)
        return line.decode(errors="replace").strip()

    def request(self, method, params=None):
        self.request_id += 1
        wanted = self.request_id
        payload = {"jsonrpc": "2.0", "id": wanted, "method": method}
        if params is not None:
            payload["params"] = params
        self._send(payload)
        deadline = time.monotonic() + self.timeout
        while True:
            line = self._read_line(deadline)
            if not line.startswith("{"):
                continue  # game logging shares stdout with the protocol
            try:
                response = json.loads(line)
            except ValueError:
                continue
            if not isinstance(response, dict):
                continue
            if "id" not in response and "error" in response:
                error = response["error"]
                raise MCPError(error.get("message", "MCP error"),
                               error.get("code"))
            if response.get("id") != wanted:
                raise MCPError(
                    f"response id {response.get('id')!r} while waiting for "
                    f"{wanted}; the stream is desynced")
            if "error" in response:
                error = response["error"]
                raise MCPError(error.get("message", "MCP error"),
                               error.get("code"))
            return response.get("result", {})

    def notify(self, method, params=None):
        payload = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            payload["params"] = params
        self._send(payload)

    def initialize(self, client_name="afterhours-python"):
        result = self.request("initialize", {
            "protocolVersion": PROTOCOL_VERSION,
            "capabilities": {},
            "clientInfo": {"name": client_name, "version": "1.0"},
        })
        self.notify("notifications/initialized")
        return result

    def tools(self):
        return self.request("tools/list").get("tools", [])

    def call_tool(self, name, arguments=None):
        params = {"name": name}
        if arguments:
            params["arguments"] = arguments
        return self.request("tools/call", params)

    def _content(self, name, arguments=None):
        content = self.call_tool(name, arguments).get("content") or []
        if not content:
            raise MCPError(f"tool {name} returned no content")
        return content[0]

    def tool_text(self, name, arguments=None):
        content = self._content(name, arguments)
        if content.get("type") != "text" or "text" not in content:
            raise MCPError(f"tool {name} didn't return text")
        if content["text"] in UNAVAILABLE:
            raise MCPUnavailable(f"{name}: {content['text']}")
        return content["text"]

    def ping(self):
        return self.tool_text("ping") == "pong"

    def screenshot(self):
        content = self._content("screenshot")
        if content.get("type") != "image":
            text = content.get("text", "not an image")
            if text in UNAVAILABLE:
                raise MCPUnavailable(f"screenshot: {text}")
            raise MCPError(f"screenshot: {text}")
        return base64.b64decode(content["data"])

    def ui_tree(self):
        text = self.tool_text("dump_ui_tree")
        try:
            tree = json.loads(text)
        except ValueError as error:
            raise MCPError(f"dump_ui_tree didn't return JSON: {error}") from error
        if not isinstance(tree, dict) or not isinstance(tree.get("tree"), list):
            raise MCPError('dump_ui_tree JSON needs a "tree" list of roots')
        return tree

    def screen_size(self):
        size = json.loads(self.tool_text("get_screen_size"))
        return size["width"], size["height"]

    def mouse_move(self, x, y):
        return self.tool_text("mouse_move", {"x": int(x), "y": int(y)})

    def mouse_click(self, x, y, button="left"):
        return self.tool_text(
            "mouse_click", {"x": int(x), "y": int(y), "button": button})

    def key_press(self, key):
        return self.tool_text("key_press", {"key": key})

    def key_down(self, key):
        return self.tool_text("key_down", {"key": key})

    def key_up(self, key):
        return self.tool_text("key_up", {"key": key})

    def close(self):
        if self.proc.poll() is None:
            try:
                self.tool_text("exit")
            except (MCPError, OSError):
                pass
            try:
                self.proc.wait(timeout=2)
            except subprocess.TimeoutExpired:
                self.proc.terminate()
                try:
                    self.proc.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    self.proc.kill()
                    self.proc.wait()
        for stream in (self.proc.stdin, self.proc.stdout):
            try:
                stream.close()
            except OSError:
                pass
