#!/usr/bin/env python3
"""Click the controls and require something to happen.

A probe that clicks a button and reports the coordinates tests the mouse.
This one takes the UI tree and a screenshot on both sides of the gesture,
and a control that changes neither fails. Games supply sessions (a launch
command plus its controls) in JSON; the mechanism doesn't know any screens.

    python3 tools/interactivity_probe.py screens.json

Exit codes: 0 pass, 1 a control failed, 2 nothing failed but something
couldn't be measured. See docs/mcp_client.md.
"""

from __future__ import annotations

import argparse
import json
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from mcp_client import MCPClient, MCPError, MCPUnavailable  # noqa: E402

ACTIONS = ("click", "drag_left", "drag_right", "drag_full")
OBSERVE = ("any", "tree", "screenshot")


class SpecError(Exception):
    pass


@dataclass
class Control:
    name: str
    pattern: str
    action: str = "click"
    observe: str = "any"
    no_change_reason: str = ""
    verify: object = None  # (before_tree, after_tree) -> bool, Python callers


@dataclass
class Result:
    control: str
    status: str  # pass, fail, or inconclusive
    reason: str
    element: str = ""
    changed: list = field(default_factory=list)


@dataclass
class Element:
    name: str
    rect: dict
    visible: bool
    node: dict

    @property
    def center(self):
        return (int(self.rect["x"] + self.rect["width"] / 2),
                int(self.rect["y"] + self.rect["height"] / 2))

    @property
    def left_edge(self):
        return (int(self.rect["x"] + 5),
                int(self.rect["y"] + self.rect["height"] / 2))

    @property
    def right_edge(self):
        return (int(self.rect["x"] + self.rect["width"] - 5),
                int(self.rect["y"] + self.rect["height"] / 2))


def elements(tree):
    found = []

    def walk(node):
        if not isinstance(node, dict):
            return
        rect = node.get("rect") or {}
        if node.get("name") and all(k in rect for k in
                                    ("x", "y", "width", "height")):
            found.append(Element(node["name"], rect,
                                 bool(node.get("visible", False)), node))
        for child in node.get("children", []) or []:
            walk(child)

    for root in tree.get("tree", []):
        walk(root)
    return found


def find(tree, pattern):
    def matches(name):
        if "*" not in pattern:
            return name == pattern
        prefix, suffix = pattern.split("*", 1)
        return name.startswith(prefix) and name.endswith(suffix)

    return [element for element in elements(tree) if matches(element.name)]


def _strip(value, ignored):
    if isinstance(value, dict):
        return {k: _strip(v, ignored) for k, v in value.items()
                if k not in ignored}
    if isinstance(value, list):
        return [_strip(v, ignored) for v in value]
    return value


def _drag(client, start, end, sleep, steps=10):
    # The protocol has no held mouse button, so a drag is clicks along the
    # path. It moves sliders that answer to a click and nothing else.
    client.mouse_move(*start)
    for i in range(steps + 1):
        client.mouse_click(int(start[0] + (end[0] - start[0]) * i / steps),
                           int(start[1] + (end[1] - start[1]) * i / steps))
        sleep(0.02)


def _act(client, control, target, sleep, settle):
    if control.action == "click":
        client.mouse_click(*target.center)
    elif control.action == "drag_left":
        _drag(client, target.right_edge, target.left_edge, sleep)
    elif control.action == "drag_right":
        _drag(client, target.left_edge, target.right_edge, sleep)
    elif control.action == "drag_full":
        _drag(client, target.left_edge, target.right_edge, sleep)
        _drag(client, target.right_edge, target.center, sleep)
    else:
        raise SpecError(f"unknown action {control.action!r}")


def probe_control(client, control, settle=0.1, sleep=time.sleep,
                  ignore_tree_keys=()):
    if control.action not in ACTIONS:
        raise SpecError(f"{control.name}: unknown action {control.action!r}")
    if control.observe not in OBSERVE:
        raise SpecError(f"{control.name}: observe must be one of {OBSERVE}")
    try:
        before_tree = client.ui_tree()
    except MCPUnavailable:
        return Result(control.name, "inconclusive",
                      "the game doesn't dump a UI tree, so controls can't "
                      "be located. Wire dump_ui_tree first")
    targets = find(before_tree, control.pattern)
    if not targets:
        return Result(control.name, "fail",
                      f"no element matches {control.pattern!r}")
    target = targets[0]
    if not target.visible:
        return Result(control.name, "fail",
                      f"{target.name} exists but isn't visible",
                      element=target.name)

    # Aim first, so hover ink is already in the baseline and can't pass a
    # control that ignores the click itself.
    start = {"click": target.center, "drag_left": target.right_edge}.get(
        control.action, target.left_edge)
    client.mouse_move(*start)
    sleep(settle)
    before_tree = client.ui_tree()
    targets = find(before_tree, control.pattern)
    if not targets or not targets[0].visible:
        return Result(control.name, "fail",
                      f"{target.name} went away once the mouse arrived",
                      element=target.name)
    target = targets[0]

    shot_before = shot_after = None
    screenshot_stable = None
    if control.observe in ("any", "screenshot") and not control.verify:
        try:
            first = client.screenshot()
            sleep(settle)
            shot_before = client.screenshot()
            # A screen that repaints on its own (a caret, an animation)
            # can't prove the click did it.
            screenshot_stable = first == shot_before
        except MCPUnavailable:
            if control.observe == "screenshot":
                return Result(control.name, "inconclusive",
                              "the game doesn't capture screenshots",
                              element=target.name)

    _act(client, control, target, sleep, settle)
    client.mouse_move(*start)  # a drag ends with hover ink somewhere new
    sleep(settle)
    after_tree = client.ui_tree()

    if control.verify:
        ok = bool(control.verify(before_tree, after_tree))
        return Result(control.name, "pass" if ok else "fail",
                      "the caller's check held" if ok
                      else "the caller's check didn't hold",
                      element=target.name,
                      changed=["tree"] if before_tree != after_tree else [])

    changed = []
    tree_changed = (_strip(before_tree, set(ignore_tree_keys))
                    != _strip(after_tree, set(ignore_tree_keys)))
    if tree_changed and control.observe in ("any", "tree"):
        changed.append("tree")
    if shot_before is not None and screenshot_stable:
        shot_after = client.screenshot()
        if shot_after != shot_before:
            changed.append("screenshot")

    if changed:
        return Result(control.name, "pass",
                      f"{' and '.join(changed)} changed",
                      element=target.name, changed=changed)
    if control.no_change_reason:
        return Result(control.name, "pass",
                      f"no observable change, declared: "
                      f"{control.no_change_reason}",
                      element=target.name)
    if control.observe == "screenshot" and screenshot_stable is False:
        return Result(control.name, "inconclusive",
                      "the screen repaints on its own, so a screenshot "
                      "can't attribute a change to the click",
                      element=target.name)
    # Under "any" the tree is still a real observation, so a dead control
    # fails even on an animated screen.
    return Result(control.name, "fail",
                  f"{target.name} did nothing observable: the UI tree "
                  "came back identical"
                  + (" and so did a stable screenshot"
                     if screenshot_stable else
                     "; the screenshot wasn't stable enough to judge"),
                  element=target.name)


def probe_controls(client, controls, settle=0.1, sleep=time.sleep,
                   ignore_tree_keys=()):
    if not controls:
        raise SpecError("no controls; a probe of nothing proves nothing")
    return [probe_control(client, control, settle, sleep, ignore_tree_keys)
            for control in controls]


def load_spec(path):
    try:
        spec = json.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise SpecError(f"couldn't read {path}: {error}") from error
    sessions = spec.get("sessions") if isinstance(spec, dict) else None
    if not sessions:
        raise SpecError('the spec needs a nonempty "sessions" list')
    for session in sessions:
        if not session.get("command") or not session.get("controls"):
            raise SpecError(
                f"session {session.get('name', '?')!r} needs a command and "
                "at least one control")
        for raw in session["controls"]:
            if not raw.get("name") or not raw.get("pattern"):
                raise SpecError("each control needs a name and a pattern")
            unknown = set(raw) - {"name", "pattern", "action", "observe",
                                  "no_change_reason"}
            if unknown:
                raise SpecError(
                    f"control {raw['name']!r}: unknown keys {sorted(unknown)}")
    return sessions


def run_spec(sessions, sleep=time.sleep, log=print):
    everything = []
    for session in sessions:
        log(f"=== {session.get('name', session['command'][0])}")
        controls = [Control(**raw) for raw in session["controls"]]
        try:
            with MCPClient(session["command"],
                           timeout=session.get("timeout", 10.0)) as client:
                client.initialize()
                sleep(session.get("setup_delay", 0.0))
                if not client.ping():
                    raise MCPError("the game didn't answer ping with pong")
                results = probe_controls(
                    client, controls, settle=session.get("settle", 0.1),
                    sleep=sleep,
                    ignore_tree_keys=session.get("ignore_tree_keys", ()))
        except MCPError as error:
            results = [Result(control.name, "inconclusive", str(error))
                       for control in controls]
        for result in results:
            log(f"  {result.status.upper()} {result.control}: {result.reason}")
        everything.extend(results)
    return everything


def exit_code(results):
    if any(result.status == "fail" for result in results):
        return 1
    if any(result.status == "inconclusive" for result in results) or not results:
        return 2
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("spec", help="JSON sessions and controls")
    args = parser.parse_args(argv)
    try:
        results = run_spec(load_spec(args.spec))
    except SpecError as error:
        print(f"interactivity-probe: {error}", file=sys.stderr)
        return 2
    failed = [r.control for r in results if r.status == "fail"]
    inconclusive = [r.control for r in results if r.status == "inconclusive"]
    print(f"interactivity-probe: {len(results) - len(failed) - len(inconclusive)}"
          f"/{len(results)} controls did something")
    if failed:
        print("  failed: " + ", ".join(failed))
    if inconclusive:
        print("  inconclusive: " + ", ".join(inconclusive))
    return exit_code(results)


if __name__ == "__main__":
    raise SystemExit(main())
