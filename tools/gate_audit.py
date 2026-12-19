#!/usr/bin/env python3
"""Break every gate on purpose, and say which row went red.

A gate that cannot fail is worse than no gate, because it costs the run
and it gets read as evidence. This tool reintroduces named defects from a
project table, runs the gate each defect should turn red, and checks that
the row the defect aimed at is the row that failed. The project supplies
only the table: its builds, its gates (the scenes live in those commands),
and its defects. See docs/gate_audit.md for the table shape.

    python3 tools/gate_audit.py scripts/gate_audit_table.py --list
    python3 tools/gate_audit.py scripts/gate_audit_table.py
    python3 tools/gate_audit.py scripts/gate_audit_table.py soak.cpu

Exit codes: 0 when every defect matched, 1 when a gate failed the audit,
2 when nothing failed but something could not be measured. A table or
usage error is also 2.
"""

from __future__ import annotations

import argparse
import importlib.util
import json
import os
import re
import subprocess
import sys
from dataclasses import asdict, dataclass, field
from pathlib import Path

# The soak watchdog kills a run that takes too long, and the gate then
# reports that the run never reached a verdict. That red proves nothing
# about the arm under test, so it can never count as a caught defect.
DEFAULT_INCONCLUSIVE_PATTERNS = [
    r"ended before it reached a verdict",
    r"nothing was measured",
    r"\bINCONCLUSIVE\b",
    r"watchdog[^\n]*(killed|tripped|timed out|timeout)",
]

BUILD_TIMEOUT = 1200


class TableError(Exception):
    pass


@dataclass
class Gate:
    name: str
    command: list[str]
    env: dict[str, str] = field(default_factory=dict)
    expect: str = ""
    inconclusive_patterns: list[str] = field(default_factory=list)
    inconclusive_rcs: list[int] = field(default_factory=lambda: [2])
    timeout: float = 1200


@dataclass
class Defect:
    name: str
    gate: str
    build: str | None = None
    patches: list[tuple[str, str, str]] = field(default_factory=list)
    env: dict[str, str] = field(default_factory=dict)
    expected_rc: int = 1
    expect: str = ""
    blind_spot: dict | None = None
    timeout: float | None = None

    def pattern(self, gate: Gate) -> str:
        return self.expect or gate.expect


@dataclass
class Table:
    root: Path
    builds: dict[str, list[str] | None]
    gates: dict[str, Gate]
    defects: dict[str, Defect]
    inconclusive_patterns: list[str]


@dataclass
class Result:
    defect: str
    gate: str
    status: str  # pass, fail, or inconclusive
    kind: str
    reason: str
    rc: int | None = None
    expected_rc: int = 1
    blind_spot: dict | None = None
    output: str = ""


def _is_command(value) -> bool:
    return (isinstance(value, (list, tuple)) and bool(value)
            and all(isinstance(part, str) and part for part in value))


def _is_env(value) -> bool:
    return (isinstance(value, dict)
            and all(isinstance(k, str) and isinstance(v, str)
                    for k, v in value.items()))


def load_table(path: str | Path) -> Table:
    """Load and validate a project table. The table is trusted project
    code, the same way the builds and gates it names are."""
    path = Path(path).resolve()
    if not path.is_file():
        raise TableError(f"no gate audit table at {path}")
    spec = importlib.util.spec_from_file_location("gate_audit_table", path)
    module = importlib.util.module_from_spec(spec)
    try:
        spec.loader.exec_module(module)
    except Exception as error:
        raise TableError(f"{path} did not load: {error}") from error

    errors = []
    root = (path.parent / getattr(module, "ROOT", ".")).resolve()
    if not root.is_dir():
        errors.append(f"ROOT {root} is not a directory")

    raw_builds = getattr(module, "BUILDS", {})
    raw_gates = getattr(module, "GATES", {})
    raw_defects = getattr(module, "DEFECTS", {})
    if not isinstance(raw_gates, dict) or not raw_gates:
        errors.append("GATES is empty; an audit of no gates proves nothing")
        raw_gates = {}
    if not isinstance(raw_defects, dict) or not raw_defects:
        errors.append("DEFECTS is empty; an audit of no defects proves nothing")
        raw_defects = {}
    if not isinstance(raw_builds, dict):
        errors.append("BUILDS must be a dict")
        raw_builds = {}

    builds = {}
    for name, command in raw_builds.items():
        if command is None:
            builds[name] = None
        elif _is_command(command):
            builds[name] = list(command)
        else:
            errors.append(f"build {name!r}: command must be a list of strings or None")

    patterns = getattr(module, "INCONCLUSIVE_PATTERNS",
                       DEFAULT_INCONCLUSIVE_PATTERNS)
    if not (isinstance(patterns, list)
            and all(isinstance(p, str) for p in patterns)):
        errors.append("INCONCLUSIVE_PATTERNS must be a list of regex strings")
        patterns = list(DEFAULT_INCONCLUSIVE_PATTERNS)

    gates = {}
    for name, raw in raw_gates.items():
        if _is_command(raw):
            raw = {"command": list(raw)}
        if not isinstance(raw, dict) or not _is_command(raw.get("command")):
            errors.append(f"gate {name!r}: needs a command list of strings")
            continue
        gate = Gate(name=name, command=list(raw["command"]))
        if _is_env(raw.get("env", {})):
            gate.env = dict(raw.get("env", {}))
        else:
            errors.append(f"gate {name!r}: env must map strings to strings")
        gate.expect = raw.get("expect", "")
        gate.inconclusive_patterns = list(raw.get("inconclusive_patterns", []))
        gate.inconclusive_rcs = list(raw.get("inconclusive_rcs", [2]))
        gate.timeout = raw.get("timeout", 1200)
        for pattern in [gate.expect, *gate.inconclusive_patterns]:
            try:
                re.compile(pattern)
            except (re.error, TypeError) as error:
                errors.append(f"gate {name!r}: bad regex {pattern!r}: {error}")
        if not isinstance(gate.timeout, (int, float)) or gate.timeout <= 0:
            errors.append(f"gate {name!r}: timeout must be positive")
        gates[name] = gate

    defects = {}
    for name, raw in raw_defects.items():
        if not isinstance(raw, dict):
            errors.append(f"defect {name!r}: must be a dict")
            continue
        gate_name = raw.get("gate", "")
        if gate_name not in gates:
            errors.append(f"defect {name!r}: unknown gate {gate_name!r}")
            continue
        defect = Defect(name=name, gate=gate_name, build=raw.get("build"),
                        expected_rc=raw.get("expected_rc", 1),
                        expect=raw.get("expect", ""),
                        blind_spot=raw.get("blind_spot"),
                        timeout=raw.get("timeout"))
        if defect.build is not None and defect.build not in builds:
            errors.append(f"defect {name!r}: unknown build {defect.build!r}")
        if _is_env(raw.get("env", {})):
            defect.env = dict(raw.get("env", {}))
        else:
            errors.append(f"defect {name!r}: env must map strings to strings")
        for patch in raw.get("patches", []):
            if not (isinstance(patch, (list, tuple)) and len(patch) == 3
                    and all(isinstance(part, str) for part in patch)):
                errors.append(f"defect {name!r}: each patch is (path, old, new) strings")
                continue
            where, old, new = patch
            if not old or old == new:
                errors.append(f"defect {name!r}: patch to {where} changes nothing")
            if not (root / where).resolve().is_relative_to(root):
                errors.append(f"defect {name!r}: patch path {where} escapes the project root")
            defect.patches.append((where, old, new))
        if not defect.patches and not defect.env:
            errors.append(f"defect {name!r}: has no patches and no env, so it introduces no defect")
        if defect.expected_rc not in (0, 1) or isinstance(defect.expected_rc, bool):
            errors.append(f"defect {name!r}: expected_rc may only be 0 or 1")
        elif defect.expected_rc == 0:
            spot = defect.blind_spot
            if not (isinstance(spot, dict)
                    and all(isinstance(spot.get(k), str) and spot.get(k)
                            for k in ("missed", "rationale", "covered_by"))):
                errors.append(
                    f"defect {name!r}: expected green needs blind_spot with "
                    "missed, rationale, and covered_by")
        elif not defect.pattern(gates[gate_name]):
            errors.append(
                f"defect {name!r}: needs expect, the regex for the gate row "
                "that must go red (or an expect on its gate). A red exit code "
                "alone does not say which row failed")
        try:
            re.compile(defect.expect)
        except (re.error, TypeError) as error:
            errors.append(f"defect {name!r}: bad expect regex: {error}")
        if defect.timeout is not None and (
                not isinstance(defect.timeout, (int, float)) or defect.timeout <= 0):
            errors.append(f"defect {name!r}: timeout must be positive")
        defects[name] = defect

    if errors:
        raise TableError("\n".join(errors))
    return Table(root=root, builds=builds, gates=gates, defects=defects,
                 inconclusive_patterns=list(patterns))


def classify(table: Table, defect: Defect, rc: int | None, output: str,
             timed_out: bool = False) -> tuple[str, str, str]:
    gate = table.gates[defect.gate]
    if timed_out:
        return ("inconclusive", "timeout",
                "the gate timed out, so it never reached a verdict")
    for pattern in [*table.inconclusive_patterns, *gate.inconclusive_patterns]:
        if re.search(pattern, output, re.IGNORECASE | re.MULTILINE):
            return ("inconclusive", "no-verdict",
                    f"the run matched {pattern!r}. A defect big enough to "
                    "stop the gate measuring proves nothing about the gate; "
                    "size the defect so the gate survives it")
    if rc in gate.inconclusive_rcs:
        return ("inconclusive", "infrastructure",
                f"the gate returned rc={rc}, its infrastructure code")
    if rc not in (0, 1):
        return ("inconclusive", "crash-or-kill",
                f"the gate returned rc={rc}, which is neither a pass nor a "
                "measured failure")
    if defect.expected_rc == 1 and rc == 0:
        return ("fail", "vacuous",
                f"{gate.name} stayed green with this defect planted. That "
                "gate cannot catch it, so its passes are not evidence")
    if defect.expected_rc == 1:
        pattern = defect.pattern(gate)
        if re.search(pattern, output, re.MULTILINE):
            return ("pass", "caught", f"the expected row went red ({pattern!r})")
        return ("fail", "wrong-row",
                f"{gate.name} went red, but no row matched {pattern!r}. "
                "Something else failed, and the arm under test may still "
                "be toothless")
    if rc == 0:
        return ("pass", "blind-spot",
                f"known blind spot, covered by {defect.blind_spot['covered_by']}")
    return ("fail", "blind-spot-changed",
            f"{gate.name} catches this now. Good news and a stale table: "
            "make it an ordinary defect with an expect row")


def _run(command, root: Path, env=None, timeout=1200):
    environ = dict(os.environ)
    environ.update(env or {})
    try:
        done = subprocess.run(command, cwd=root, env=environ,
                              capture_output=True, text=True,
                              errors="replace", timeout=timeout)
        return done.returncode, done.stdout + done.stderr, False
    except subprocess.TimeoutExpired as expired:
        out = expired.stdout or ""
        err = expired.stderr or ""
        if isinstance(out, bytes):
            out = out.decode(errors="replace")
        if isinstance(err, bytes):
            err = err.decode(errors="replace")
        return None, out + err, True
    except OSError as error:
        return None, f"{error}\n", False


class _AnchorError(Exception):
    pass


def _apply(table: Table, defect: Defect) -> dict[str, bytes]:
    saved = {}
    try:
        for where, old, new in defect.patches:
            path = table.root / where
            if where not in saved:
                if not path.is_file():
                    raise _AnchorError(f"{where} does not exist")
                saved[where] = path.read_bytes()
            text = path.read_text(encoding="utf-8")
            count = text.count(old)
            if count != 1:
                raise _AnchorError(
                    f"anchor appears {count} times in {where}: {old[:60]!r}. "
                    "The code this defect patches moved, so the gate's "
                    "subject changed underneath it")
            path.write_text(text.replace(old, new), encoding="utf-8")
    except BaseException:
        _restore(table, saved)
        raise
    return saved


def _restore(table: Table, saved: dict[str, bytes]) -> None:
    for where, content in saved.items():
        (table.root / where).write_bytes(content)


def run_audit(table: Table, names: list[str] | None = None,
              baseline: bool = True, log=print) -> list[Result]:
    chosen = list(names) if names else list(table.defects)
    unknown = [name for name in chosen if name not in table.defects]
    if unknown:
        raise TableError("unknown defects: " + ", ".join(unknown))
    if not names:
        used = {defect.gate for defect in table.defects.values()}
        unaudited = sorted(set(table.gates) - used)
        if unaudited:
            raise TableError(
                "gates with no defect, so nothing shows they can fail: "
                + ", ".join(unaudited))

    results = []
    baselines: dict[str, Result | None] = {}
    contaminated = ""
    for name in chosen:
        defect = table.defects[name]
        gate = table.gates[defect.gate]
        log(f"=== {name} -> {gate.name}")
        if contaminated:
            result = Result(name, gate.name, "inconclusive", "contaminated",
                            contaminated, expected_rc=defect.expected_rc)
            results.append(result)
            log(f"  INCONCLUSIVE {result.reason}")
            continue

        if baseline and gate.name not in baselines:
            baselines[gate.name] = _baseline(table, defect, gate)
        clean = baselines.get(gate.name)
        if clean is not None:
            result = Result(
                name, gate.name, "inconclusive", "baseline",
                f"{gate.name} did not pass on the clean tree "
                f"(rc={clean.rc}), so a red with the defect planted "
                "would prove nothing",
                rc=clean.rc, expected_rc=defect.expected_rc,
                output=clean.output)
            results.append(result)
            log(f"  INCONCLUSIVE {result.reason}")
            continue

        try:
            saved = _apply(table, defect)
        except _AnchorError as error:
            # One stale anchor must not skip the rest of the table.
            result = Result(name, gate.name, "fail", "stale-anchor",
                            str(error), expected_rc=defect.expected_rc)
            results.append(result)
            log(f"  FAIL {result.reason}")
            continue

        result = None
        try:
            build = table.builds.get(defect.build) if defect.build else None
            if build:
                rc, out, timed_out = _run(build, table.root,
                                          timeout=BUILD_TIMEOUT)
                if rc != 0:
                    result = Result(
                        name, gate.name, "inconclusive", "build-failed",
                        "the planted defect did not build, and a build "
                        "failure is not a gate failure",
                        rc=rc, expected_rc=defect.expected_rc, output=out[-4000:])
            if result is None:
                rc, out, timed_out = _run(
                    gate.command, table.root,
                    env={**gate.env, **defect.env},
                    timeout=defect.timeout or gate.timeout)
                status, kind, reason = classify(table, defect, rc, out, timed_out)
                result = Result(name, gate.name, status, kind, reason, rc=rc,
                                expected_rc=defect.expected_rc,
                                blind_spot=defect.blind_spot, output=out)
        finally:
            _restore(table, saved)
            build = table.builds.get(defect.build) if defect.build else None
            if build:
                # Rebuild on the way out, or the next clean run reads a
                # defective binary as a catastrophic regression.
                rc, out, _ = _run(build, table.root, timeout=BUILD_TIMEOUT)
                if rc != 0:
                    contaminated = (
                        "the clean rebuild after "
                        f"{name} failed (rc={rc}), so later runs may read a "
                        "defective binary")
                    if result is not None and result.status == "pass":
                        result.status = "inconclusive"
                        result.kind = "restore-build-failed"
                        result.reason = contaminated
                        result.output += out[-4000:]
        results.append(result)
        log(f"  {result.status.upper()} {result.kind}: {result.reason}")
    return results


def _baseline(table: Table, defect: Defect, gate: Gate) -> Result | None:
    build = table.builds.get(defect.build) if defect.build else None
    if build:
        rc, out, _ = _run(build, table.root, timeout=BUILD_TIMEOUT)
        if rc != 0:
            return Result(defect.name, gate.name, "inconclusive", "baseline",
                          "the clean tree did not build", rc=rc, output=out[-4000:])
    rc, out, timed_out = _run(gate.command, table.root, env=gate.env,
                              timeout=gate.timeout)
    markers = [*table.inconclusive_patterns, *gate.inconclusive_patterns]
    if rc == 0 and not timed_out and not any(
            re.search(p, out, re.IGNORECASE | re.MULTILINE) for p in markers):
        return None
    return Result(defect.name, gate.name, "inconclusive", "baseline",
                  "baseline gate run", rc=rc, output=out)


def exit_code(results: list[Result]) -> int:
    if any(result.status == "fail" for result in results):
        return 1
    if any(result.status == "inconclusive" for result in results) or not results:
        return 2
    return 0


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("table", help="the project gate audit table")
    parser.add_argument("defects", nargs="*", help="defects to run; default all")
    parser.add_argument("--list", action="store_true", help="list defects and exit")
    parser.add_argument("--gate", help="run only defects aimed at this gate")
    parser.add_argument("--no-baseline", action="store_true",
                        help="skip the clean-tree run of each gate. A red gate "
                             "then proves less, since it may already have been red")
    parser.add_argument("--out", help="directory for per-defect logs and results.json")
    args = parser.parse_args(argv)
    try:
        table = load_table(args.table)
        names = list(args.defects)
        if args.gate:
            if args.gate not in table.gates:
                raise TableError(f"unknown gate {args.gate!r}")
            names = [name for name, defect in table.defects.items()
                     if defect.gate == args.gate
                     and (not names or name in names)]
            if not names:
                raise TableError(f"no defects aim at {args.gate!r}")
        if args.list:
            for name in names or table.defects:
                defect = table.defects[name]
                suffix = " known-blind-spot" if defect.expected_rc == 0 else ""
                print(f"{name:28s} -> {defect.gate} rc={defect.expected_rc}{suffix}")
            return 0
        results = run_audit(table, names or None,
                            baseline=not args.no_baseline)
    except TableError as error:
        print(f"gate-audit: {error}", file=sys.stderr)
        return 2

    if args.out:
        out = Path(args.out)
        out.mkdir(parents=True, exist_ok=True)
        for result in results:
            (out / f"{result.defect}.log").write_text(result.output, encoding="utf-8")
        (out / "results.json").write_text(
            json.dumps([asdict(r) for r in results], indent=1), encoding="utf-8")
    failed = [r.defect for r in results if r.status == "fail"]
    inconclusive = [r.defect for r in results if r.status == "inconclusive"]
    if failed:
        print(f"gate-audit: FAIL, {len(failed)} of {len(results)}: "
              + ", ".join(failed))
    if inconclusive:
        print(f"gate-audit: INCONCLUSIVE, {len(inconclusive)} of "
              f"{len(results)}: " + ", ".join(inconclusive))
    if not failed and not inconclusive:
        print(f"gate-audit: PASS, {len(results)}/{len(results)} defects "
              "matched their expected outcomes")
    return exit_code(results)


if __name__ == "__main__":
    raise SystemExit(main())
