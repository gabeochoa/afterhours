#!/usr/bin/env python3
"""The runner must fail on nothing, on a red test, and on a missing gate."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

RUNNER = Path(__file__).resolve().parent / "run_python_tests.py"
PASSING = ("import unittest\n\n\nclass T(unittest.TestCase):\n"
           "    def test_it(self):\n        self.assertTrue(True)\n")
FAILING = PASSING.replace("assertTrue", "assertFalse")


class RunnerTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.tools = Path(self.tmp.name) / "tools"
        self.tools.mkdir()

    def tearDown(self):
        self.tmp.cleanup()

    def run_runner(self):
        return subprocess.run([sys.executable, str(RUNNER), str(self.tools)],
                              capture_output=True, text=True)

    def test_an_empty_directory_fails(self):
        result = self.run_runner()
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
        self.assertIn("scans nothing", result.stderr)

    def test_a_discovered_test_runs_and_is_counted(self):
        (self.tools / "test_alpha.py").write_text(PASSING)
        result = self.run_runner()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("Discovered 1 Python tests in 1 modules: test_alpha",
                      result.stdout)

    def test_a_red_test_is_red(self):
        (self.tools / "test_alpha.py").write_text(FAILING)
        self.assertEqual(self.run_runner().returncode, 1)

    def test_an_import_error_is_red_not_skipped(self):
        (self.tools / "test_alpha.py").write_text("import not_a_real_module\n")
        result = self.run_runner()
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)

    def test_a_gated_module_needs_its_gate(self):
        (self.tools / "test_zig_sources.py").write_text(PASSING)
        missing = self.run_runner()
        self.assertEqual(missing.returncode, 2, missing.stdout + missing.stderr)
        self.assertIn("zig_sources_gate_test.cpp", missing.stderr)

        gate = self.tools.parent / "tests" / "zig_sources_gate_test.cpp"
        gate.parent.mkdir()
        gate.write_text("int main() { return 0; }\n")
        (self.tools / "test_alpha.py").write_text(PASSING)
        gated = self.run_runner()
        self.assertEqual(gated.returncode, 0, gated.stdout + gated.stderr)
        self.assertIn("Not here: test_zig_sources", gated.stdout)


if __name__ == "__main__":
    unittest.main()
