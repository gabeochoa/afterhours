#!/usr/bin/env python3
"""Parity with script_headers.h. Same fixtures as e2e_script_headers_test.cpp.

Run: python3 -m unittest test_script_headers (in tools/).
"""
import json
import sys
import unittest
import urllib.parse
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import script_headers as sh  # noqa: E402

FIXTURE = ('# spawn: valley\n# flags: --seed=1 --name "two words, here"\n'
           '# timeout: 45s\n# requires: native, loose_resources\nwait 1\n')


class Headers(unittest.TestCase):
    def test_fixture_matches_cpp(self):
        h = sh.parse_script_headers_text(FIXTURE)
        self.assertEqual(h.errors, [])
        self.assertEqual(h.spawn_location, "valley")
        self.assertEqual(h.flags, ["--seed=1", "--name", "two words, here"])
        self.assertEqual(h.timeout_seconds, 45)
        self.assertEqual(h.requirements, ["native", "loose_resources"])

    def test_full_block(self):
        h = sh.parse_script_headers_text(
            "# timeout: 30\n# flags: --headless --seed=1\n"
            "# requires: gpu, file:assets.dat env:STEAM_SDK\n"
            "# batch: gpu-heavy\n# spawn: server ./game --serve --port={port}\n"
            "# wait_for_log: server:READY\nwait_frames 1\n")
        self.assertEqual(h.spawns[0]["label"], "server")
        self.assertEqual(len(h.spawns[0]["argv"]), 3)
        self.assertEqual(h.wait_for_logs[0], {"label": "server", "needle": "READY"})
        self.assertEqual(h.batch, "gpu-heavy")

    def test_headers_stop_at_first_command(self):
        self.assertIsNone(
            sh.parse_script_headers_text("wait 1\n# timeout: 99\n").timeout_seconds)

    def test_argv_default_and_override(self):
        h = sh.parse_script_headers_text(FIXTURE)
        argv = sh.script_argv("tests/a.e2e", h, default_spawn="gym")
        self.assertIn("--spawn=valley", argv)  # the script wins
        self.assertIn("--timeout=45", argv)
        self.assertEqual(argv[-1], "--test-script=tests/a.e2e")
        bare = sh.parse_script_headers_text("wait 1\n")
        self.assertIn("--spawn=gym",
                      sh.script_argv("a.e2e", bare, default_spawn="gym"))
        flagged = sh.parse_script_headers_text(
            "# flags: --spawn=elsewhere\n# spawn: valley\nwait 1\n")
        argv = sh.script_argv("a.e2e", flagged, default_spawn="gym")
        self.assertEqual([a for a in argv if a.startswith("--spawn")],
                         ["--spawn=elsewhere"])

    def test_query_roundtrips_commas_and_spaces(self):
        argv = ["--name", "two words, here", "--test-script=a b.e2e"]
        query = sh.args_query(argv)
        raw = urllib.parse.parse_qs(query)["args"][0]
        self.assertEqual(json.loads(raw), argv)


if __name__ == "__main__":
    unittest.main()
