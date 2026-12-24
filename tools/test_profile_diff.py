#!/usr/bin/env python3
"""Tests for profile_diff. Run: python3 -m unittest test_profile_diff (in tools/)."""
from __future__ import annotations

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
import profile_diff  # noqa: E402


def snapshot(systems, frame=16.0, counters=()):
    return {
        "frames": 600, "fps": 62.5, "average_frame_ms": frame,
        "p50_ms": frame, "p95_ms": frame + 2, "p99_ms": frame + 4,
        "systems": [
            {"name": n, "phase": p, "mean_ms": ms, "average_frame_ms": ms,
             "recent_average_frame_ms": ms, "peak_frame_ms": ms,
             "last_frame_ms": ms, "calls": c}
            for n, p, ms, c in systems],
        "counters": [{"name": n, "unit": u, "value": v} for n, u, v in counters],
    }


BEFORE = snapshot([("grass", "render", 4.0, 600), ("ai", "update", 0.01, 600),
                   ("gone", "update", 1.0, 600)],
                  counters=[("draws", "calls", 100)])
AFTER = snapshot([("grass", "render", 6.0, 1800), ("ai", "update", 0.05, 600),
                  ("new", "render", 0.5, 600)],
                 frame=18.0, counters=[("draws", "calls", 140)])


class ProfileDiff(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.root = Path(self.dir.name)
        (self.root / "before.json").write_text(json.dumps(BEFORE))
        (self.root / "after.json").write_text(json.dumps(AFTER))

    def tearDown(self):
        self.dir.cleanup()

    def run_tool(self, *args):
        return subprocess.run(
            [sys.executable, str(TOOLS / "profile_diff.py"),
             str(self.root / "before.json"), str(self.root / "after.json"), *args],
            capture_output=True, text=True)

    def test_sorted_by_absolute_regression(self):
        result = profile_diff.diff(BEFORE, AFTER)
        names = [s["name"] for s in result["systems"]]
        # grass +2.0, new +0.5, ai +0.04 (400% and still noise), gone -1.0
        self.assertEqual(names, ["grass", "new", "ai", "gone"])
        self.assertEqual(result["systems"][1]["status"], "added")
        self.assertEqual(result["systems"][3]["status"], "removed")
        self.assertIsNone(result["systems"][1]["delta_percent"])

    def test_table_and_threshold(self):
        ok = self.run_tool()
        self.assertEqual(ok.returncode, 0, ok.stderr)
        self.assertIn("frame 16.000 -> 18.000 ms", ok.stdout)
        self.assertIn("render/grass", ok.stdout)
        self.assertIn("calls 600 -> 1800", ok.stdout)
        self.assertIn("counter draws: 100 -> 140", ok.stdout)
        self.assertEqual(self.run_tool("--fail-over-ms", "0.5").returncode, 1)
        self.assertEqual(self.run_tool("--fail-over-ms", "2.5").returncode, 0)

    def test_json_output(self):
        result = json.loads(self.run_tool("--json").stdout)
        self.assertEqual(result["systems"][0]["delta_ms"], 2.0)

    def test_log_line_input_last_dump_wins(self):
        log = self.root / "run.log"
        log.write_text("noise\n[INFO] " + json.dumps(BEFORE) +
                       "\nmore\n[INFO] " + json.dumps(AFTER) + "\n")
        self.assertEqual(profile_diff.load_snapshot(str(log))["average_frame_ms"], 18.0)

    def test_garbage_is_exit_two(self):
        (self.root / "before.json").write_text("not a profile")
        bad = self.run_tool()
        self.assertEqual(bad.returncode, 2)
        self.assertIn("no profile JSON", bad.stderr)


if __name__ == "__main__":
    unittest.main()
