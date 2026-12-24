#!/usr/bin/env python3
"""Diff two dump_profile --json snapshots, worst regression first.

    dump_profile --json before.json      (in the game, or --json and keep
                                          the log line: this reads either)
    tools/profile_diff.py before.json after.json
    tools/profile_diff.py before.json after.json --fail-over-ms 0.5

Systems are compared by average milliseconds per frame, not per call: a
zone that got cheaper and runs three times as often is a regression, and
per-call means hide exactly that. Added and removed systems count at full
weight. Percentages ride along for reading, but sorting and the failure
threshold are absolute milliseconds, because 400% of 0.01 ms is noise
and 4% of 12 ms is the frame.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path


def load_snapshot(path: str) -> dict:
    text = Path(path).read_text()
    try:
        data = json.loads(text)
    except json.JSONDecodeError:
        data = None
        # A log file: dump_profile --json without a path logs one JSON
        # object on its own line, behind whatever prefix the logger adds.
        # The last such line wins, because that is the dump the run ended on.
        for line in text.splitlines():
            start = line.find('{"frames"')
            if start < 0:
                continue
            try:
                data = json.loads(line[start:])
            except json.JSONDecodeError:
                continue
        if data is None:
            raise ValueError(f"{path}: no profile JSON found")
    if not isinstance(data, dict) or "systems" not in data:
        raise ValueError(f"{path}: not a dump_profile snapshot (no systems)")
    return data


def system_map(snapshot: dict) -> dict[tuple[str, str], dict]:
    return {(s["name"], s.get("phase", "update")): s for s in snapshot["systems"]}


def diff(before: dict, after: dict) -> dict:
    a, b = system_map(before), system_map(after)
    systems = []
    for key in sorted(set(a) | set(b)):
        old, new = a.get(key), b.get(key)
        old_ms = old["average_frame_ms"] if old else 0.0
        new_ms = new["average_frame_ms"] if new else 0.0
        systems.append({
            "name": key[0],
            "phase": key[1],
            "before_ms": old_ms,
            "after_ms": new_ms,
            "delta_ms": new_ms - old_ms,
            "delta_percent": (100.0 * (new_ms - old_ms) / old_ms) if old_ms else None,
            "before_calls": old.get("calls") if old else None,
            "after_calls": new.get("calls") if new else None,
            "status": "added" if old is None else "removed" if new is None else "changed",
        })
    systems.sort(key=lambda s: -s["delta_ms"])

    counters = []
    old_c = {c["name"]: c for c in before.get("counters", [])}
    new_c = {c["name"]: c for c in after.get("counters", [])}
    for name in sorted(set(old_c) | set(new_c)):
        old, new = old_c.get(name), new_c.get(name)
        counters.append({
            "name": name,
            "unit": (new or old).get("unit", ""),
            "before": old["value"] if old else None,
            "after": new["value"] if new else None,
            "delta": (new["value"] - old["value"]) if old and new else None,
        })

    frame = {}
    for field in ("frames", "fps", "average_frame_ms", "p50_ms", "p95_ms",
                  "p99_ms", "average_systems_ms", "average_present_ms",
                  "average_outside_ms"):
        if field in before or field in after:
            frame[field] = {"before": before.get(field), "after": after.get(field)}
    return {"frame": frame, "systems": systems, "counters": counters}


def render(result: dict, min_ms: float) -> str:
    lines = []
    frame = result["frame"]
    if "average_frame_ms" in frame:
        f = frame["average_frame_ms"]
        lines.append(
            f"frame {f['before']:.3f} -> {f['after']:.3f} ms "
            f"({f['after'] - f['before']:+.3f}), "
            f"p99 {frame.get('p99_ms', {}).get('before', 0):.3f} -> "
            f"{frame.get('p99_ms', {}).get('after', 0):.3f} ms, "
            f"frames {frame.get('frames', {}).get('before')} -> "
            f"{frame.get('frames', {}).get('after')}")
    for field, label in (("average_systems_ms", "systems"),
                         ("average_present_ms", "present"),
                         ("average_outside_ms", "outside")):
        if field in frame and frame[field]["before"] is not None \
                and frame[field]["after"] is not None:
            f = frame[field]
            lines.append(f"  {label:<8} {f['before']:.3f} -> {f['after']:.3f} "
                         f"({f['after'] - f['before']:+.3f} ms)")
    shown = [s for s in result["systems"] if abs(s["delta_ms"]) >= min_ms]
    hidden = len(result["systems"]) - len(shown)
    lines.append("")
    lines.append(f"{'delta ms':>9}  {'before':>8}  {'after':>8}  {'%':>7}  system")
    for s in shown:
        percent = f"{s['delta_percent']:+.0f}%" if s["delta_percent"] is not None else "-"
        note = "" if s["status"] == "changed" else f"  ({s['status']})"
        if s["before_calls"] is not None and s["after_calls"] is not None \
                and s["before_calls"] != s["after_calls"]:
            note += f"  (calls {s['before_calls']} -> {s['after_calls']})"
        lines.append(
            f"{s['delta_ms']:+9.3f}  {s['before_ms']:8.3f}  {s['after_ms']:8.3f}  "
            f"{percent:>7}  {s['phase']}/{s['name']}{note}")
    if hidden:
        lines.append(f"({hidden} systems under {min_ms} ms of change)")
    changed_counters = [c for c in result["counters"]
                        if c["delta"] is None or c["delta"] != 0]
    if changed_counters:
        lines.append("")
        for c in changed_counters:
            lines.append(f"counter {c['name']}: {c['before']} -> {c['after']} {c['unit']}")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("before")
    parser.add_argument("after")
    parser.add_argument("--json", action="store_true",
                        help="machine-readable diff instead of the table")
    parser.add_argument("--min-ms", type=float, default=0.01,
                        help="hide systems that moved less than this (table only)")
    parser.add_argument("--fail-over-ms", type=float, default=None,
                        help="exit 1 when any system regressed by more than this")
    args = parser.parse_args(argv)
    try:
        result = diff(load_snapshot(args.before), load_snapshot(args.after))
    except (OSError, ValueError, KeyError) as error:
        print(f"profile_diff: {error}", file=sys.stderr)
        return 2
    print(json.dumps(result, indent=2) if args.json else render(result, args.min_ms))
    if args.fail_over_ms is not None:
        worst = max((s["delta_ms"] for s in result["systems"]), default=0.0)
        if worst > args.fail_over_ms:
            print(f"profile_diff: worst regression {worst:+.3f} ms is over "
                  f"{args.fail_over_ms} ms", file=sys.stderr)
            return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
