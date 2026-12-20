#!/usr/bin/env python3
"""Tests for e2e_parallel_runner, against a tiny fixture binary.

The fixture is a Python script the runner spawns per .e2e script; it
reads markers out of the script body, so a test script declares its own
behaviour: `fixture_sleep 0.5`, `fixture_exit 3`, `fixture_print x`.
Run: python3 -m unittest test_e2e_parallel_runner (in tools/).
"""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
RUNNER = TOOLS / "e2e_parallel_runner.py"
sys.path.insert(0, str(TOOLS))

import e2e_parallel_runner as runner_mod  # noqa: E402

FIXTURE = r"""
import json, os, pathlib, socket, sys, time
mode = sys.argv[1] if len(sys.argv) > 1 else ""
if mode in ("--batch-json", "--batch-lines"):
    # argv: mode dir results. Marks one batch invocation, then answers
    # for every script that didn't ask to go missing.
    marker = os.environ.get("E2E_TEST_MARKER")
    if marker:
        with open(marker, "a") as f:
            f.write("batch " + os.environ.get("HOME", "") + "\n")
    records = []
    for path in sorted(pathlib.Path(sys.argv[2]).glob("*.e2e")):
        text = path.read_text()
        if "fixture_batch_omit" in text:
            continue
        passed = "fixture_batch_fail" not in text
        records.append({"name": path.stem, "passed": passed})
        if mode == "--batch-lines":
            print(f"[INFO] [{'PASS' if passed else 'FAIL'}] {path.stem}")
    if mode == "--batch-json":
        pathlib.Path(sys.argv[3]).write_text(json.dumps({"scripts": records}))
    sys.exit(0 if all(r["passed"] for r in records) else 1)
if mode == "--serve":
    port = int(sys.argv[2])
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", port))
    srv.listen(1)
    print("READY", flush=True)
    try:
        conn, _ = srv.accept()
        conn.sendall(b"hello")
        conn.close()
        time.sleep(5)
    except Exception:
        pass
    sys.exit(0)
script = sys.argv[1]
text = open(script).read()
marker = os.environ.get("E2E_TEST_MARKER")
def stamp(tag):
    if marker:
        with open(marker, "a") as f:
            f.write(f"{tag} {time.time():.3f}\n")
stamp("start")
for line in text.splitlines():
    parts = line.split()
    if not parts:
        continue
    if parts[0] == "fixture_sleep":
        time.sleep(float(parts[1]))
    elif parts[0] == "fixture_print":
        print(" ".join(parts[1:]), flush=True)
    elif parts[0] == "fixture_connect":
        s = socket.create_connection(("127.0.0.1", int(os.environ["E2E_PORT"])))
        data = s.recv(16)
        print("connected:" + data.decode(), flush=True)
        s.close()
    elif parts[0] == "fixture_exit":
        stamp("end")
        sys.exit(int(parts[1]))
    elif parts[0] == "fixture_mark":
        if marker:
            with open(marker, "a") as f:
                f.write(" ".join(parts[1:]) + "\n")
    elif parts[0] == "fixture_record_env":
        if marker:
            with open(marker, "a") as f:
                f.write(f"{parts[1]}={os.environ.get(parts[2], '<unset>')}\n")
    elif parts[0] == "fixture_write_home":
        p = pathlib.Path(os.environ["HOME"]) / parts[1]
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text("save")
    elif parts[0] == "fixture_expect_home_absent":
        if (pathlib.Path(os.environ["HOME"]) / parts[1]).exists():
            print("saw another run's save", flush=True)
            sys.exit(3)
stamp("end")
"""


class HeaderTests(unittest.TestCase):
    def test_parse_headers(self) -> None:
        h = runner_mod.parse_headers(
            "# timeout: 12\n# flags: --a \"two words\"\n# batch: g\n"
            "# spawn: srv ./srv --x\n# wait_for_log: srv:UP\ncmd\n")
        self.assertEqual(h.timeout, 12)
        self.assertEqual(h.flags, ["--a", "two words"])
        self.assertEqual(h.batch, "g")
        self.assertEqual(h.spawns[0][0], "srv")
        self.assertEqual(h.wait_for_logs, [("srv", "UP")])
        self.assertEqual(h.errors, [])

    def test_bad_timeout_is_an_error(self) -> None:
        h = runner_mod.parse_headers("# timeout: soon\ncmd\n")
        self.assertTrue(h.errors)

    def test_env_tier_and_xfail_headers(self) -> None:
        h = runner_mod.parse_headers(
            "# env: GAME_SEED=7 GAME_NAME='two words' EMPTY=\n"
            "# env: OTHER={tmp}/save\n# tier: visual, slow\n"
            "# @xfail bogus keys must fail fast\ncmd\n")
        self.assertEqual(h.errors, [])
        self.assertEqual(h.env, {"GAME_SEED": "7", "GAME_NAME": "two words",
                                 "EMPTY": "", "OTHER": "{tmp}/save"})
        self.assertEqual(h.tiers, ["visual", "slow"])
        self.assertEqual(h.xfail, "bogus keys must fail fast")
        self.assertEqual(runner_mod.parse_headers("# @slow\ncmd\n").tiers,
                         ["slow"])
        self.assertEqual(runner_mod.parse_headers("cmd\n").effective_tiers,
                         ["fast"])
        # A word that only starts with a tag stays a comment.
        self.assertEqual(runner_mod.parse_headers("# @slowly now\ncmd\n").tiers,
                         [])

    def test_bad_env_is_an_error(self) -> None:
        for text in ("# env: NOPE\n", "# env: 1X=2\n", "# env: A=1 A=2\n",
                     "# env: E2E_PORT=1\n", "# env:\n", "# tier: a/b\n"):
            self.assertTrue(runner_mod.parse_headers(text + "cmd\n").errors,
                            text)


    def test_default_batch_argv_uses_the_library_harness(self) -> None:
        args = argparse.Namespace(binary="./game", command=None,
                                  batch_command=None, extra_arg=["--headless"],
                                  provides="", inherit_home=False)
        runner = runner_mod.Runner(args)
        job = runner_mod.Job(0, Path("a.e2e"),
                             runner_mod.parse_headers("# flags: --spawn park\n"))
        argv = runner.batch_argv([job], {"dir": "/tmp/d", "results": "/tmp/r.json",
                                         "binary": "./game", "port": "1",
                                         "tmp": "/tmp", "home": "/tmp/home"})
        self.assertEqual(argv, ["./game", "--test-script-dir", "/tmp/d",
                                "--results-json", "/tmp/r.json", "--headless",
                                "--spawn", "park"])


class RunnerTests(unittest.TestCase):
    def setUp(self) -> None:
        self._td = tempfile.TemporaryDirectory()
        self.dir = Path(self._td.name)
        self.fixture = self.dir / "fixture.py"
        self.fixture.write_text(FIXTURE, encoding="utf-8")
        self.tmp_root = self.dir / "tmp"
        self.tmp_root.mkdir()

    def tearDown(self) -> None:
        self._td.cleanup()

    def script(self, name: str, body: str) -> Path:
        path = self.dir / f"{name}.e2e"
        path.write_text(body, encoding="utf-8")
        return path

    def run_runner(self, scripts, *extra, env_extra=None, jobs=4):
        env = dict(os.environ)
        env.pop("E2E_TEST_MARKER", None)
        if env_extra:
            env.update(env_extra)
        cmd = [sys.executable, str(RUNNER), "--jobs", str(jobs),
               "--tmp-root", str(self.tmp_root),
               "--command",
               f"{sys.executable} {self.fixture} {{script}}",
               *[str(s) for s in scripts], *extra]
        started = time.monotonic()
        proc = subprocess.run(cmd, capture_output=True, text=True, env=env)
        return proc, time.monotonic() - started

    def test_parallel_pass_and_summary(self) -> None:
        scripts = [self.script(f"s{i}", "fixture_sleep 0.6\nfixture_print ok\n")
                   for i in range(4)]
        proc, elapsed = self.run_runner(scripts)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn("run=4 passed=4", proc.stdout)
        # Serial would take ~2.4s; parallel must come in well under.
        self.assertLess(elapsed, 2.0)

    def test_failure_tail_and_exit_code(self) -> None:
        bad = self.script("bad", "fixture_print first\nfixture_print last\n"
                                 "fixture_exit 3\n")
        good = self.script("good", "fixture_print fine\n")
        proc, _ = self.run_runner([good, bad])
        self.assertEqual(proc.returncode, 1)
        self.assertIn("FAIL    bad", proc.stdout)
        self.assertIn("last", proc.stdout)
        self.assertIn("run=2 passed=1 failed=1", proc.stdout)

    def test_header_timeout_enforced(self) -> None:
        slow = self.script("slow", "# timeout: 0.5\nfixture_sleep 5\n")
        proc, elapsed = self.run_runner([slow])
        self.assertEqual(proc.returncode, 1)
        self.assertIn("TIMEOUT slow", proc.stdout)
        self.assertLess(elapsed, 3.0)

    def test_requires_skips_not_fails(self) -> None:
        needy = self.script(
            "needy", "# requires: cmd:definitely-not-a-real-cmd-xyz\n"
                     "fixture_print hi\n")
        proc, _ = self.run_runner([needy])
        self.assertEqual(proc.returncode, 0, proc.stdout)
        self.assertIn("SKIP    needy", proc.stdout)
        self_sufficient = self.script(
            "self_sufficient",
            "# env: GAME_FIXTURE=pro\n# requires: env:GAME_FIXTURE\n"
            "fixture_print hi\n")
        proc, _ = self.run_runner([self_sufficient])
        self.assertIn("PASS    self_sufficient", proc.stdout)

    def test_batch_group_serializes(self) -> None:
        marker = self.dir / "marks.txt"
        body = "# batch: shared\nfixture_sleep 0.4\n"
        scripts = [self.script("b1", body), self.script("b2", body)]
        proc, elapsed = self.run_runner(
            scripts, env_extra={"E2E_TEST_MARKER": str(marker)})
        self.assertEqual(proc.returncode, 0, proc.stdout)
        # Same batch: the two 0.4s sleeps cannot overlap.
        self.assertGreaterEqual(elapsed, 0.75)

    def test_spawn_wait_for_log_and_free_port(self) -> None:
        client = self.script(
            "client",
            f"# spawn: server {sys.executable} {self.fixture} --serve {{port}}\n"
            "# wait_for_log: server:READY\n"
            "fixture_connect\n")
        proc, _ = self.run_runner([client])
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn("PASS    client", proc.stdout)

    def marks(self, marker):
        return [line for line in marker.read_text().splitlines()
                if not line.startswith(("start ", "end "))]

    def test_env_header_reaches_only_its_own_child(self) -> None:
        marker = self.dir / "marks.txt"
        with_env = self.script(
            "with_env", "# env: GAME_FIXTURE=pro GAME_TMP={tmp}\n"
                        "fixture_record_env with GAME_FIXTURE\n"
                        "fixture_record_env tmp GAME_TMP\n"
                        "fixture_record_env owned E2E_TMPDIR\n")
        sibling = self.script("sibling",
                              "fixture_record_env sibling GAME_FIXTURE\n")
        proc, _ = self.run_runner([with_env, sibling],
                                  env_extra={"E2E_TEST_MARKER": str(marker)})
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        marks = dict(line.split("=", 1) for line in self.marks(marker))
        self.assertEqual(marks["with"], "pro")
        self.assertEqual(marks["sibling"], "<unset>")
        self.assertEqual(marks["tmp"], marks["owned"])  # placeholders expand

    def test_private_home_hides_another_runs_save(self) -> None:
        marker = self.dir / "marks.txt"
        writer = self.script(
            "writer", "# batch: shared\nfixture_write_home save.dat\n"
                      "fixture_record_env writer HOME\n")
        reader = self.script(
            "reader", "# batch: shared\nfixture_expect_home_absent save.dat\n"
                      "fixture_record_env reader HOME\n"
                      "fixture_record_env xdg XDG_CACHE_HOME\n")
        proc, _ = self.run_runner(
            [writer, reader], env_extra={
                "E2E_TEST_MARKER": str(marker),
                "XDG_CACHE_HOME": "/definitely/the/real/cache"})
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        marks = dict(line.split("=", 1) for line in self.marks(marker))
        self.assertNotEqual(marks["writer"], marks["reader"])
        self.assertNotEqual(marks["reader"], os.environ.get("HOME"))
        self.assertTrue(marks["xdg"].startswith(marks["reader"]), marks)
        # A rerun gets a fresh home too, not the kept dir of a past life.
        proc, _ = self.run_runner(
            [reader], env_extra={"E2E_TEST_MARKER": str(marker)})
        self.assertEqual(proc.returncode, 0, proc.stdout)

    def test_inherit_home_and_env_home_opt_out(self) -> None:
        marker = self.dir / "marks.txt"
        fake = self.dir / "real-home"
        fake.mkdir()
        plain = self.script("plain", "fixture_record_env home HOME\n")
        proc, _ = self.run_runner(
            [plain], "--inherit-home",
            env_extra={"E2E_TEST_MARKER": str(marker), "HOME": str(fake)})
        self.assertEqual(proc.returncode, 0, proc.stdout)
        self.assertIn(f"home={fake}", self.marks(marker))
        fixture_home = self.script(
            "fixture_home", f"# env: HOME={fake}\n"
                            "fixture_record_env home HOME\n")
        marker.unlink()
        proc, _ = self.run_runner(
            [fixture_home], env_extra={"E2E_TEST_MARKER": str(marker)})
        self.assertEqual(proc.returncode, 0, proc.stdout)
        self.assertIn(f"home={fake}", self.marks(marker))

    def test_seed_reproduces_an_order(self) -> None:
        scripts = [self.script(f"s{i}", f"fixture_mark s{i}\n")
                   for i in range(8)]
        orders = []
        for seed in ("7", "7", "8"):
            marker = self.dir / f"marks{len(orders)}.txt"
            proc, _ = self.run_runner(scripts, "--seed", seed, jobs=1,
                                      env_extra={"E2E_TEST_MARKER": str(marker)})
            self.assertEqual(proc.returncode, 0, proc.stdout)
            self.assertIn(f"shuffled order, seed {seed}", proc.stdout)
            orders.append(self.marks(marker))
        self.assertEqual(orders[0], orders[1])
        self.assertNotEqual(orders[0], orders[2])
        self.assertEqual(sorted(orders[0]), [f"s{i}" for i in range(8)])

    def test_tiers_select_and_default_runs_everything(self) -> None:
        fast = self.script("fast", "fixture_print fast\n")
        slow = self.script("slow", "# @slow\nfixture_print slow\n")
        visual = self.script("visual", "# tier: visual\nfixture_print v\n")
        scripts = [fast, slow, visual]
        proc, _ = self.run_runner(scripts)
        self.assertIn("run=3 passed=3", proc.stdout)
        proc, _ = self.run_runner(scripts, "--tier", "fast")
        self.assertEqual(proc.returncode, 0, proc.stdout)
        self.assertIn("tier fast: 1 of 3 scripts", proc.stdout)
        self.assertIn("run=1 passed=1", proc.stdout)
        proc, _ = self.run_runner(scripts, "--tier", "slow,visual")
        self.assertIn("run=2 passed=2", proc.stdout)
        proc, _ = self.run_runner(scripts, "--tier", "nope")
        self.assertEqual(proc.returncode, 2)
        self.assertIn("selects no scripts", proc.stderr)

    def test_xfail_runs_and_xpass_fails(self) -> None:
        expected = self.script("expected", "# @xfail bogus key\n"
                                           "fixture_exit 3\n")
        proc, _ = self.run_runner([expected])
        self.assertEqual(proc.returncode, 0, proc.stdout)
        self.assertIn("XFAIL   expected", proc.stdout)
        self.assertIn("xfail=1", proc.stdout)
        fixed = self.script("fixed", "# @xfail bogus key\nfixture_print ok\n")
        proc, _ = self.run_runner([fixed])
        self.assertEqual(proc.returncode, 1)
        self.assertIn("XPASS   fixed", proc.stdout)
        # A harness error is never the failure @xfail meant.
        broken = self.script("broken", "# @xfail\n# timeout: soon\n")
        proc, _ = self.run_runner([broken])
        self.assertEqual(proc.returncode, 1)
        self.assertIn("ERROR   broken", proc.stdout)

    def batch_args(self, mode="--batch-json"):
        return ("--batch-size", "12", "--batch-command",
                f"{sys.executable} {self.fixture} {mode} {{dir}} {{results}}")

    def test_batch_failure_reruns_solo_flaky_vs_real(self) -> None:
        marker = self.dir / "marks.txt"
        good = self.script("good", "fixture_mark solo-good\n")
        flaky = self.script("flaky", "fixture_batch_fail\n"
                                     "fixture_mark solo-flaky\n")
        real = self.script("real", "fixture_batch_fail\nfixture_exit 3\n")
        missing = self.script("missing", "fixture_batch_omit\n"
                                         "fixture_mark solo-missing\n")
        off = self.script("off", "# batch: off\nfixture_mark solo-off\n")
        proc, _ = self.run_runner(
            [good, flaky, real, missing, off], *self.batch_args(),
            env_extra={"E2E_TEST_MARKER": str(marker)})
        self.assertEqual(proc.returncode, 1, proc.stdout + proc.stderr)
        self.assertIn("PASS    good", proc.stdout)
        self.assertIn("flaky: failed in batch, passed alone", proc.stdout)
        self.assertIn("flaky: missing from batch, passed alone", proc.stdout)
        self.assertIn("FAIL    real", proc.stdout)
        self.assertIn("also failed in batch (real failure)", proc.stdout)
        self.assertIn("flaky=2", proc.stdout)
        marks = self.marks(marker)
        self.assertEqual(sum(m.startswith("batch ") for m in marks), 1, marks)
        self.assertNotIn("solo-good", marks)  # a batch pass is believed
        for name in ("solo-flaky", "solo-missing", "solo-off"):
            self.assertIn(name, marks)

    def test_batch_reads_pass_fail_lines_and_groups_by_env(self) -> None:
        marker = self.dir / "marks.txt"
        a = self.script("a", "# env: LEVEL=park\nfixture_print a\n")
        b = self.script("b", "# env: LEVEL=park\nfixture_print b\n")
        c = self.script("c", "# env: LEVEL=mine\nfixture_print c\n")
        d = self.script("d", "# env: LEVEL=mine\nfixture_print d\n")
        proc, _ = self.run_runner(
            [a, b, c, d], *self.batch_args("--batch-lines"), jobs=1,
            env_extra={"E2E_TEST_MARKER": str(marker)})
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn("run=4 passed=4", proc.stdout)
        homes = [m.split(" ", 1)[1] for m in self.marks(marker)
                 if m.startswith("batch ")]
        self.assertEqual(len(homes), 2, homes)  # one process per env
        self.assertNotEqual(homes[0], homes[1])  # each with its own HOME

    def test_batch_size_with_command_needs_a_batch_command(self) -> None:
        one = self.script("one", "fixture_print ok\n")
        proc, _ = self.run_runner([one], "--batch-size", "4")
        self.assertEqual(proc.returncode, 2)
        self.assertIn("--batch-command", proc.stderr)

    def test_results_json(self) -> None:
        good = self.script("good", "fixture_print fine\n")
        out = self.dir / "results.json"
        proc, _ = self.run_runner([good], "--results-json", str(out))
        self.assertEqual(proc.returncode, 0)
        data = json.loads(out.read_text(encoding="utf-8"))
        self.assertEqual(data["run"], 1)
        self.assertTrue(data["success"])
        self.assertEqual(data["scripts"][0]["name"], "good")
        self.assertEqual(data["scripts"][0]["tiers"], ["fast"])
        self.assertIsNone(data["seed"])


if __name__ == "__main__":
    unittest.main()
