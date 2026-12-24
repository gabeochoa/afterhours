#!/usr/bin/env python3
"""Shipped multi-process parallel runner for afterhours E2E scripts.

Every networked consumer used to hand-roll this file: spawn N game
processes, allocate free ports, barrier on log lines, harvest failure
tails (Pumpkin Beachball item M / Pharmasea G-M4; Cartographer's
script-header ask). This runner is that file, once.

    python3 tools/e2e_parallel_runner.py --binary ./game --jobs 4 \
        --script-dir e2e_scripts
    python3 tools/e2e_parallel_runner.py --binary ./game a.e2e b.e2e
    python3 tools/e2e_parallel_runner.py \
        --command 'python3 fixture.py {script} {port} {tmp}' test.e2e

Without --command the target is invoked the way the E2E harness
expects: `<binary> --test-script <script> <flags...>`.

Per-script headers (leading `#` comment block; see
src/plugins/e2e_testing/script_headers.h for the canonical spec):

    # timeout: 30            wall seconds (default: --timeout)
    # flags: --headless      extra target argv, shell-split
    # requires: gpu, file:x, env:VAR, cmd:ffmpeg
                             unmet -> SKIP (not fail); bare words are
                             capabilities granted with --provides
    # batch: name            same batch = sequential, in file order;
                             different batches run in parallel
    # spawn: server <cmd>    helper started before the target
    # wait_for_log: server:READY
                             target starts once the helper prints it

Each job gets a free TCP port ($E2E_PORT, {port}) and a private temp
dir ($E2E_TMPDIR / $TMPDIR, {tmp}); spawned helpers share both, so a
server can bind the port and the client can connect to it. Output is
captured per process; failures print a unified tail (--tail lines).
Exit code is 0 only when nothing failed or timed out (skips pass).

--results-json and --results-junit carry a discovery manifest (schema
version 1, the same one src/plugins/e2e_testing/test_results.h writes),
written before anything runs and rewritten at the end, so a runner that
dies mid-suite leaves a file that says what it owed. --check-results PATH
checks a file against its own manifest and exits 1 when it can't be taken
as a complete run.

Deferred on purpose: screenshot baseline diffing
(expect_screenshot / --update-baselines) and networked-multiplayer
orchestration beyond spawn/port/log-wait.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import json
import os
import re
import shlex
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass, field
from pathlib import Path


# ---------------------------------------------------------------- headers

@dataclass
class Headers:
    timeout: float | None = None
    flags: list[str] = field(default_factory=list)
    requires: list[str] = field(default_factory=list)
    batch: str = ""
    spawns: list[tuple[str, str]] = field(default_factory=list)  # (label, raw)
    wait_for_logs: list[tuple[str, str]] = field(default_factory=list)
    errors: list[str] = field(default_factory=list)


def parse_headers(text: str) -> Headers:
    """Mirror of testing::parse_script_headers_text (script_headers.h)."""
    headers = Headers()
    for line_number, raw in enumerate(text.splitlines(), 1):
        stripped = raw.strip()
        if not stripped:
            continue
        if not stripped.startswith("#"):
            break
        body = stripped[1:].strip()
        if ":" not in body:
            continue
        key, _, value = body.partition(":")
        key, value = key.strip(), value.strip()
        where = f"line {line_number}: # {key}:"
        try:
            if key == "timeout":
                seconds = value[:-1] if value.lower().endswith("s") else value
                timeout = float(seconds)
                if timeout <= 0:
                    raise ValueError
                headers.timeout = timeout
            elif key == "flags":
                headers.flags += shlex.split(value)
            elif key == "requires":
                headers.requires += [t for t in re.split(r"[,\s]+", value) if t]
            elif key == "batch":
                headers.batch = value
            elif key == "spawn":
                words = shlex.split(value)
                if len(words) < 2:
                    headers.errors.append(
                        f"{where} expected '<label> <command...>'")
                else:
                    headers.spawns.append((words[0], value))
            elif key == "wait_for_log":
                label, needle = "", value
                head, sep, rest = value.partition(":")
                if sep and head and " " not in head and "\t" not in head:
                    label, needle = head, rest.strip()
                if not needle:
                    headers.errors.append(f"{where} expected a log needle")
                else:
                    headers.wait_for_logs.append((label, needle))
            # Unknown headers are ignored by design.
        except ValueError:
            if key == "timeout":
                headers.errors.append(
                    f"{where} expected seconds > 0, got '{value}'")
            else:
                headers.errors.append(f"{where} unparsable value '{value}'")
        except Exception as exc:  # shlex raises ValueError on bad quotes
            headers.errors.append(f"{where} {exc}")
    return headers


# ---------------------------------------------------------------- jobs

@dataclass
class Job:
    index: int
    script: Path
    headers: Headers
    test_id: str = ""

    @property
    def name(self) -> str:
        return self.script.stem

    @property
    def batch(self) -> str:
        return self.headers.batch or self.name


@dataclass
class Result:
    job: Job
    status: str  # PASS FAIL TIMEOUT SKIP ERROR
    duration: float = 0.0
    exit_code: int | None = None
    reason: str = ""
    tail: list[str] = field(default_factory=list)
    tmpdir: str = ""


def free_port() -> int:
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def unmet_requires(headers: Headers, provides: set[str]) -> list[str]:
    missing = []
    for req in headers.requires:
        kind, sep, arg = req.partition(":")
        if sep and kind == "file":
            ok = Path(arg).exists()
        elif sep and kind == "env":
            ok = bool(os.environ.get(arg))
        elif sep and kind == "cmd":
            ok = shutil.which(arg) is not None
        elif sep and kind == "os":
            ok = sys.platform.startswith(arg)
        else:
            ok = req in provides
        if not ok:
            missing.append(req)
    return missing


def expand(template: str, values: dict[str, str]) -> str:
    # str.format would choke on braces in game args; only our known
    # placeholders expand, everything else passes through untouched.
    out = template
    for key, value in values.items():
        out = out.replace("{" + key + "}", value)
    return out


def read_tail(path: Path, lines: int) -> list[str]:
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return []
    return text.splitlines()[-lines:] if lines > 0 else text.splitlines()


def stop_process(proc: subprocess.Popen) -> None:
    if proc.poll() is not None:
        return
    try:
        os.killpg(proc.pid, signal.SIGTERM)
    except (ProcessLookupError, PermissionError):
        proc.terminate()
    try:
        proc.wait(timeout=3)
    except subprocess.TimeoutExpired:
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except (ProcessLookupError, PermissionError):
            proc.kill()
        proc.wait(timeout=3)


class Runner:
    def __init__(self, args: argparse.Namespace):
        self.args = args
        self.provides = {p for p in args.provides.split(",") if p}

    def build_values(self, job: Job, port: int, tmpdir: Path) -> dict[str, str]:
        return {
            "binary": self.args.binary or "",
            "script": str(job.script),
            "port": str(port),
            "tmp": str(tmpdir),
            "index": str(job.index),
            "stem": job.name,
        }

    def main_argv(self, job: Job, values: dict[str, str]) -> list[str]:
        if self.args.command:
            return shlex.split(expand(self.args.command, values))
        argv = [self.args.binary, "--test-script", str(job.script)]
        argv += [expand(a, values) for a in self.args.extra_arg]
        argv += job.headers.flags
        return argv

    def run_job(self, job: Job) -> Result:
        started = time.monotonic()
        result = Result(job=job, status="PASS")
        headers = job.headers
        if headers.errors:
            result.status = "ERROR"
            result.reason = "; ".join(headers.errors)
            result.duration = time.monotonic() - started
            return result
        missing = unmet_requires(headers, self.provides)
        if missing:
            result.status = "SKIP"
            result.reason = "missing requires: " + ", ".join(missing)
            result.duration = time.monotonic() - started
            return result

        timeout = headers.timeout or self.args.timeout
        tmp_root = Path(self.args.tmp_root) if self.args.tmp_root else \
            Path(tempfile.gettempdir())
        tmpdir = tmp_root / f"e2e-{job.index:03d}-{job.name}"
        tmpdir.mkdir(parents=True, exist_ok=True)
        result.tmpdir = str(tmpdir)
        port = free_port()
        values = self.build_values(job, port, tmpdir)

        env = dict(os.environ)
        env.update({
            "E2E_PORT": str(port),
            "E2E_TMPDIR": str(tmpdir),
            "TMPDIR": str(tmpdir),
            "E2E_SCRIPT": str(job.script),
            "E2E_INDEX": str(job.index),
        })

        spawns: list[tuple[str, subprocess.Popen, Path]] = []
        main_log = tmpdir / "main.log"
        try:
            for label, raw in headers.spawns:
                # Drop the label word, expand placeholders, re-split.
                command_text = raw.strip()
                command_text = command_text[len(label):].strip() \
                    if command_text.startswith(label) else command_text
                argv = shlex.split(expand(command_text, values))
                log_path = tmpdir / f"spawn-{label}.log"
                handle = log_path.open("w", encoding="utf-8")
                proc = subprocess.Popen(
                    argv, stdout=handle, stderr=subprocess.STDOUT,
                    env=env, start_new_session=True)
                spawns.append((label, proc, log_path))

            for label, needle in headers.wait_for_logs:
                target = next(
                    ((p, lp) for lab, p, lp in spawns
                     if not label or lab == label),
                    None)
                if target is None:
                    result.status = "FAIL"
                    result.reason = \
                        f"wait_for_log names unknown spawn '{label}'"
                    break
                proc, log_path = target
                deadline = started + timeout
                while needle not in log_path.read_text(
                        encoding="utf-8", errors="replace"):
                    if proc.poll() is not None:
                        result.status = "FAIL"
                        result.reason = (
                            f"spawn '{label or proc.pid}' exited "
                            f"{proc.returncode} before printing '{needle}'")
                        break
                    if time.monotonic() > deadline:
                        result.status = "FAIL"
                        result.reason = \
                            f"timed out waiting for '{needle}' in spawn log"
                        break
                    time.sleep(0.02)
                if result.status == "FAIL":
                    break

            if result.status != "FAIL":
                with main_log.open("w", encoding="utf-8") as handle:
                    proc = subprocess.Popen(
                        self.main_argv(job, values), stdout=handle,
                        stderr=subprocess.STDOUT, env=env,
                        start_new_session=True)
                    try:
                        result.exit_code = proc.wait(timeout=timeout)
                        if result.exit_code != 0:
                            result.status = "FAIL"
                            result.reason = f"exit {result.exit_code}"
                    except subprocess.TimeoutExpired:
                        stop_process(proc)
                        result.status = "TIMEOUT"
                        result.reason = f"exceeded {timeout:g}s"
        except (OSError, ValueError) as exc:
            result.status = "ERROR"
            result.reason = str(exc)
        finally:
            for _, proc, _ in spawns:
                stop_process(proc)

        result.duration = time.monotonic() - started
        if result.status in ("FAIL", "TIMEOUT", "ERROR"):
            tails: list[str] = []
            for label, _, log_path in spawns:
                tails += [f"--- spawn {label} ({log_path.name}) ---"]
                tails += read_tail(log_path, self.args.tail)
            if spawns:
                tails.append("--- main ---")
            tails += read_tail(main_log, self.args.tail)
            result.tail = tails
        elif not self.args.keep_tmp:
            shutil.rmtree(tmpdir, ignore_errors=True)
            result.tmpdir = ""
        return result

    def run(self, jobs: list[Job]) -> list[Result]:
        batches: dict[str, list[Job]] = {}
        for job in jobs:
            batches.setdefault(job.batch, []).append(job)

        def run_batch(batch_jobs: list[Job]) -> list[Result]:
            return [self.run_job(job) for job in batch_jobs]

        results: list[Result] = []
        with concurrent.futures.ThreadPoolExecutor(
                max_workers=max(1, self.args.jobs)) as pool:
            futures = [pool.submit(run_batch, group)
                       for group in batches.values()]
            for future in futures:
                results += future.result()
        results.sort(key=lambda r: r.job.index)
        return results


# ---------------------------------------------------------------- report

def print_summary(results: list[Result]) -> None:
    counts = {"PASS": 0, "FAIL": 0, "TIMEOUT": 0, "SKIP": 0, "ERROR": 0}
    for result in results:
        counts[result.status] = counts.get(result.status, 0) + 1
        line = f"{result.status:<7} {result.job.name} ({result.duration:.2f}s)"
        if result.reason:
            line += f"  {result.reason}"
        print(line)
        if result.tail:
            for tail_line in result.tail:
                print(f"    {tail_line}")
            if result.tmpdir:
                print(f"    (kept: {result.tmpdir})")
    failed = counts.get("FAIL", 0) + counts.get("TIMEOUT", 0) + \
        counts.get("ERROR", 0)
    print("---")
    print(f"run={len(results)} passed={counts.get('PASS', 0)} "
          f"failed={counts.get('FAIL', 0)} timeout={counts.get('TIMEOUT', 0)} "
          f"skipped={counts.get('SKIP', 0)} errors={counts.get('ERROR', 0)}")
    print("RESULT:", "FAIL" if failed else "PASS")


MANIFEST_VERSION = 1
STATUS_NAMES = {"PASS": "pass", "FAIL": "fail", "TIMEOUT": "timeout",
                "SKIP": "skip", "ERROR": "error", "NOT_RUN": "not_run"}


def assign_test_ids(jobs: list[Job]) -> None:
    """e2e:<stem>, with #2 for a stem another directory already took."""
    taken: set[str] = set()
    for job in jobs:
        base = f"e2e:{job.name}"
        test_id, suffix = base, 2
        while test_id in taken:
            test_id = f"{base}#{suffix}"
            suffix += 1
        taken.add(test_id)
        job.test_id = test_id


def mode_mismatch(requested: str, actual: str) -> bool:
    known = lambda m: bool(m) and m != "unknown"  # noqa: E731
    return known(requested) and known(actual) and requested != actual


def results_payload(results: list[Result], requested_mode: str = "unknown",
                    actual_mode: str = "unknown", finished: bool = True,
                    run_errors: list[str] | None = None) -> dict:
    run_errors = run_errors or []
    red = any(r.status in ("FAIL", "TIMEOUT", "ERROR") for r in results)
    not_run = sum(1 for r in results if r.status == "NOT_RUN")
    complete = finished and not_run == 0
    return {
        "manifest": {
            "version": MANIFEST_VERSION,
            "requested_mode": requested_mode,
            "actual_mode": actual_mode,
            # This runner doesn't implement the in-process fail_ convention:
            # a nonzero exit is a failure here, so expected_to_pass says so
            # rather than copying a promise nothing keeps.
            "tests": [{
                "id": r.job.test_id,
                "kind": "e2e",
                "name": r.job.name,
                "path": str(r.job.script),
                "expected_to_pass": True,
                "skip_reason": r.reason if r.status == "SKIP" else "",
            } for r in results],
        },
        "scripts": [{
            "name": r.job.name,
            "path": str(r.job.script),
            # Only a pass. A skip used to read as passed here, which made
            # "how many passed" depend on which key you believed.
            "passed": r.status == "PASS",
            "expected_to_pass": True,
            "errors": 0 if r.status in ("PASS", "SKIP", "NOT_RUN") else 1,
            "timed_out": r.status == "TIMEOUT",
            "id": r.job.test_id,
            "kind": "e2e",
            "status": STATUS_NAMES[r.status],
            "message": "" if r.status in ("PASS", "SKIP") else
                       (r.reason or ("did not run" if r.status == "NOT_RUN"
                                     else r.status.lower())),
            "skip_reason": r.reason if r.status == "SKIP" else "",
            "duration_seconds": None if r.status in ("SKIP", "NOT_RUN")
                                else round(r.duration, 6),
            "exit_code": r.exit_code,
            "reason": r.reason,
        } for r in results],
        "run": len(results),
        "passed": sum(1 for r in results if r.status == "PASS"),
        "failed": sum(1 for r in results
                      if r.status in ("FAIL", "TIMEOUT", "ERROR")),
        "skipped": sum(1 for r in results if r.status == "SKIP"),
        "not_run": not_run,
        "run_errors": run_errors,
        "success": bool(complete and results and not run_errors and not red
                        and not mode_mismatch(requested_mode, actual_mode)),
        "complete": complete,
    }


def write_atomically(path: str, text: str) -> None:
    tmp = Path(path + ".tmp")
    tmp.write_text(text, encoding="utf-8")
    tmp.replace(path)


def xml_escape(text: str) -> str:
    out = []
    for ch in text:
        cp = ord(ch)
        if not (cp in (0x9, 0xA, 0xD) or 0x20 <= cp <= 0xD7FF
                or 0xE000 <= cp <= 0xFFFD or 0x10000 <= cp <= 0x10FFFF):
            ch = "\ufffd"
        out.append({"&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;",
                    "'": "&apos;", "\t": "&#9;", "\n": "&#10;",
                    "\r": "&#13;"}.get(ch, ch))
    return "".join(out)


def junit_xml(payload: dict) -> str:
    scripts = payload["scripts"]
    manifest = payload["manifest"]
    problems = list(payload["run_errors"])
    if not scripts and not problems:
        problems.append("no tests were discovered")
    if mode_mismatch(manifest["requested_mode"], manifest["actual_mode"]):
        problems.append(f"requested {manifest['requested_mode']} mode, "
                        f"ran in {manifest['actual_mode']} mode")
    if not payload["complete"] and scripts and payload["not_run"] == 0:
        problems.append("the run did not finish")
    count = lambda *names: sum(1 for r in scripts  # noqa: E731
                               if r["status"] in names)
    errors = count("error", "timeout", "not_run") + (1 if problems else 0)
    timed = [r["duration_seconds"] for r in scripts]
    total = (sum(timed) if scripts and not problems
             and all(t is not None for t in timed) else None)
    lines = ['<?xml version="1.0" encoding="UTF-8"?>',
             f'<testsuite name="afterhours" '
             f'tests="{len(scripts) + (1 if problems else 0)}" '
             f'failures="{count("fail")}" errors="{errors}" '
             f'skipped="{count("skip")}"'
             + (f' time="{total:.6f}"' if total is not None else "") + ">",
             "  <properties>"]
    for name, value in (("manifest_version", str(MANIFEST_VERSION)),
                        ("requested_mode", manifest["requested_mode"]),
                        ("actual_mode", manifest["actual_mode"]),
                        ("complete", str(payload["complete"]).lower())):
        lines.append(f'    <property name="{name}" '
                     f'value="{xml_escape(value)}"/>')
    lines.append("  </properties>")
    if problems:
        lines += ['  <testcase classname="afterhours.runner" '
                  'name="discovery">',
                  f'    <error message="{xml_escape("; ".join(problems))}" '
                  'type="error"/>',
                  "  </testcase>"]
    for r in scripts:
        opening = (f'  <testcase classname="{xml_escape(r["kind"])}" '
                   f'name="{xml_escape(r["name"])}"')
        if r["path"]:
            opening += f' file="{xml_escape(r["path"])}"'
        if r["duration_seconds"] is not None:
            opening += f' time="{r["duration_seconds"]:.6f}"'
        status = r["status"]
        if status == "pass" and not r["message"]:
            lines.append(opening + "/>")
            continue
        lines.append(opening + ">")
        if status == "pass":
            lines.append(f'    <system-out>{xml_escape(r["message"])}'
                         "</system-out>")
        elif status == "skip":
            lines.append('    <skipped message='
                         f'"{xml_escape(r["skip_reason"] or "skipped")}"/>')
        elif status == "fail":
            lines.append(f'    <failure message="{xml_escape(r["message"])}" '
                         'type="failure"/>')
        else:
            lines.append(f'    <error message="{xml_escape(r["message"])}" '
                         f'type="{status}"/>')
        lines.append("  </testcase>")
    lines.append("</testsuite>")
    return "\n".join(lines) + "\n"


def write_results_json(results: list[Result], path: str, **kwargs) -> None:
    write_atomically(path, json.dumps(results_payload(results, **kwargs),
                                      indent=2, ensure_ascii=False) + "\n")


def write_results_junit(results: list[Result], path: str, **kwargs) -> None:
    write_atomically(path, junit_xml(results_payload(results, **kwargs)))


def check_results(text: str) -> list[str]:
    """Reasons a results file can't be taken as a complete run.

    A failing test isn't one of them; that's a result. Mirror of
    testing::check_test_results_json, so CI can check either runner's file
    without building C++.
    """
    try:
        root = json.loads(text)
    except ValueError as exc:
        return [f"results don't parse as JSON: {exc}"]
    if not isinstance(root, dict) or not isinstance(root.get("manifest"), dict):
        return ["no discovery manifest, so there's no way to tell what was "
                "supposed to run"]
    manifest = root["manifest"]
    if manifest.get("version") != MANIFEST_VERSION:
        return [f"manifest version {manifest.get('version')} "
                f"isn't {MANIFEST_VERSION}"]
    problems: list[str] = []
    requested = manifest.get("requested_mode", "")
    actual = manifest.get("actual_mode", "")
    if mode_mismatch(requested, actual):
        problems.append(f"requested {requested} mode, ran in {actual} mode")
    declared = manifest.get("tests") or []
    scripts = root.get("scripts") or []
    if not declared:
        problems.append("no tests were discovered")
    manifest_ids: set[str] = set()
    for test in declared:
        test_id = test.get("id", "")
        if not test_id or test_id in manifest_ids:
            problems.append(f"manifest id '{test_id}' is empty or repeated")
        manifest_ids.add(test_id)
    result_ids: set[str] = set()
    counted: dict[str, int] = {}
    for script in scripts:
        test_id, status = script.get("id", ""), script.get("status", "")
        if test_id in result_ids:
            problems.append(f"result id '{test_id}' appears twice")
        result_ids.add(test_id)
        if test_id not in manifest_ids:
            problems.append(f"result '{test_id}' isn't in the manifest; "
                            "discovery never found it")
        if status not in STATUS_NAMES.values():
            problems.append(f"result '{test_id}' has unknown status "
                            f"'{status}'")
            continue
        counted[status] = counted.get(status, 0) + 1
        if status == "skip" and not script.get("skip_reason"):
            problems.append(f"skipped test '{test_id}' gives no reason")
        if script.get("passed") != (status == "pass"):
            problems.append(f"result '{test_id}' says passed="
                            f"{script.get('passed')} for status '{status}'")
    for test_id in sorted(manifest_ids - result_ids):
        problems.append(f"manifest test '{test_id}' has no result; the run "
                        "is truncated or the results lost it")
    run_errors = root.get("run_errors") or []
    problems += [f"run error: {e}" for e in run_errors]
    if not root.get("complete"):
        problems.append("the run didn't finish (\"complete\" isn't true)")
    elif counted.get("not_run"):
        problems.append(f"\"complete\" is true with {counted['not_run']} "
                        "test(s) not run")
    expected = {"run": len(declared), "passed": counted.get("pass", 0),
                "failed": sum(counted.get(k, 0)
                              for k in ("fail", "error", "timeout")),
                "skipped": counted.get("skip", 0),
                "not_run": counted.get("not_run", 0)}
    for key, value in expected.items():
        if root.get(key) != value:
            problems.append(f'"{key}" doesn\'t match the results '
                            f"(expected {value})")
    should = bool(root.get("complete") and declared and not run_errors
                  and not expected["failed"] and not counted.get("not_run")
                  and not mode_mismatch(requested, actual))
    if root.get("success") != should:
        problems.append(f"\"success\" is {root.get('success')} but the "
                        f"results say {should}")
    return problems


def collect_scripts(args: argparse.Namespace) -> list[Path]:
    scripts = [Path(p) for p in args.scripts]
    if args.script_dir:
        scripts += sorted(Path(args.script_dir).glob("*.e2e"))
    return scripts


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        prog="e2e_parallel_runner",
        description="Run .e2e scripts in parallel, one process each.")
    parser.add_argument("scripts", nargs="*", help=".e2e script files")
    parser.add_argument("--script-dir", help="directory of .e2e scripts")
    parser.add_argument("--binary", help="target binary; run as "
                        "'<binary> --test-script <script> <flags...>'")
    parser.add_argument("--command", help="command template using "
                        "{binary} {script} {port} {tmp} {index} {stem}")
    parser.add_argument("--extra-arg", action="append", default=[],
                        help="extra argv for the target (repeatable)")
    parser.add_argument("--jobs", type=int, default=4,
                        help="max scripts running at once (default 4)")
    parser.add_argument("--timeout", type=float, default=60.0,
                        help="default per-script seconds (default 60)")
    parser.add_argument("--tail", type=int, default=40,
                        help="log lines shown per failed process")
    parser.add_argument("--provides", default="",
                        help="comma-separated capabilities for # requires:")
    parser.add_argument("--tmp-root", help="parent dir for per-job temp dirs")
    parser.add_argument("--keep-tmp", action="store_true",
                        help="keep per-job temp dirs even on success")
    parser.add_argument("--results-json", help="write a results JSON file")
    parser.add_argument("--results-junit", help="write a JUnit XML file")
    parser.add_argument("--requested-mode", default="unknown",
                        help="mode the caller asked for (headless, windowed)")
    parser.add_argument("--actual-mode", default="unknown",
                        help="mode the target really ran in; a known mismatch "
                             "with --requested-mode fails the run")
    parser.add_argument("--check-results",
                        help="check a results JSON against its manifest "
                             "and exit, running nothing")
    args = parser.parse_args(argv)

    if args.check_results:
        try:
            text = Path(args.check_results).read_text(encoding="utf-8")
        except OSError as exc:
            print(f"cannot read results: {exc}")
            return 1
        problems = check_results(text)
        for problem in problems:
            print(problem)
        if not problems:
            print("results are a complete run")
        return 1 if problems else 0

    modes = {"requested_mode": args.requested_mode,
             "actual_mode": args.actual_mode}

    def write_both(results, **kwargs):
        if args.results_json:
            write_results_json(results, args.results_json, **modes, **kwargs)
        if args.results_junit:
            write_results_junit(results, args.results_junit, **modes, **kwargs)

    if not args.binary and not args.command:
        parser.error("give --binary or --command")
    scripts = collect_scripts(args)
    if not scripts:
        # A stale green file is worse than no file, so the empty run still
        # overwrites whatever was there before the error below.
        write_both([], run_errors=["no scripts: pass files or --script-dir"])
        parser.error("no scripts: pass files or --script-dir")

    jobs = []
    for index, script in enumerate(scripts):
        try:
            text = script.read_text(encoding="utf-8", errors="replace")
            headers = parse_headers(text)
        except OSError as exc:
            headers = Headers(errors=[str(exc)])
        jobs.append(Job(index=index, script=script, headers=headers))

    assign_test_ids(jobs)
    # The manifest goes out before anything runs, so a runner that gets
    # killed mid-suite leaves not_run tests behind instead of last week's
    # green file.
    write_both([Result(job=job, status="NOT_RUN") for job in jobs],
               finished=False)

    results = Runner(args).run(jobs)
    print_summary(results)
    write_both(results)
    if mode_mismatch(args.requested_mode, args.actual_mode):
        print(f"requested {args.requested_mode} mode, "
              f"ran in {args.actual_mode} mode")
        return 1
    return 1 if any(r.status in ("FAIL", "TIMEOUT", "ERROR")
                    for r in results) else 0


if __name__ == "__main__":
    sys.exit(main())
