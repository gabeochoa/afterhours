#!/usr/bin/env python3
"""Time hello header-only against hello with the library.

Serial builds, interleaved repetitions, CPU and wall both reported, and
the load printed because a busy machine moves wall time by more than the
library does. Two numbers matter and they disagree at first: a clean
compiled build also builds the library, and a touched game unit is the
loop a person actually sits in.

The library holds a few small modules today, so the touched unit is
expected to move little. That is the honest baseline the subsystems that
move next are measured against, not a number to round up.
"""

import argparse
import os
import platform
import resource
import shutil
import statistics
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
OUT = ROOT / "output" / "compiled_hello"


def timed(args):
    before = resource.getrusage(resource.RUSAGE_CHILDREN)
    start = time.perf_counter()
    result = subprocess.run(args, cwd=HERE, capture_output=True, text=True)
    wall = time.perf_counter() - start
    after = resource.getrusage(resource.RUSAGE_CHILDREN)
    cpu = (after.ru_utime - before.ru_utime +
           after.ru_stime - before.ru_stime)
    if result.returncode != 0:
        print(result.stdout + result.stderr)
        raise SystemExit(f"{' '.join(args)} failed")
    return cpu, wall


def make(target):
    return timed(["make", "-j1", str(target)])


def remove(*paths):
    for path in paths:
        if path.is_dir():
            shutil.rmtree(path)
        elif path.exists():
            path.unlink()
        dep = Path(str(path) + ".d")
        if dep.exists():
            dep.unlink()


def report(what, samples):
    cpu = statistics.median(s[0] for s in samples)
    wall = statistics.median(s[1] for s in samples)
    every = ", ".join(f"{s[0]:.2f}" for s in samples)
    print(f"{what:<34} cpu {cpu:6.2f}s  wall {wall:6.2f}s  (cpu: {every})")
    return cpu, wall


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--reps", type=int, default=3)
    args = parser.parse_args()

    compiler = subprocess.run(["clang++", "--version"], capture_output=True,
                              text=True).stdout.splitlines()[0]
    print(f"{platform.machine()} {platform.system()}, {compiler}, "
          f"serial, -O0 -g game, -O2 -gline-tables-only library")
    print(f"load before {os.getloadavg()[0]:.1f}")

    remove(OUT)
    clean_plain = [make(OUT / "hello_header_only")]
    remove(OUT / "afterhours", OUT / "hello_compiled.o",
           OUT / "hello_compiled")
    clean_compiled = [make(OUT / "hello_compiled")]

    touched = {"header-only": [], "compiled": []}
    modes = [
        ("header-only", OUT / "hello_header_only.o",
         OUT / "hello_header_only"),
        ("compiled", OUT / "hello_compiled.o", OUT / "hello_compiled"),
    ]
    for rep in range(args.reps):
        # Alternating, so whichever runs first does not always pay for a
        # cold cache or a machine that got busier.
        for name, obj, exe in (modes if rep % 2 == 0 else modes[::-1]):
            remove(obj, exe)
            touched[name].append(make(exe))

    print(f"load after {os.getloadavg()[0]:.1f}")
    report("clean, header-only", clean_plain)
    report("clean, library and hello", clean_compiled)
    plain = report("touched unit and link, header-only",
                   touched["header-only"])
    compiled = report("touched unit and link, compiled",
                      touched["compiled"])
    print(f"touched unit cpu difference {compiled[0] - plain[0]:+.2f}s "
          f"over {args.reps} interleaved repetitions")

    env = {**os.environ, "AFTERHOURS_TEST_FRAMES": "3"}
    outputs = [
        subprocess.run([str(OUT / name)], env=env, capture_output=True,
                       text=True)
        for name in ("hello_header_only", "hello_compiled")
    ]
    if outputs[0].returncode or outputs[0].stdout != outputs[1].stdout:
        print("the two hellos do not agree")
        return 1
    print(f"both ran: {outputs[0].stdout.strip().splitlines()[-1]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
