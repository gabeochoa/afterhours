#!/usr/bin/env python3
"""Rebuild only stale asset stages, by real file mtimes.

A stage is a dict with name, cmd, inputs, and outputs. It's stale when
an output is missing or an input -- the newest file under a directory
input counts -- is newer than the oldest output.

    STAGES = [{"name": "models",
               "cmd": ["python3", "scripts/make_models.py"],
               "inputs": ["scripts/make_models.py", "scripts/models"],
               "outputs": ["resources/models/crate.gltf"]}]
    sys.exit(run_stages(STAGES, root=REPO, check=args.check))
"""

import os
import subprocess
import sys
from pathlib import Path


def _mtime(p, newest):
    if p.is_file():
        return p.stat().st_mtime
    times = []
    for root, _, files in os.walk(p):
        for f in files:
            try:
                times.append((Path(root) / f).stat().st_mtime)
            except OSError:
                continue
    return (max(times) if newest else min(times)) if times else None


def stage_stale(stage, root=Path(".")):
    """(stale, why). A stage with no inputs or no outputs is a check
    that scans nothing, so it raises instead of reporting fresh."""
    root = Path(root)
    if not stage.get("inputs") or not stage.get("outputs"):
        raise ValueError(
            f"stage {stage.get('name', '?')} needs inputs and outputs")
    oldest_out = None
    for o in stage["outputs"]:
        p = o if Path(o).is_absolute() else root / o
        if not Path(p).exists():
            return True, f"missing output {o}"
        mt = _mtime(Path(p), newest=False)
        if mt is None:
            return True, f"output {o} holds no files"
        oldest_out = mt if oldest_out is None else min(oldest_out, mt)
    newest_in, newest_name = 0.0, None
    for i in stage["inputs"]:
        p = Path(i) if Path(i).is_absolute() else root / i
        if not p.exists():
            return True, f"missing input {i}"
        mt = _mtime(p, newest=True)
        if mt is None:
            return True, f"input {i} holds no files"
        if mt > newest_in:
            newest_in, newest_name = mt, i
    if newest_in > oldest_out:
        return True, f"input {newest_name} newer than oldest output"
    return False, "fresh"


def run_stages(stages, root=Path("."), check=False, dry_run=False,
               force=False):
    """0 when everything's fresh or rebuilt; 1 when check finds a
    stale stage; otherwise the failing command's exit code."""
    if not stages:
        raise ValueError("no stages to run")
    root = Path(root)
    any_stale = False
    for stage in stages:
        stale, why = stage_stale(stage, root)
        if force and not stale:
            stale, why = True, "forced"
        print(f"[{stage['name']}] {'STALE' if stale else 'FRESH'}: {why}")
        if not stale:
            continue
        any_stale = True
        if check:
            continue
        print(f"  $ {' '.join(stage['cmd'])}")
        if not dry_run:
            rc = subprocess.run(stage["cmd"], cwd=str(root)).returncode
            if rc != 0:
                print(f"FAILED stage {stage['name']} rc={rc}",
                      file=sys.stderr)
                return rc
    return 1 if check and any_stale else 0
