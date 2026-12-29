#!/usr/bin/env python3
"""Discover tools/test_*.py; fail on nothing or a missing exclusion gate."""

import argparse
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
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tools", nargs="?", type=Path,
                        default=Path(__file__).resolve().parent)
    tools = parser.parse_args(argv[1:]).tools.resolve()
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
