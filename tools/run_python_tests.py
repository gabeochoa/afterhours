#!/usr/bin/env python3
"""Run every tools/test_*.py, and refuse to pass on nothing.

CI builds C++ binaries and runs them, so a Python test beside a tool ran
nowhere unless somebody remembered it by hand. Discovery is the wiring:
a new test file needs no workflow or Makefile edit to be covered.

The two exceptions already run from a C++ gate in the macOS job, which is
also where their toolchains would belong. This script checks that gate
still exists rather than trusting the exclusion, because an exclusion
whose gate is gone is the same orphaned check in a new costume.
"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

GATED_ELSEWHERE = {
    "test_web_smoke": "tests/web_smoke_gate_test.cpp",
    "test_zig_sources": "tests/zig_sources_gate_test.cpp",
}


def collect(tools: Path) -> tuple[unittest.TestSuite, list[str], list[str]]:
    suite = unittest.TestSuite()
    loader = unittest.TestLoader()
    included, excluded = [], []
    for path in sorted(tools.glob("test_*.py")):
        gate = GATED_ELSEWHERE.get(path.stem)
        if gate is not None:
            if not (tools.parent / gate).is_file():
                raise ValueError(
                    f"{path.name} is excluded because {gate} runs it, "
                    f"but {gate} does not exist")
            excluded.append(f"{path.stem} (run by {gate})")
            continue
        included.append(path.stem)
        suite.addTests(loader.discover(
            str(tools), pattern=path.name, top_level_dir=str(tools)))
    return suite, included, excluded


def main(argv: list[str]) -> int:
    if len(argv) > 2:
        print("usage: run_python_tests.py [tools-directory]", file=sys.stderr)
        return 2
    tools = (Path(argv[1]).resolve() if len(argv) == 2
             else Path(__file__).resolve().parent)
    if not tools.is_dir():
        print(f"no tools directory at {tools}", file=sys.stderr)
        return 2
    try:
        suite, included, excluded = collect(tools)
    except ValueError as error:
        print(error, file=sys.stderr)
        return 2
    for name in excluded:
        print(f"Not here: {name}")
    count = suite.countTestCases()
    print(f"Discovered {count} Python tests in {len(included)} modules: "
          + (", ".join(included) or "none"))
    if count == 0:
        print(f"no Python tests discovered under {tools}; a check that "
              "scans nothing must fail", file=sys.stderr)
        return 2
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    if result.skipped:
        print(f"WARNING: {len(result.skipped)} tests skipped",
              file=sys.stderr)
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
