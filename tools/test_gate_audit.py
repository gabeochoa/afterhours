#!/usr/bin/env python3
"""Fixture-project tests for gate_audit.py.

The fixture is a tiny game: a build that copies src/ into output/, gates
that read the built copy, and a defect table with known answers. One gate
in it is deliberately toothless, because reporting that gate is the whole
point of the tool.

Run: python3 -m unittest test_gate_audit (in tools/).
"""

import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import gate_audit

APP = "leak = 0\ncpu = 0\ncap = on\n"

BUILD = """
import pathlib, shutil, sys
root = pathlib.Path(__file__).parent
text = (root / "src/app.txt").read_text()
if "BUILD_BREAK" in text:
    sys.exit(3)
(root / "output").mkdir(exist_ok=True)
shutil.copy(root / "src/app.txt", root / "output/app.txt")
"""

GATE = """
import os, pathlib, sys
root = pathlib.Path(__file__).parent
built = root / "output/app.txt"
text = built.read_text() if built.exists() else ""
scene = sys.argv[1]
if scene == "hollow":
    print("[hollow] PASS")  # asserts nothing; the audit has to say so
elif scene == "always-red":
    print("[soak] RSS FAIL slope +999 KB/1000f")
    sys.exit(1)
elif "leak = huge" in text:
    print("FAIL: the run ended before it reached a verdict (rc=137), twice.")
    sys.exit(1)
elif "leak = 1" in text or os.environ.get("FORCE_LEAK") == "1":
    print("[soak] RSS FAIL slope +512 KB/1000f")
    sys.exit(1)
elif "cpu = 1" in text and scene == "soak":
    print("[soak] cpu time FAIL slope +2.0 ms/1000f")
    sys.exit(1)
else:
    print(f"[{scene}] PASS")
"""

GATES = """
import sys
BUILDS = {"app": [sys.executable, "build.py"], "none": None}
GATES = {
    "soak-gate": {"command": [sys.executable, "gate.py", "soak"]},
    "scaling-gate": [sys.executable, "gate.py", "scaling"],
    "hollow-gate": [sys.executable, "gate.py", "hollow"],
}
"""


class FixtureProject(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        (self.root / "src").mkdir()
        (self.root / "src/app.txt").write_text(APP)
        (self.root / "build.py").write_text(BUILD)
        (self.root / "gate.py").write_text(GATE)

    def tearDown(self):
        self.tmp.cleanup()

    def table(self, defects, gates=GATES):
        path = self.root / "gate_table.py"
        path.write_text(gates + "\nDEFECTS = {\n" + defects + "\n}\n")
        return gate_audit.load_table(path)

    def audit(self, table, names=None, baseline=True):
        results = gate_audit.run_audit(table, names, baseline=baseline,
                                       log=lambda *_: None)
        return {result.defect: result for result in results}, results


class AuditTests(FixtureProject):
    def test_it_reports_a_vacuous_gate_and_a_watchdog_trip(self):
        table = self.table("""
            "soak.stale": dict(gate="soak-gate", build="app",
                expect=r"RSS FAIL",
                patches=[("src/app.txt", "gone = 0", "gone = 1")]),
            "soak.huge": dict(gate="soak-gate", build="app",
                expect=r"RSS FAIL",
                patches=[("src/app.txt", "leak = 0", "leak = huge")]),
            "soak.wrong_row": dict(gate="soak-gate", build="app",
                expect=r"RSS FAIL",
                patches=[("src/app.txt", "cpu = 0", "cpu = 1")]),
            "hollow.leak": dict(gate="hollow-gate", build="app",
                expect=r"RSS FAIL",
                patches=[("src/app.txt", "leak = 0", "leak = 1")]),
            "scaling.cap": dict(gate="scaling-gate", build="app",
                expected_rc=0,
                blind_spot=dict(
                    missed="removing the cap while the window remains",
                    rationale="the window still bounds the rows",
                    covered_by="soak-gate"),
                patches=[("src/app.txt", "cap = on", "cap = off")]),
            "soak.env": dict(gate="soak-gate", build="app",
                expect=r"RSS FAIL", env={"FORCE_LEAK": "1"}),
            "soak.leak": dict(gate="soak-gate", build="app",
                expect=r"RSS FAIL",
                patches=[("src/app.txt", "leak = 0", "leak = 1")]),
        """)
        by_name, results = self.audit(table)

        self.assertEqual(by_name["soak.leak"].status, "pass")
        self.assertEqual(by_name["soak.leak"].kind, "caught")
        self.assertEqual((by_name["hollow.leak"].status,
                          by_name["hollow.leak"].kind), ("fail", "vacuous"))
        self.assertIn("cannot catch it", by_name["hollow.leak"].reason)
        self.assertEqual(by_name["soak.huge"].status, "inconclusive")
        self.assertEqual(by_name["soak.huge"].kind, "no-verdict")
        self.assertEqual((by_name["soak.wrong_row"].status,
                          by_name["soak.wrong_row"].kind),
                         ("fail", "wrong-row"))
        self.assertEqual(by_name["scaling.cap"].kind, "blind-spot")
        self.assertEqual(by_name["scaling.cap"].blind_spot["covered_by"],
                         "soak-gate")
        # The stale anchor came first and cost the table nothing after it.
        self.assertEqual(by_name["soak.stale"].kind, "stale-anchor")
        self.assertEqual(by_name["soak.env"].status, "pass")
        self.assertEqual(len(results), 7)
        self.assertEqual(gate_audit.exit_code(results), 1)
        self.assertEqual((self.root / "src/app.txt").read_text(), APP)
        # The last defect rebuilt output/ with the leak in it, so a clean
        # copy here proves the restore rebuilds too.
        self.assertEqual((self.root / "output/app.txt").read_text(), APP)

    def test_a_gate_that_is_already_red_proves_nothing(self):
        gates = """
import sys
BUILDS = {"app": [sys.executable, "build.py"]}
GATES = {"soak-gate": [sys.executable, "gate.py", "always-red"]}
"""
        defects = """
            "soak.leak": dict(gate="soak-gate", build="app",
                expect=r"RSS FAIL",
                patches=[("src/app.txt", "leak = 0", "leak = 1")]),
        """
        table = self.table(defects, gates)
        by_name, results = self.audit(table)
        self.assertEqual(by_name["soak.leak"].status, "inconclusive")
        self.assertEqual(by_name["soak.leak"].kind, "baseline")
        self.assertEqual(gate_audit.exit_code(results), 2)
        by_name, _ = self.audit(table, baseline=False)
        self.assertEqual(by_name["soak.leak"].status, "pass")

    def test_a_defect_that_does_not_build_is_not_a_gate_failure(self):
        table = self.table("""
            "soak.leak": dict(gate="soak-gate", build="app",
                expect=r"RSS FAIL",
                patches=[("src/app.txt", "leak = 0", "BUILD_BREAK")]),
            "scaling.leak": dict(gate="scaling-gate", build="app",
                expect=r"RSS FAIL",
                patches=[("src/app.txt", "leak = 0", "leak = 1")]),
            "hollow.leak": dict(gate="hollow-gate", build="app",
                expect=r"RSS FAIL",
                patches=[("src/app.txt", "leak = 0", "leak = 1")]),
        """)
        by_name, _ = self.audit(table)
        self.assertEqual(by_name["soak.leak"].status, "inconclusive")
        self.assertEqual(by_name["soak.leak"].kind, "build-failed")
        self.assertEqual((self.root / "src/app.txt").read_text(), APP)

    def test_classification_of_infrastructure_and_crashes(self):
        table = self.table("""
            "soak.leak": dict(gate="soak-gate", expect=r"RSS FAIL",
                env={"FORCE_LEAK": "1"}),
            "scaling.cap": dict(gate="scaling-gate", expected_rc=0,
                blind_spot=dict(missed="a", rationale="b", covered_by="c"),
                patches=[("src/app.txt", "cap = on", "cap = off")]),
            "hollow.leak": dict(gate="hollow-gate", expect=r"RSS FAIL",
                env={"FORCE_LEAK": "1"}),
        """)
        leak = table.defects["soak.leak"]
        self.assertEqual(gate_audit.classify(table, leak, 2, "RSS FAIL")[1],
                         "infrastructure")
        self.assertEqual(gate_audit.classify(table, leak, -9, "RSS FAIL")[1],
                         "crash-or-kill")
        self.assertEqual(
            gate_audit.classify(table, leak, None, "", timed_out=True)[:2],
            ("inconclusive", "timeout"))
        # A blind spot the gate learned to catch is a stale table.
        cap = table.defects["scaling.cap"]
        self.assertEqual(gate_audit.classify(table, cap, 1, "FAIL")[:2],
                         ("fail", "blind-spot-changed"))
        self.assertEqual(gate_audit.classify(table, cap, 0, "INCONCLUSIVE")[0],
                         "inconclusive")

    def test_the_cli_runs_a_subset_and_writes_results(self):
        self.table("""
            "soak.leak": dict(gate="soak-gate", build="app",
                expect=r"RSS FAIL",
                patches=[("src/app.txt", "leak = 0", "leak = 1")]),
            "scaling.leak": dict(gate="scaling-gate", build="app",
                expect=r"RSS FAIL",
                patches=[("src/app.txt", "leak = 0", "leak = 1")]),
            "hollow.leak": dict(gate="hollow-gate", build="app",
                expect=r"RSS FAIL",
                patches=[("src/app.txt", "leak = 0", "leak = 1")]),
        """)
        table_path = str(self.root / "gate_table.py")
        self.assertEqual(gate_audit.main([table_path, "--list"]), 0)
        out = self.root / "audit-out"
        self.assertEqual(
            gate_audit.main([table_path, "soak.leak", "--out", str(out)]), 0)
        rows = json.loads((out / "results.json").read_text())
        self.assertEqual([(r["defect"], r["kind"]) for r in rows],
                         [("soak.leak", "caught")])
        self.assertEqual(gate_audit.main([table_path, "nope"]), 2)


class TableTests(FixtureProject):
    def test_an_empty_table_is_refused(self):
        path = self.root / "gate_table.py"
        path.write_text("GATES = {}\nDEFECTS = {}\n")
        with self.assertRaisesRegex(gate_audit.TableError, "proves nothing"):
            gate_audit.load_table(path)

    def test_a_gate_with_no_defect_fails_a_full_audit(self):
        table = self.table("""
            "soak.leak": dict(gate="soak-gate", expect=r"RSS FAIL",
                env={"FORCE_LEAK": "1"}),
        """)
        with self.assertRaisesRegex(gate_audit.TableError, "hollow-gate"):
            gate_audit.run_audit(table, log=lambda *_: None)
        by_name, _ = self.audit(table, ["soak.leak"])
        self.assertEqual(by_name["soak.leak"].status, "pass")

    def test_the_table_must_name_the_row_and_the_blind_spot(self):
        cases = [
            ('"x": dict(gate="soak-gate", env={"A": "1"}),', "needs expect"),
            ('"x": dict(gate="soak-gate", expected_rc=0, env={"A": "1"}),',
             "covered_by"),
            ('"x": dict(gate="nope", expect="y", env={"A": "1"}),',
             "unknown gate"),
            ('"x": dict(gate="soak-gate", expect="y"),', "introduces no defect"),
            ('"x": dict(gate="soak-gate", expect="y", '
             'patches=[("../outside.txt", "a", "b")]),', "escapes"),
            ('"x": dict(gate="soak-gate", expect="y", expected_rc=2, '
             'env={"A": "1"}),', "only be 0 or 1"),
        ]
        for defects, message in cases:
            with self.subTest(message=message):
                with self.assertRaisesRegex(gate_audit.TableError, message):
                    self.table(defects)


if __name__ == "__main__":
    unittest.main()
