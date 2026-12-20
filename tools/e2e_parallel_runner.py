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
    # env: KEY=value         environment for this script and its helpers
    # tier: visual, slow     selected with --tier; untagged means fast
    # @slow / # @xfail why   tier shorthand / expected failure

Each job gets a free TCP port ($E2E_PORT, {port}), a fresh private temp
dir ($E2E_TMPDIR / $TMPDIR, {tmp}) and a private HOME inside it, so a
save or cache one script writes is invisible to the next and to the
player. --inherit-home opts out. Spawned helpers share all of it, so a
server can bind the port and the client can connect to it. --seed N
shuffles execution order reproducibly, --tier selects tiers, and
--batch-size N runs compatible scripts in one --test-script-dir process,
re-running anything that fails or goes missing alone. Output is
captured per process; failures print a unified tail (--tail lines).
Exit code is 0 only when nothing failed, timed out or unexpectedly
passed (skips and expected failures pass). See
docs/e2e_parallel_runner.md for the contracts.

Deferred on purpose: screenshot baseline diffing
(expect_screenshot / --update-baselines), networked-multiplayer
orchestration beyond spawn/port/log-wait, and CI integration.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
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

# Keep in sync with script_headers.h. HOME is absent on purpose, so a
# script can declare a fixture home.
RESERVED_ENV = {"E2E_PORT", "E2E_TMPDIR", "TMPDIR", "E2E_SCRIPT",
                "E2E_SCRIPT_DIR", "E2E_INDEX", "E2E_HOME"}
ENV_KEY = re.compile(r"[A-Za-z_][A-Za-z0-9_]*$")
TIER_NAME = re.compile(r"[A-Za-z0-9_-]+$")


@dataclass
class Headers:
    timeout: float | None = None
    flags: list[str] = field(default_factory=list)
    requires: list[str] = field(default_factory=list)
    batch: str = ""
    spawns: list[tuple[str, str]] = field(default_factory=list)  # (label, raw)
    wait_for_logs: list[tuple[str, str]] = field(default_factory=list)
    env: dict[str, str] = field(default_factory=dict)
    tiers: list[str] = field(default_factory=list)
    xfail: str | None = None  # reason; "" when none was given
    errors: list[str] = field(default_factory=list)

    @property
    def effective_tiers(self) -> list[str]:
        return self.tiers or ["fast"]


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
        if body.startswith("@"):
            rest = body
            saw_xfail = False
            while rest.startswith(("@slow", "@xfail")):
                tag = "@xfail" if rest.startswith("@xfail") else "@slow"
                if len(rest) > len(tag) and not rest[len(tag)].isspace():
                    break
                if tag == "@slow" and "slow" not in headers.tiers:
                    headers.tiers.append("slow")
                saw_xfail = saw_xfail or tag == "@xfail"
                rest = rest[len(tag):].strip()
            if saw_xfail:
                headers.xfail = rest
            continue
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
            elif key == "env":
                words = shlex.split(value)
                if not words:
                    headers.errors.append(f"{where} expected KEY=value")
                for word in words:
                    name, sep, val = word.partition("=")
                    if not sep or not ENV_KEY.match(name):
                        headers.errors.append(
                            f"{where} expected KEY=value, got '{word}'")
                    elif name in RESERVED_ENV:
                        headers.errors.append(
                            f"{where} {name} is set by the runner")
                    elif name in headers.env:
                        headers.errors.append(
                            f"{where} {name} declared twice")
                    else:
                        headers.env[name] = val
            elif key == "tier":
                names = [t for t in re.split(r"[,\s]+", value) if t]
                if not names or not all(TIER_NAME.match(t) for t in names):
                    headers.errors.append(
                        f"{where} expected tier names, got '{value}'")
                else:
                    headers.tiers += [t for t in names
                                       if t not in headers.tiers]
            elif key == "xfail":
                headers.xfail = value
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

    @property
    def name(self) -> str:
        return self.script.stem

    @property
    def batch(self) -> str:
        return self.headers.batch or self.name


@dataclass
class Result:
    job: Job
    status: str  # PASS FAIL TIMEOUT SKIP ERROR XFAIL XPASS
    duration: float = 0.0
    exit_code: int | None = None
    reason: str = ""
    tail: list[str] = field(default_factory=list)
    tmpdir: str = ""
    rerun: str = ""  # "flaky" / "real" after a batch failure, else ""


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
            ok = bool(headers.env.get(arg) or os.environ.get(arg))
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
            "home": str(tmpdir / "home"),
            "index": str(job.index),
            "stem": job.name,
        }

    def fresh_tmpdir(self, prefix: str) -> Path:
        tmp_root = Path(self.args.tmp_root) if self.args.tmp_root else \
            Path(tempfile.gettempdir())
        tmp_root.mkdir(parents=True, exist_ok=True)
        # mkdtemp: a kept failure or second runner must not share a save.
        tmpdir = Path(tempfile.mkdtemp(prefix=prefix, dir=tmp_root))
        (tmpdir / "home").mkdir()
        return tmpdir

    def child_env(self, declared: dict[str, str], values: dict[str, str],
                  tmpdir: Path, port: int,
                  owned: dict[str, str]) -> dict[str, str]:
        env = dict(os.environ)
        if not self.args.inherit_home:
            home = tmpdir / "home"
            env["HOME"] = str(home)
            # sago checks XDG_* before HOME on Linux.
            env.update({
                "XDG_CONFIG_HOME": str(home / ".config"),
                "XDG_CACHE_HOME": str(home / ".cache"),
                "XDG_DATA_HOME": str(home / ".local" / "share"),
                "XDG_STATE_HOME": str(home / ".local" / "state"),
            })
        # Headers win over the shell and private HOME; runner names win
        # last. Only our placeholders expand, never $VAR.
        env.update({k: expand(v, values) for k, v in declared.items()})
        env.pop("E2E_SCRIPT", None)
        env.pop("E2E_SCRIPT_DIR", None)
        env.pop("E2E_INDEX", None)
        env.update({
            "E2E_PORT": str(port),
            "E2E_TMPDIR": str(tmpdir),
            "TMPDIR": str(tmpdir),
            "E2E_HOME": str(tmpdir / "home"),
        })
        env.update(owned)
        return env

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
        tmpdir = self.fresh_tmpdir(f"e2e-{job.index:03d}-{job.name}-")
        result.tmpdir = str(tmpdir)
        port = free_port()
        values = self.build_values(job, port, tmpdir)
        env = self.child_env(headers.env, values, tmpdir, port, {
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
        if headers.xfail is not None and result.status != "ERROR":
            # Strict: an unexpected pass fails. ERROR isn't an expected
            # failure; skips returned earlier.
            why = f"expected to fail: {headers.xfail}" if headers.xfail \
                else "expected to fail"
            if result.status == "PASS":
                result.status = "XPASS"
                result.reason = why
            else:
                result.status = "XFAIL"
                result.reason = f"{result.reason} ({why})"
        if result.status in ("FAIL", "TIMEOUT", "ERROR", "XPASS"):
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

    # Batching shares game state, so only a pass is believed from it;
    # failures and missing records re-run alone.

    def batch_eligible(self, job: Job) -> bool:
        h = job.headers
        if h.errors or h.spawns or h.wait_for_logs or h.xfail is not None:
            return False
        if h.batch == "off" or unmet_requires(h, self.provides):
            return False
        per_script = ("{script}", "{stem}", "{index}")
        if not self.args.batch_command and any(
                ph in a for a in self.args.extra_arg for ph in per_script):
            return False
        return not any(ph in v for v in h.env.values() for ph in per_script)

    def batch_argv(self, jobs: list[Job], values: dict[str, str]) -> list[str]:
        if self.args.batch_command:
            return shlex.split(expand(self.args.batch_command, values))
        argv = [self.args.binary, "--test-script-dir", values["dir"],
                "--results-json", values["results"]]
        argv += [expand(a, values) for a in self.args.extra_arg]
        argv += jobs[0].headers.flags
        return argv

    def run_batch_process(self, jobs: list[Job]) -> list[Result]:
        started = time.monotonic()
        tmpdir = self.fresh_tmpdir(f"e2e-batch-{jobs[0].index:03d}-")
        script_dir = tmpdir / "scripts"
        script_dir.mkdir()
        # Sequence numbers carry our order through its sorted directory
        # and keep same-stem scripts distinct.
        names: dict[str, Job] = {}
        for seq, job in enumerate(jobs):
            name = f"{seq:04d}-{job.name}"
            names[name] = job
            (script_dir / f"{name}.e2e").symlink_to(job.script.resolve())
        results_path = tmpdir / "batch-results.json"
        port = free_port()
        values = {
            "binary": self.args.binary or "",
            "dir": str(script_dir),
            "results": str(results_path),
            "port": str(port),
            "tmp": str(tmpdir),
            "home": str(tmpdir / "home"),
        }
        env = self.child_env(jobs[0].headers.env, values, tmpdir, port,
                             {"E2E_SCRIPT_DIR": str(script_dir)})
        timeout = sum(j.headers.timeout or self.args.timeout for j in jobs)
        log_path = tmpdir / "batch.log"
        try:
            with log_path.open("w", encoding="utf-8") as handle:
                proc = subprocess.Popen(
                    self.batch_argv(jobs, values), stdout=handle,
                    stderr=subprocess.STDOUT, env=env,
                    start_new_session=True)
                try:
                    proc.wait(timeout=timeout)
                except subprocess.TimeoutExpired:
                    stop_process(proc)
        except (OSError, ValueError):
            pass  # no records below, so every script re-runs alone

        reported = self.batch_records(results_path, log_path)
        seconds = (time.monotonic() - started) / len(jobs)
        results: list[Result] = []
        rerun_any = False
        for name, job in names.items():
            if reported.get(name) is True:
                results.append(Result(job=job, status="PASS",
                                      duration=seconds))
                continue
            rerun_any = True
            solo = self.run_job(job)
            solo.duration += seconds
            solo.tail = [f"--- batch log: {log_path} ---"] + solo.tail
            if solo.status == "PASS":
                solo.rerun = "flaky"
                solo.reason = ("flaky: failed in batch, passed alone"
                               if name in reported else
                               "flaky: missing from batch, passed alone")
                if not self.args.keep_tmp:
                    solo.tmpdir = ""
            elif solo.status in ("FAIL", "TIMEOUT", "ERROR"):
                solo.rerun = "real"
                solo.reason += "; also failed in batch (real failure)"
            results.append(solo)
        if not rerun_any and not self.args.keep_tmp:
            shutil.rmtree(tmpdir, ignore_errors=True)
        return results

    @staticmethod
    def batch_records(results_path: Path, log_path: Path) -> dict[str, bool]:
        # JSON can't be confused with game output; lines are the fallback.
        try:
            data = json.loads(results_path.read_text(encoding="utf-8"))
            records = {r["name"]: bool(r["passed"])
                       for r in data["scripts"]}
            if records:
                return records
        except (OSError, ValueError, KeyError, TypeError):
            pass
        try:
            text = log_path.read_text(encoding="utf-8", errors="replace")
        except OSError:
            return {}
        records = {}
        for line in text.splitlines():
            m = re.search(r"\[(PASS|FAIL)\] (\S+)", line)
            if m:
                records[m.group(2)] = m.group(1) == "PASS"
        return records

    def lanes(self, jobs: list[Job]) -> list[list[list[Job] | Job]]:
        # Without --batch-size a lane is exactly the old # batch: group.
        if self.args.batch_size <= 1:
            batches: dict[str, list[Job]] = {}
            for job in jobs:
                batches.setdefault(job.batch, []).append(job)
            return [[job for job in group] for group in batches.values()]

        groups: dict[tuple, list[Job]] = {}
        solo: list[Job] = []
        for job in jobs:
            if self.batch_eligible(job):
                h = job.headers
                key = (h.batch, tuple(h.flags), tuple(sorted(h.env.items())))
                groups.setdefault(key, []).append(job)
            else:
                solo.append(job)
        units: list[list[Job] | Job] = []
        for group in groups.values():
            for i in range(0, len(group), self.args.batch_size):
                chunk = group[i:i + self.args.batch_size]
                units.append(chunk if len(chunk) > 1 else chunk[0])
        units += solo
        # An explicit batch name still serializes chunks and leftovers.
        lanes: dict[str, list[list[Job] | Job]] = {}
        for n, unit in enumerate(units):
            first = unit[0] if isinstance(unit, list) else unit
            key = f"batch:{first.headers.batch}" if first.headers.batch \
                and first.headers.batch != "off" else f"unit:{n}"
            lanes.setdefault(key, []).append(unit)
        for lane in lanes.values():
            lane.sort(key=lambda u: (u[0] if isinstance(u, list) else u).index)
        return list(lanes.values())

    def run(self, jobs: list[Job]) -> list[Result]:
        def run_lane(lane: list[list[Job] | Job]) -> list[Result]:
            out: list[Result] = []
            for unit in lane:
                out += self.run_batch_process(unit) \
                    if isinstance(unit, list) else [self.run_job(unit)]
            return out

        results: list[Result] = []
        with concurrent.futures.ThreadPoolExecutor(
                max_workers=max(1, self.args.jobs)) as pool:
            futures = [pool.submit(run_lane, lane) for lane in self.lanes(jobs)]
            for future in futures:
                results += future.result()
        results.sort(key=lambda r: r.job.index)
        return results


# ---------------------------------------------------------------- report

FAILED_STATUSES = ("FAIL", "TIMEOUT", "ERROR", "XPASS")


def print_summary(results: list[Result]) -> None:
    counts = {k: 0 for k in
              ("PASS", "FAIL", "TIMEOUT", "SKIP", "ERROR", "XFAIL", "XPASS")}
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
    failed = sum(counts[k] for k in FAILED_STATUSES)
    print("---")
    print(f"run={len(results)} passed={counts['PASS']} "
          f"failed={counts['FAIL']} timeout={counts['TIMEOUT']} "
          f"skipped={counts['SKIP']} errors={counts['ERROR']} "
          f"xfail={counts['XFAIL']} xpass={counts['XPASS']} "
          f"flaky={sum(1 for r in results if r.rerun == 'flaky')}")
    print("RESULT:", "FAIL" if failed else "PASS")


def write_results_json(results: list[Result], path: str,
                       seed: int | None = None) -> None:
    failed = any(r.status in FAILED_STATUSES for r in results)
    payload = {
        "scripts": [{
            "name": r.job.name,
            "path": str(r.job.script),
            "passed": r.status in ("PASS", "SKIP", "XFAIL"),
            "status": r.status.lower(),
            "expected_to_pass": r.job.headers.xfail is None,
            "tiers": r.job.headers.effective_tiers,
            "rerun": r.rerun,
            "errors": 0 if r.status == "PASS" else 1,
            "timed_out": r.status == "TIMEOUT",
            "exit_code": r.exit_code,
            "duration_seconds": round(r.duration, 3),
            "reason": r.reason,
        } for r in results],
        "run": len(results),
        "passed": sum(1 for r in results if r.status == "PASS"),
        "failed": sum(1 for r in results if r.status in FAILED_STATUSES),
        "skipped": sum(1 for r in results if r.status == "SKIP"),
        "xfail": sum(1 for r in results if r.status == "XFAIL"),
        "xpass": sum(1 for r in results if r.status == "XPASS"),
        "flaky": sum(1 for r in results if r.rerun == "flaky"),
        "seed": seed,
        "success": not failed,
        "complete": True,
    }
    Path(path).write_text(json.dumps(payload, indent=2) + "\n",
                          encoding="utf-8")


def select_tiers(jobs: list[Job], wanted: list[str]) -> list[Job]:
    if not wanted or "all" in wanted:
        return jobs
    keep = set(wanted)
    return [j for j in jobs if keep & set(j.headers.effective_tiers)]


def seeded_order(jobs: list[Job], seed: int) -> list[Job]:
    # Not random.shuffle: a seed shouldn't depend on the Python version.
    def key(job: Job) -> str:
        return hashlib.sha256(
            f"{seed}\0{job.index}\0{job.name}".encode()).hexdigest()
    return sorted(jobs, key=key)


def collect_scripts(args: argparse.Namespace) -> list[Path]:
    scripts = [Path(p) for p in args.scripts]
    if args.script_dir:
        scripts += sorted(Path(args.script_dir).glob("*.e2e"))
    return scripts


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        prog="e2e_parallel_runner",
        description="Run .e2e scripts in parallel, isolated per run.")
    parser.add_argument("scripts", nargs="*", help=".e2e script files")
    parser.add_argument("--script-dir", help="directory of .e2e scripts")
    parser.add_argument("--binary", help="target binary; run as "
                        "'<binary> --test-script <script> <flags...>'")
    parser.add_argument("--command", help="command template using "
                        "{binary} {script} {port} {tmp} {home} {index} {stem}")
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
    parser.add_argument("--inherit-home", action="store_true",
                        help="run under the real HOME instead of a private "
                             "one per run (scripts then share the player's "
                             "saves and caches)")
    parser.add_argument("--tier", action="append", default=[],
                        help="run only these tiers, comma-separated or "
                             "repeated (untagged scripts are fast; the "
                             "default runs everything)")
    parser.add_argument("--seed", type=int,
                        help="shuffle execution order reproducibly")
    parser.add_argument("--batch-size", type=int, default=0,
                        help="run up to N compatible scripts per "
                             "--test-script-dir process, re-running any "
                             "that fail or go missing alone (default off)")
    parser.add_argument("--batch-command",
                        help="batch command template using {binary} {dir} "
                             "{results} {port} {tmp} {home}")
    args = parser.parse_args(argv)

    if not args.binary and not args.command:
        parser.error("give --binary or --command")
    if args.batch_size < 0:
        parser.error("--batch-size cannot be negative")
    if args.batch_size > 1 and args.command and not args.batch_command:
        parser.error("--batch-size with --command needs --batch-command: "
                     "only you know how your target takes a directory")
    if args.batch_command and args.batch_size <= 1:
        parser.error("--batch-command needs --batch-size N (N > 1)")
    scripts = collect_scripts(args)
    if not scripts:
        parser.error("no scripts: pass files or --script-dir")

    jobs = []
    for index, script in enumerate(scripts):
        try:
            text = script.read_text(encoding="utf-8", errors="replace")
            headers = parse_headers(text)
        except OSError as exc:
            headers = Headers(errors=[str(exc)])
        jobs.append(Job(index=index, script=script, headers=headers))

    wanted = [t for group in args.tier for t in group.split(",") if t]
    selected = select_tiers(jobs, wanted)
    if wanted:
        if not selected:
            have = ", ".join(sorted({t for j in jobs
                                     for t in j.headers.effective_tiers}))
            parser.error(f"--tier {','.join(wanted)} selects no scripts "
                         f"(these scripts have: {have})")
        print(f"tier {','.join(wanted)}: {len(selected)} of "
              f"{len(jobs)} scripts")
    jobs = selected
    if args.seed is not None:
        jobs = seeded_order(jobs, args.seed)
        print(f"shuffled order, seed {args.seed} "
              f"(reproduce with --seed {args.seed})")
    for index, job in enumerate(jobs):
        job.index = index

    results = Runner(args).run(jobs)
    print_summary(results)
    if args.results_json:
        write_results_json(results, args.results_json, args.seed)
    return 1 if any(r.status in FAILED_STATUSES for r in results) else 0


if __name__ == "__main__":
    sys.exit(main())
