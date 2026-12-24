#!/usr/bin/env python3
"""Compile one consumer strict, library on -I, against a reviewed allowance.

New or increased warnings fail; decreases only print, since clang versions
disagree. --update rewrites the allowance, --self-test is the negative control.
"""
import os
import re
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ALLOWANCE = ROOT / "tools" / "strict_consumer_allowance.txt"
SOURCE = ROOT / "examples" / "catalog" / "ui" / "hello" / "main.cpp"
DIAGNOSTIC = re.compile(r"^(.+?):\d+:\d+: warning: .*\[(-W[\w-]+)\]$")


def repo_path(raw):
    path = Path(raw)
    if not path.is_absolute():
        path = (SOURCE.parent / path)
    try:
        rel = path.resolve().relative_to(ROOT.resolve())
    except (ValueError, OSError):
        return None
    if rel.parts and rel.parts[0] == "vendor":
        return None
    return rel.as_posix()


def count_warnings(text):
    matches = (DIAGNOSTIC.match(line.strip()) for line in text.splitlines())
    return Counter((rel, m.group(2)) for m in matches if m
                   for rel in [repo_path(m.group(1))] if rel)


def read_allowance():
    counts = Counter()
    lines = ALLOWANCE.read_text().splitlines() if ALLOWANCE.exists() else []
    for line in map(str.strip, lines):
        if not line or line.startswith("#"):
            continue
        path, flag, count = line.rsplit(" ", 2)
        counts[(path, flag)] = int(count)
    return counts


def render(counts):
    lines = ["# Reviewed allowance per file/flag; raising it needs a reason."]
    lines += [f"{path} {flag} {count}"
              for (path, flag), count in sorted(counts.items()) if count]
    return "\n".join(lines) + "\n"


def differences(actual, allowed, increased=True):
    op = int.__gt__ if increased else int.__lt__
    return [f"{k[0]} {k[1]}: {actual[k]} warnings, allowance {allowed[k]}"
            for k in sorted(set(actual) | set(allowed))
            if op(actual[k], allowed[k])]


def compile_consumer():
    brew = os.environ.get("BREW_PREFIX") or subprocess.check_output(
        ["brew", "--prefix"], text=True).strip()
    raylib = os.environ.get("RAYLIB_PREFIX") or subprocess.check_output(
        ["brew", "--prefix", "raylib"], text=True).strip()
    with tempfile.TemporaryDirectory() as tmp:
        include = Path(tmp) / "include"
        include.mkdir()
        (include / "afterhours").symlink_to(ROOT, target_is_directory=True)
        command = [
            os.environ.get("CXX", "clang++"), "-std=c++23", "-Wall",
            "-Wextra", "-Wpedantic", "-Wuninitialized", "-Wshadow",
            "-Wconversion", "-fno-color-diagnostics",
            "-ferror-limit=0", "-DAFTER_HOURS_USE_RAYLIB", "-DFMT_HEADER_ONLY",
            # Only our warnings count: vendor, fmt and raylib stay system.
            "-I", str(include),
            "-isystem", str(ROOT / "vendor"),
            "-isystem", f"{brew}/include",
            "-isystem", f"{raylib}/include",
            "-c", str(SOURCE), "-o", str(Path(tmp) / "hello.o"),
        ]
        result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode:
        sys.stderr.write(result.stderr)
        raise SystemExit("strict consumer did not compile")
    return result.stderr


def self_test():
    log = (f"{ROOT}/src/plugins/ui/systems.h:10:3: warning: declaration "
           "shadows [-Wshadow]\n"
           f"{ROOT}/vendor/fmt/format.h:1:1: warning: x [-Wshadow]\n")
    actual = count_warnings(log)
    assert actual == Counter({("src/plugins/ui/systems.h", "-Wshadow"): 1})
    assert differences(actual, Counter()), "a new warning must fail"
    assert not differences(Counter(), actual)
    assert differences(Counter(), actual, increased=False)
    assert not differences(actual, actual)
    print("strict consumer self-test ok (a new warning fails)")


def main():
    if "--self-test" in sys.argv:
        self_test()
        return
    actual = count_warnings(compile_consumer())
    total = sum(actual.values())
    if "--update" in sys.argv:
        ALLOWANCE.write_text(render(actual))
        print(f"allowance rewritten: {total} warnings in {len(actual)} "
              "file/flag pairs")
        return
    allowed = read_allowance()
    diff = differences(actual, allowed)
    if diff:
        print("strict consumer warnings moved:")
        for line in diff:
            print(f"  {line}")
        print("Fix the warning, or review it and run "
              "tools/strict_consumer.py --update in the same change.")
        raise SystemExit(1)
    for line in differences(actual, allowed, increased=False):
        print(f"  below allowance, lower it: {line}")
    print(f"strict consumer ok: {total} warnings, none past the allowance")


if __name__ == "__main__":
    main()
