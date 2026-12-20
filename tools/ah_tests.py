#!/usr/bin/env python3
"""Shards, affected-test selection and the test runner.

tests/Makefile owns the test matrix. This reads ``make -n -B all`` and
tools/ah_compile.py's decision for each real compile, so backend and
profile are not copied into another list that can drift:

    python3 tools/ah_tests.py shards
    python3 tools/ah_tests.py deps --jobs 8
    python3 tools/ah_tests.py affected --base HEAD
    python3 tools/ah_tests.py run --shard none-ui-1 --build --jobs 8
    python3 tools/ah_tests.py run --base origin/main --build

A shard is a build and run group of one backend and configuration, split
when it would dominate the others. It is deliberately not a linked-together
test binary. The tests have 24 top-level type names in more than one file,
17 copies of TestEntry, five tests that double raylib's input functions,
backend variants of one source, crash tests and a Metal backend that
cannot be re-initialised. Renaming 472 mains would solve the first symbol
and none of the rest, and every global constructor would run before a fork
could isolate anything. Here every test is its own process, sokol tests
never overlap, and variants that share a local .cpp (and the fixed scratch
paths in it) never overlap either.

Affected selection is the per-object .d graph item 3 left behind, including
shared implementation objects. Missing, empty or unreadable depfiles fall
back to the whole suite. So do build files, runtime assets that no depfile
mentions, and code under src/, tests/ or vendor/ that no depfile mentions:
a new header is exactly the file a stale graph cannot place. ``deps``
bootstraps the graph with the preprocessor when somebody asks for it; it is
not run behind selection's back.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import json
import math
import os
import shlex
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass, field
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ah_compile  # noqa: E402
import ah_pch  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent

# Rough compile seconds by profile from the audit's stratified sample: a UI
# harness file is about 5.7s before a PCH, graphics about half that, and a
# plain or ECS file about 2s. Only the ratio matters, and only for splitting
# a group that would otherwise wait for everybody else.
PROFILE_WEIGHT = {"ui": 6, "graphics": 3, "ecs": 2, "plain": 2}
TARGET_SHARD_WEIGHT = 300

BUILD_FILES = {
    "tests/Makefile", "tools/ah_compile.py", "tools/ah_pch.py",
    "tools/ah_tests.py",
}
# Loaded at runtime, so no .d mentions them. The default font reaches most
# pixel tests and the shipped shader reaches more tests than a hand list
# would stay right about; both change rarely and run everything.
ASSET_PREFIXES = ("src/assets/", "resources/")
CODE_SUFFIXES = {".h", ".hpp", ".hxx", ".inl", ".cpp", ".cc", ".mm", ".c",
                 ".m"}
# A changed example that no test depfile mentions affects no test. Changed
# library, test or vendor code the graph cannot place is a new file or a
# stale graph, and the honest answer to both is everything.
CODE_PREFIXES = ("src/", "tests/", "vendor/")
ROOT_CODE = {"ah.h", "expected.hpp", "ui_test_harness.h"}

# The only objects `all` builds and no link consumes: the web-metal audit's
# two probes. A new unlinked object is refused below rather than silently
# left out of selection, until somebody says which test it belongs to.
EXTRA_OBJECTS = {
    "web_metal_symbols_test": ("web_probe_web.o", "web_probe_native.o"),
}


@dataclass
class Compile:
    output: Path
    source: Path
    command: list[str]
    flags: list[str]


@dataclass
class Test:
    name: str
    binary: Path
    source: Path
    objects: list[Path]
    backend: str
    profile: str
    special: bool
    group: str
    shard: str = ""
    data_paths: list[Path] = field(default_factory=list)
    local_sources: list[Path] = field(default_factory=list)

    @property
    def weight(self) -> int:
        return PROFILE_WEIGHT[self.profile]

    def keys(self) -> set[str]:
        keys = {f"source:{path}" for path in self.local_sources}
        if self.backend == "sokol":
            # Own process each, like everything else, and never two Metal
            # devices at once: the backend cannot be re-initialised in one
            # process and headless capture is the GPU's, not the CPU's.
            keys.add("sokol")
        return keys


@dataclass
class Suite:
    root: Path
    tests: dict[str, Test]
    compiles: dict[Path, Compile]
    make_args: list[str] = field(default_factory=list)
    graph: tuple[dict[Path, set[str]], list[Path]] | None = None

    def shards(self) -> dict[str, list[Test]]:
        out: dict[str, list[Test]] = {}
        for test in self.tests.values():
            out.setdefault(test.shard, []).append(test)
        return {name: sorted(out[name], key=lambda t: t.name)
                for name in sorted(out)}


def make_env() -> dict[str, str]:
    env = dict(os.environ)
    # This may be called from a recipe. A dry run has no business holding
    # the outer jobserver, and a selected build takes --jobs explicitly.
    for name in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL"):
        env.pop(name, None)
    return env


def absolute(root: Path, name: str) -> Path:
    path = Path(name)
    if not path.is_absolute():
        path = root / "tests" / path
    return Path(os.path.normpath(path))


def group_of(backend: str, profile: str, special: bool) -> str:
    if special:
        return "outliers"
    if backend == "sokol":
        return "sokol"
    return f"{backend}-{profile}"


def assign_shards(tests: dict[str, Test]) -> None:
    groups: dict[str, list[Test]] = {}
    for test in tests.values():
        groups.setdefault(test.group, []).append(test)
    for group, members in groups.items():
        members.sort(key=lambda t: t.name)
        weight = sum(t.weight for t in members)
        parts = max(1, math.ceil(weight / TARGET_SHARD_WEIGHT))
        for at, test in enumerate(members):
            # Round robin over sorted names, not contiguous chunks:
            # capture_*, e2e_* and text_* should not all land in one job.
            test.shard = group if parts == 1 else f"{group}-{at % parts + 1}"


def data_paths(root: Path, flags: list[str]) -> list[Path]:
    defines = ah_pch.defines_from(flags)
    paths = []
    for name in sorted(ah_compile.DATA_DEFINES & set(defines)):
        value = defines[name].strip('"')
        if value:
            paths.append(absolute(root, value))
    return paths


def parse_manifest(text: str, root: Path,
                   make_args: list[str] | None = None) -> Suite:
    compiles: dict[Path, Compile] = {}
    links: dict[str, tuple[Path, list[Path]]] = {}
    for line in text.splitlines():
        try:
            words = shlex.split(line.strip())
        except ValueError:
            continue
        if not words:
            continue
        if any(Path(w).name == "ah_compile.py" for w in words) \
                and "--" in words:
            command = words[words.index("--") + 1:]
            _compiler, arguments = ah_compile.split_command(command)
            parsed = ah_compile.parse(arguments)
            output = absolute(root, parsed["output"])
            compiles[output] = Compile(
                output, absolute(root, parsed["source"]), command,
                parsed["flags"])
        elif "-o" in words and "-c" not in words:
            objects = [absolute(root, w) for w in words if w.endswith(".o")]
            binary = absolute(root, words[words.index("-o") + 1])
            if objects and binary.suffix == "":
                if binary.name in links:
                    raise ValueError(f"{binary.name} links twice in make -n")
                links[binary.name] = (binary, objects)
    if not links:
        raise ValueError("make -n -B all produced no test links")

    linked = {obj for _binary, objects in links.values() for obj in objects}
    extra: dict[str, list[Path]] = {}
    by_name = {obj.name: obj for obj in compiles}
    for name, object_names in EXTRA_OBJECTS.items():
        if name in links:
            extra[name] = [by_name[n] for n in object_names if n in by_name]
    assigned = linked | {obj for objs in extra.values() for obj in objs}
    unassigned = sorted(str(obj) for obj in compiles if obj not in assigned)
    if unassigned:
        raise ValueError(
            "make builds objects no test owns, so affected selection "
            "would miss them; name their test in EXTRA_OBJECTS: "
            + ", ".join(unassigned))
    missing = sorted(str(obj) for obj in assigned if obj not in compiles)
    if missing:
        raise ValueError("linked objects with no compile: "
                         + ", ".join(missing))

    tests: dict[str, Test] = {}
    for name, (binary, objects) in links.items():
        main = [obj for obj in objects if obj.stem == name]
        if len(main) != 1:
            raise ValueError(f"{name} has {len(main)} main objects")
        compile = compiles[main[0]]
        decision = ah_compile.decide(compile.source, compile.flags)
        profile = decision["wanted"] or "plain"
        backend = decision["backend"]
        local = [Path(p) for p in decision["files"]
                 if Path(p).suffix in (".cpp", ".cc", ".mm")]
        tests[name] = Test(
            name=name, binary=binary, source=compile.source,
            objects=objects + extra.get(name, []), backend=backend,
            profile=profile, special=bool(decision["special"]),
            group=group_of(backend, profile, bool(decision["special"])),
            data_paths=data_paths(root, compile.flags), local_sources=local)
    assign_shards(tests)
    return Suite(root, tests, compiles, make_args or [])


def load_suite(root: Path = ROOT, make_args: list[str] | None = None) -> Suite:
    make_args = make_args or []
    done = subprocess.run(
        ["make", "-C", str(root / "tests"), "-n", "-B", "all", *make_args],
        capture_output=True, text=True, env=make_env())
    if done.returncode != 0:
        raise ValueError("make -n -B all failed:\n"
                         + (done.stderr or done.stdout)[-2000:])
    return parse_manifest(done.stdout, root, make_args)


def repo_relative(root: Path, name: str) -> str | None:
    # Most of a depfile is the SDK. 484 of them is about 600,000 paths, so
    # an absolute path outside the root leaves before Path sees it.
    if name.startswith("/") and not name.startswith(str(root) + "/"):
        return None
    path = Path(name)
    if not path.is_absolute():
        # Depfiles spell the source as the makefile saw it, from tests/.
        # Changed paths arrive repo-relative and are normalised by the
        # caller before they get here.
        path = root / "tests" / path
    text = os.path.normpath(str(path))
    include_root = str(root / "output" / ".afh-include" / "afterhours")
    if text == include_root or text.startswith(include_root + os.sep):
        text = str(root) + text[len(include_root):]
    try:
        return Path(text).relative_to(root).as_posix()
    except ValueError:
        return None


def object_deps(suite: Suite) -> tuple[dict[Path, set[str]], list[Path]]:
    if suite.graph is not None:
        return suite.graph
    deps: dict[Path, set[str]] = {}
    missing = []
    for output in suite.compiles:
        names = ah_pch.depfile_dependencies(Path(str(output) + ".d"))
        if not names:
            missing.append(output)
            continue
        found = {rel for name in names
                 if (rel := repo_relative(suite.root, str(name)))}
        if not found:
            missing.append(output)
        else:
            deps[output] = found
    suite.graph = (deps, missing)
    return suite.graph


def normalise_changed(root: Path, names: list[str]) -> list[str]:
    out = []
    for name in names:
        path = Path(name)
        if path.is_absolute():
            rel = repo_relative(root, name)
            if rel is None:
                raise ValueError(f"changed path is outside the repo: {name}")
            out.append(rel)
        else:
            out.append(Path(os.path.normpath(name)).as_posix())
    return sorted(set(out))


def changed_from_git(root: Path, base: str) -> list[str]:
    def git(*args: str) -> list[str]:
        done = subprocess.run(["git", "-C", str(root), *args],
                              capture_output=True, text=True)
        if done.returncode != 0:
            raise ValueError(f"git {' '.join(args)} failed: "
                             + done.stderr.strip())
        return [line for line in done.stdout.splitlines() if line]

    merge_base = git("merge-base", base, "HEAD")
    if not merge_base:
        raise ValueError(f"no merge base with {base}")
    # The merge base against the working tree: committed on this branch,
    # staged and unstaged. --no-renames lists both ends, because the graph
    # knows the old name. Untracked files are the new header case.
    changed = git("diff", "--name-only", "--no-renames", merge_base[0])
    changed += git("ls-files", "--others", "--exclude-standard")
    return sorted(set(changed))


def data_hit(test: Test, root: Path, changed: str) -> bool:
    path = root / changed
    for data in test.data_paths:
        if path == data or data in path.parents:
            return True
    return False


@dataclass
class Selection:
    tests: list[Test]
    changed: list[str]
    fallback: str | None = None
    reasons: dict[str, list[str]] = field(default_factory=dict)


def affected(suite: Suite, changed: list[str]) -> Selection:
    everything = [suite.tests[name] for name in sorted(suite.tests)]
    deps, missing = object_deps(suite)
    if missing:
        return Selection(
            everything, changed,
            fallback=f"{len(missing)} of {len(suite.compiles)} depfiles "
                     f"missing or empty (first: {missing[0]}.d); "
                     "run `make -C tests test-deps` or build once")
    for name in changed:
        if name in BUILD_FILES:
            return Selection(everything, changed,
                             fallback=f"{name} changes every compile")
        if name.startswith(ASSET_PREFIXES) and Path(name).suffix != ".md":
            return Selection(everything, changed,
                             fallback=f"{name} is loaded at runtime, "
                                      "so no depfile mentions it")
    known = set().union(*deps.values()) if deps else set()
    for name in changed:
        code = name in ROOT_CODE or (
            name.startswith(CODE_PREFIXES)
            and Path(name).suffix in CODE_SUFFIXES)
        # Fixture data is placed by the define that named it, below.
        if code and name not in known and not any(
                data_hit(test, suite.root, name)
                for test in suite.tests.values()):
            return Selection(
                everything, changed,
                fallback=f"{name} is code no depfile mentions "
                         "(a new file, or a stale graph)")
    reasons: dict[str, list[str]] = {}
    changed_set = set(changed)
    for test in suite.tests.values():
        hits = set()
        for obj in test.objects:
            hits |= deps[obj] & changed_set
        hits |= {name for name in changed
                 if data_hit(test, suite.root, name)}
        if hits:
            reasons[test.name] = sorted(hits)
    return Selection([suite.tests[name] for name in sorted(reasons)],
                      changed, reasons=reasons)


def dep_command(compile: Compile, depfile: Path) -> list[str]:
    command = []
    words = compile.command
    i = 0
    while i < len(words):
        word = words[i]
        if word in ("-o", "-MF", "-MT"):
            i += 2
        elif word in ("-c", "-MD", "-MMD"):
            i += 1
        else:
            command.append(word)
            i += 1
    if "-MP" not in command:
        command.append("-MP")
    return command + ["-M", "-MT", str(compile.output),
                      "-MF", str(depfile)]


def build_deps(suite: Suite, jobs: int, force: bool) -> int:
    work = [c for c in suite.compiles.values()
            if force or not ah_pch.depfile_dependencies(
                Path(str(c.output) + ".d"))]

    def one(compile: Compile) -> tuple[Compile, subprocess.CompletedProcess]:
        depfile = Path(str(compile.output) + ".d")
        depfile.parent.mkdir(parents=True, exist_ok=True)
        temporary = depfile.with_name(
            f"{depfile.name}.tmp.{os.getpid()}.{compile.output.stem}")
        done = subprocess.run(dep_command(compile, temporary),
                              cwd=suite.root / "tests",
                              capture_output=True, text=True)
        if done.returncode == 0 and temporary.is_file():
            os.replace(temporary, depfile)
        else:
            temporary.unlink(missing_ok=True)
        return compile, done

    failures = 0
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        for compile, done in pool.map(one, work):
            if done.returncode != 0:
                failures += 1
                print(f"deps: {compile.source}: "
                      + (done.stderr or done.stdout)[-1000:],
                      file=sys.stderr)
    print(f"depfiles: {len(work) - failures} written, "
          f"{len(suite.compiles) - len(work)} already there, "
          f"{failures} failed")
    return 1 if failures else 0


def build(suite: Suite, tests: list[Test], jobs: int) -> int:
    if not tests:
        print("nothing to build")
        return 0
    return subprocess.run(
        ["make", "-C", str(suite.root / "tests"), f"-j{jobs}",
         *[str(t.binary) for t in tests], *suite.make_args],
        env=make_env()).returncode


@dataclass
class Result:
    test: Test
    code: int
    seconds: float
    output: str


def run_one(suite: Suite, test: Test, timeout: float) -> Result:
    scratch = tempfile.mkdtemp(prefix=f"afterhours-{test.name}-")
    env = dict(os.environ)
    # filesystem::temp_directory_path() follows TMPDIR, so fixed names in
    # a temp directory stop being shared names. Absolute /tmp spellings
    # are why variants of one source still never overlap.
    env["TMPDIR"] = scratch
    started = time.monotonic()
    try:
        process = subprocess.Popen(
            [str(test.binary)], cwd=suite.root / "tests", env=env,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
            errors="replace", start_new_session=True)
        try:
            output, _ = process.communicate(timeout=timeout)
            code = process.returncode
        except subprocess.TimeoutExpired:
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            output, _ = process.communicate()
            output += f"\nTIMED OUT after {timeout:g}s\n"
            code = 124
    except OSError as error:
        output, code = f"{error}\n", 127
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    return Result(test, code, time.monotonic() - started, output)


def run_tests(suite: Suite, tests: list[Test], jobs: int, timeout: float,
              quiet: bool = False) -> int:
    missing = [t.name for t in tests if not os.access(t.binary, os.X_OK)]
    if missing:
        print("not built (use --build): " + ", ".join(missing),
              file=sys.stderr)
        return 2
    # Expensive and serial work first, so the sokol key starts at once
    # rather than at the end with three workers idle.
    pending = sorted(tests, key=lambda t: (-t.weight, t.name))
    running: dict[concurrent.futures.Future, Test] = {}
    held: set[str] = set()
    results: list[Result] = []
    started = time.monotonic()
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        while pending or running:
            for test in list(pending):
                if len(running) >= jobs:
                    break
                if test.keys() & held:
                    continue
                pending.remove(test)
                held |= test.keys()
                running[pool.submit(run_one, suite, test, timeout)] = test
            if not running:
                raise RuntimeError("test constraints deadlocked")
            done, _ = concurrent.futures.wait(
                running, return_when=concurrent.futures.FIRST_COMPLETED)
            for future in done:
                test = running.pop(future)
                held -= test.keys()
                result = future.result()
                results.append(result)
                if result.code != 0:
                    print(f"FAIL {test.name} ({result.seconds:.2f}s, "
                          f"exit {result.code})")
                    print(result.output, end="" if
                          result.output.endswith("\n") else "\n")
                elif not quiet:
                    print(f"ok {test.name} ({result.seconds:.2f}s)")
    failures = [r for r in results if r.code != 0]
    print(f"{len(results) - len(failures)}/{len(results)} passed in "
          f"{time.monotonic() - started:.2f}s "
          f"({sum(r.seconds for r in results):.2f}s of test processes, "
          f"{jobs} jobs)")
    if failures:
        print("failed: " + ", ".join(sorted(r.test.name for r in failures)))
        return 1
    return 0


def select(suite: Suite, args: argparse.Namespace) -> tuple[list[Test],
                                                             Selection | None]:
    chosen = [name for name, given in (
        ("affected", getattr(args, "changed", None)
         or getattr(args, "base", None)),
        ("--shard", getattr(args, "shard", None)),
        ("tests", getattr(args, "tests", None))) if given]
    if len(chosen) > 1:
        raise ValueError("one selection, not " + " and ".join(chosen))
    if getattr(args, "changed", None) or getattr(args, "base", None):
        changed = normalise_changed(suite.root, args.changed) \
            if args.changed else changed_from_git(suite.root, args.base)
        selection = affected(suite, changed)
        tests = selection.tests
    elif getattr(args, "shard", None):
        selection = None
        shards = suite.shards()
        tests = []
        for name in args.shard:
            if name not in shards:
                raise ValueError(f"no shard {name!r}; shards are: "
                                 + ", ".join(shards))
            tests += shards[name]
    elif getattr(args, "tests", None):
        selection = None
        tests = []
        for name in args.tests:
            if name not in suite.tests:
                raise ValueError(f"no test {name!r}")
            tests.append(suite.tests[name])
    else:
        selection = None
        tests = [suite.tests[name] for name in sorted(suite.tests)]
    seen: dict[str, Test] = {}
    for test in tests:
        seen[test.name] = test
    return [seen[name] for name in sorted(seen)], selection


def test_json(test: Test) -> dict:
    return {"name": test.name, "shard": test.shard, "group": test.group,
            "backend": test.backend, "profile": test.profile,
            "special": test.special, "weight": test.weight,
            "source": str(test.source), "binary": str(test.binary),
            "objects": [str(o) for o in test.objects]}


def add_selection(parser: argparse.ArgumentParser,
                  positional: bool = True) -> None:
    parser.add_argument("--shard", action="append", default=[],
                        metavar="NAME")
    parser.add_argument("--base", metavar="REF",
                        help="tests affected since REF's merge base, "
                             "working tree included")
    parser.add_argument("--changed", action="append", default=[],
                        metavar="PATH", help="one changed path; repeat")
    if positional:
        parser.add_argument("tests", nargs="*", metavar="TEST")


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=ROOT)
    parser.add_argument("--make-arg", action="append", default=[],
                        metavar="VAR=VALUE",
                        help="passed to tests/Makefile; repeat")
    commands = parser.add_subparsers(dest="command", required=True)

    shards_parser = commands.add_parser("shards")
    shards_parser.add_argument("--json", action="store_true")

    list_parser = commands.add_parser("list")
    list_parser.add_argument("--json", action="store_true")
    add_selection(list_parser)

    affected_parser = commands.add_parser("affected")
    affected_parser.add_argument("--json", action="store_true")
    affected_parser.add_argument("--base", metavar="REF")
    affected_parser.add_argument("--changed", action="append", default=[],
                                 metavar="PATH")

    deps_parser = commands.add_parser("deps")
    deps_parser.add_argument("--jobs", type=int, default=4)
    deps_parser.add_argument("--force", action="store_true",
                             help="refresh depfiles that already exist")

    for name in ("build", "run"):
        sub = commands.add_parser(name)
        sub.add_argument("--jobs", type=int, default=4)
        if name == "run":
            sub.add_argument("--build", action="store_true")
            sub.add_argument("--timeout", type=float, default=300)
            sub.add_argument("--quiet", action="store_true")
        add_selection(sub)

    args = parser.parse_args(argv)
    if getattr(args, "jobs", 1) < 1:
        parser.error("--jobs is at least 1")
    try:
        suite = load_suite(args.root.resolve(), args.make_arg)
        if args.command == "shards":
            shards = suite.shards()
            if args.json:
                print(json.dumps(
                    [{"name": name,
                      "group": members[0].group,
                      "weight": sum(t.weight for t in members),
                      "tests": [t.name for t in members]}
                     for name, members in shards.items()], indent=2))
            else:
                for name, members in shards.items():
                    print(f"{name:20} {len(members):4} tests  "
                          f"weight {sum(t.weight for t in members)}")
                print(f"{'total':20} {len(suite.tests):4} tests  "
                      f"{len(shards)} shards")
            return 0
        if args.command == "deps":
            return build_deps(suite, args.jobs, args.force)
        if args.command == "affected":
            if not args.changed and not args.base:
                args.base = "HEAD"
            tests, selection = select(suite, args)
            if args.json:
                print(json.dumps(
                    {"changed": selection.changed,
                     "fallback": selection.fallback,
                     "tests": [t.name for t in tests],
                     "reasons": selection.reasons}, indent=2))
            else:
                if selection.fallback:
                    print(f"all tests: {selection.fallback}",
                          file=sys.stderr)
                for test in tests:
                    print(test.name)
                print(f"{len(tests)} of {len(suite.tests)} tests for "
                      f"{len(selection.changed)} changed paths",
                      file=sys.stderr)
            return 0
        tests, selection = select(suite, args)
        if selection is not None and selection.fallback:
            print(f"all tests: {selection.fallback}", file=sys.stderr)
        if args.command == "list":
            if args.json:
                print(json.dumps([test_json(t) for t in tests], indent=2))
            else:
                for test in tests:
                    print(test.name)
            return 0
        if args.command == "build" or getattr(args, "build", False):
            code = build(suite, tests, args.jobs)
            if code != 0 or args.command == "build":
                return code
        return run_tests(suite, tests, args.jobs, args.timeout, args.quiet)
    except ValueError as error:
        print(f"ah_tests.py: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
