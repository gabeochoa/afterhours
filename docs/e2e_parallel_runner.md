# Parallel multi-process E2E runner

`tools/e2e_parallel_runner.py` runs `.e2e` scripts in parallel, one
process per script, so a suite (or a client + server pair) no longer
needs a hand-rolled spawn script per game. It is a Python tool because
the repo already ships Python tools users run
(`tools/sample_to_collapsed.py`); process groups, free-port allocation
and log tailing are stdlib work there, where a C++ version would need
a fork/exec/wait layer per platform. The header format it reads is
canonical in C++ (`src/plugins/e2e_testing/script_headers.h`,
std-only), so an in-process scheduler can parse the same scripts.

## Run it

```sh
python3 tools/e2e_parallel_runner.py --binary ./game --jobs 4 \
    --script-dir e2e_scripts --results-json results.json
python3 tools/e2e_parallel_runner.py --binary ./game a.e2e b.e2e
```

Without `--command` the target runs as the E2E harness expects:
`<binary> --test-script <script> <flags...>`, where `<flags...>` is
`--extra-arg`s followed by the script's `# flags:`. Any other target
shape takes a template:

```sh
python3 tools/e2e_parallel_runner.py \
    --command 'python3 fixture.py {script} {port} {tmp}' test.e2e
```

Placeholders: `{binary}` `{script}` `{port}` `{tmp}` `{home}` `{index}` `{stem}`.
Useful flags: `--jobs N` (default 4), `--timeout S` (default 60),
`--tail N` (default 40), `--provides a,b`, `--tmp-root DIR`,
`--keep-tmp`, `--results-json PATH` (same shape as the runner's
`--results-json`: `scripts[]`, `run/passed/failed`, `success`, plus
tiers, seed, and flaky counts), `--inherit-home`, `--tier`, `--seed`,
`--batch-size`.

Exit code is 0 only when nothing failed, timed out, or unexpectedly
passed; skipped scripts and expected failures do not fail the run.

## Per-script headers

Headers are `#` comment lines before the first command in the script.
The single-process `E2ERunner` ignores them, so headed scripts still
run the old way.

| Header | Meaning |
| --- | --- |
| `# timeout: 30` | Wall-clock seconds for this script (overrides `--timeout`). |
| `# flags: --headless --seed=1` | Extra target argv, shell-split (quotes work). |
| `# requires: gpu, file:x, env:VAR, cmd:ffmpeg, os:darwin` | Unmet requirements **skip**, never fail. `file:`/`env:`/`cmd:`/`os:` check the machine; a bare word is a capability granted with `--provides`. |
| `# batch: name` | Scripts sharing a batch run sequentially, in file order. Different batches run in parallel up to `--jobs`. No header = its own batch. |
| `# spawn: server <cmd...>` | Helper process started before the target, killed after it. Repeatable. Placeholders expand. |
| `# wait_for_log: server:READY` | The target starts only once that spawned process prints the needle. A bare needle (no `label:`) means the first spawned process. |
| `# env: SEED=7 NAME='two words'` | Environment for this script and its helpers, shell-split. Placeholders expand; `$VAR` does not. A duplicate key, a malformed assignment, or a runner-owned name (`E2E_*`, `TMPDIR`) is an error rather than a quiet lie. |
| `# tier: visual, slow` | Tiers this script belongs to. Untagged means `fast`. |
| `# @slow` / `# @xfail why` | Shorthand for the slow tier / an expected failure. `# xfail: why` also works. |

`@xfail` runs: failure expected, pass is XPASS, harness error stays error, unmet requirements skip.

Each job and helpers share free port, fresh temp dir, and private HOME:

- env: `E2E_PORT`, `E2E_TMPDIR` (also `TMPDIR`), `E2E_SCRIPT`,
  `E2E_INDEX`, `E2E_HOME`, `HOME`
- placeholders: `{port}`, `{tmp}`, `{home}`

Private HOME also redirects XDG dirs, preventing cache/player-file leaks. It hides user fonts, licenses, git/ssh config and credentials; use `--inherit-home`, or script `# env: HOME=fixtures/pro`, which wins.

Failed temp dirs kept; passing clean unless `--keep-tmp`. Fresh names prevent kept/parallel runs sharing saves.

## Tiers, order, and batches

```sh
python3 tools/e2e_parallel_runner.py --binary ./game --script-dir tests --tier fast
python3 tools/e2e_parallel_runner.py --binary ./game --script-dir tests --seed 7
python3 tools/e2e_parallel_runner.py --binary ./game --script-dir tests --batch-size 12
```

Without `--tier` everything runs. Selection prints count and refuses empty tiers by available names.

`--seed N` hash-shuffles within batch groups too, independent of Python version; seed prints and enters JSON.

`--batch-size N` groups same batch name/flags/env in one `--test-script-dir` process. Only passes are believed; failed/missing rerun solo as flaky or real, batch log kept. Helpers, xfail, batch off, unmet requirements, and per-script placeholders run solo; explicit names still serialize. Batch HOME/temp are shared. Records use results JSON, else PASS/FAIL lines. Custom commands need `--batch-command`.

## Sample run

```
PASS    menu (0.18s)
FAIL    combat (0.16s)  exit 3
    first
    boom
    (kept: /tmp/.../e2e-001-combat-x1y2z3)
PASS    online (0.35s)
SKIP    needs_gpu (0.01s)  missing requires: cmd:no-such-cmd-xyz
---
run=4 passed=2 failed=1 timeout=0 skipped=1 errors=0 xfail=0 xpass=0 flaky=0
RESULT: FAIL
```

## Deferred

Screenshot baseline diffing (`expect_screenshot` / `--update-baselines`,
a separate gap), multiplayer orchestration beyond spawn / free ports /
log-wait, and CI integration.
