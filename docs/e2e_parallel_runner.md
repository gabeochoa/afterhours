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

`@xfail` scripts run. Their failure is the expected result, and a pass
fails the suite as XPASS, so the marker cannot outlive the bug it
describes. A harness error stays an error, since that is never the
failure the marker meant, and an unmet `# requires:` still skips.

Each job gets a free TCP port, a fresh private temp dir, and a private
HOME inside it, shared with its spawned helpers so a server can bind
and a client can connect:

- env: `E2E_PORT`, `E2E_TMPDIR` (also `TMPDIR`), `E2E_SCRIPT`,
  `E2E_INDEX`, `E2E_HOME`, `HOME`
- placeholders: `{port}`, `{tmp}`, `{home}`

The private HOME is the default because the alternative leaks in both
directions: library saves already follow `E2E_TMPDIR`, but the cache
directory, documents, user fonts, and anything a game addresses
relative to HOME do not, so one script's cache could make the next
script pass and a suite could write over the player's files. The
runner also points `XDG_CONFIG_HOME` and friends inside the private
home, since on Linux they are checked before HOME. The cost is real,
though. A script that needs user fonts in `~/Library/Fonts`, a
license, git or ssh config, or a helper that reads credentials from
HOME will not find them. `--inherit-home` runs the whole suite under
the real HOME, and a single script can declare its own with
`# env: HOME=fixtures/pro`, which wins over the private one because a
declaration in the script is not an accident.

A failed job's temp dir is kept (its path prints under the tail);
passing jobs clean up unless `--keep-tmp`. Temp dirs are created
fresh, never derived from the script name, so a kept failure or a
second runner on the same root cannot hand a run somebody else's save.

## Tiers, order, and batches

```sh
python3 tools/e2e_parallel_runner.py --binary ./game --script-dir tests --tier fast
python3 tools/e2e_parallel_runner.py --binary ./game --script-dir tests --seed 7
python3 tools/e2e_parallel_runner.py --binary ./game --script-dir tests --batch-size 12
```

Without `--tier` everything runs, which is what an existing invocation
already got. `--tier fast` or `--tier slow,visual` selects, prints how
much it kept, and refuses a tier that selects nothing, naming the
tiers the scripts do have.

`--seed N` shuffles execution order, including within a `# batch:`
group, because contamination inside a group is exactly what shuffling
is for. The order comes from a hash of the seed, position, and name,
so it does not depend on which Python runs it, and the seed prints
with the result and lands in the results JSON.

`--batch-size N` runs compatible scripts in one `--test-script-dir`
process, which amortizes boot and level load. Compatibility means the
same `# batch:` name, flags, and environment, so a level usually lives
in the flags (`# flags: --spawn park`) or the batch name. Only a pass
is believed from a batch: anything that fails, or never reports
because the process crashed or timed out, runs again alone, and the
summary says whether it was flaky or a real failure, with the batch
log kept. Scripts with helpers, an `@xfail` marker, `# batch: off`,
unmet requirements, or per-script placeholders always run alone, and
an explicit batch name still serializes everything carrying it. Each
batch process gets its own HOME and temp dir, shared by its scripts,
which is the trade batching makes and the reason the solo re-run
exists. Records come from `--results-json` when the target writes it,
and from `[PASS] name` / `[FAIL] name` lines otherwise. A custom
`--command` target needs `--batch-command '... {dir} {results} ...'`,
since only the game knows how it takes a directory.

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
