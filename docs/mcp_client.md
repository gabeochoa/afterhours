# MCP client and interactivity probe

`mcp_server.h` speaks newline-delimited JSON-RPC over the game's stdin and
stdout, so `tools/mcp_client.py` spawns the game and talks to the pipes.
There isn't a socket to point at, and default server wiring stays the filed
item it already was rather than riding along here.

```python
import sys
sys.path.insert(0, "vendor/afterhours/tools")
from mcp_client import MCPClient

with MCPClient(["./output/game.exe", "--mcp", "--screen=settings"]) as client:
    client.initialize()
    tree = client.ui_tree()
    with open("settings.png", "wb") as shot:
        shot.write(client.screenshot())
```

Game logging shares stdout with the protocol, so the client skips non-JSON
lines and keeps reading until its own id comes back. Timeouts are real
deadlines on the pipe rather than a `readline` that blocks forever. Errors
raise, including the server's plain-text refusals: "Mouse click not
available" arrives as an ordinary result, and treating it as success is how
a probe ends up probing nothing.

## Clicking with a verdict

`tools/interactivity_probe.py` reads sessions from JSON, one fresh process
per screen, and requires every gesture to change something observable.

```json
{"sessions": [{
  "name": "angry_birds_settings",
  "command": ["./output/ui_tester.exe", "--mcp", "--screen=angry_birds_settings"],
  "setup_delay": 0.5,
  "controls": [
    {"name": "Music Toggle", "pattern": "toggle_0"},
    {"name": "Volume", "pattern": "volume_slider_*", "action": "drag_full"},
    {"name": "Chime", "pattern": "chime_btn",
     "no_change_reason": "it only plays a sound"}
  ]}]}
```

The probe aims the mouse before it takes the baseline, checks the screen
isn't repainting on its own, acts, returns the mouse to where it started,
and then compares the UI tree and a stable screenshot. Hover ink therefore
can't pass a button that ignores the click, and an animated screen can't
vouch for one either. Under the default `observe: "any"` the tree still
judges an animated screen, so a dead control fails rather than hiding behind
the caret. `observe: "screenshot"` on such a screen is inconclusive, which
is the honest answer there. Python callers can also pass a `verify`
callback when the game knows the state better than the tree does.

A few limits belong in the open. The protocol has no held mouse button, so a
drag is clicks along the path and only moves sliders that answer to a click.
`dump_ui_tree` JSON is still each game's own shape; the probe reads WM's,
meaning a `tree` list of roots with `name`, `visible`, `rect`, and
`children`, and `ignore_tree_keys` drops ids or other volatile fields. A
control whose only effect lives outside the tree and the pixels needs
`no_change_reason`, and the reason prints beside the pass.

## What WM adoption takes

WM already dumps the right tree and launches one screen per process, so the
work is deleting rather than building. `SCREEN_TESTS` becomes JSON, and the
six local clients across the screenshot, layout, snapshot, and
interactivity scripts collapse into this import. Two of those scripts call
`list_screens` and `goto_screen`, which the server doesn't implement, so
those paths either go or wait on the commands existing. The bigger change is
the verdict: WM's probe never supplied its optional `verify`, so it reported
coordinates. Expect the first real run to name buttons, and that's the run
worth having.
