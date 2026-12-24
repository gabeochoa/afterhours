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

Placeholders: `{binary}` `{script}` `{port}` `{tmp}` `{index}` `{stem}`.
Useful flags: `--jobs N` (default 4), `--timeout S` (default 60),
`--tail N` (default 40), `--provides a,b`, `--tmp-root DIR`,
`--keep-tmp`, `--results-json PATH`, `--results-junit PATH`,
`--requested-mode` / `--actual-mode`.

Exit code is 0 only when nothing failed or timed out and the run happened
in the mode it was asked for; skipped scripts do not fail the run.

## Results a reader can check

Both runners write the same schema, version 1: a `manifest` next to
`scripts[]`, where the manifest lists every test discovery found (`id`,
`kind`, name, path, `expected_to_pass`, skip reason) and the requested
and actual mode. The file goes out before anything runs with every test
`not_run` and `"complete": false`, then gets rewritten atomically at the
end, so a runner that dies mid-suite leaves a file that says what it owed
instead of last week's green one. Empty discovery writes too, and fails.

Statuses are `pass`, `fail`, `error`, `timeout`, `skip`, and `not_run`.
`passed` is true only for `pass` — a skip used to read as passed in this
runner's JSON, so check `status` if you counted skips that way. Times
appear only where a runner measured one.

```sh
python3 tools/e2e_parallel_runner.py --check-results results.json
```

The check exits 1 when a file can't be taken as a complete run: truncated
bytes, a manifest test with no result, a result discovery never found,
counts that don't match the results under them, a reasonless skip, or a
mode nobody asked for. A failing test isn't a problem there; that's a
result, and `success` already says so. `testing::check_test_results_json`
(`src/plugins/e2e_testing/test_results_reader.h`) is the same check in C++.

JUnit maps an assertion that didn't hold to a failure, and timeouts,
errors, and tests the run never reached to errors, because those tests
didn't get to say anything about the game. An empty or mis-moded run gets
a synthetic `afterhours.runner` error testcase so CI can't read it as
green.

The single-process runner also takes registered native tests
(`runner.register_native_test(name, [](NativeTestContext &t) { ... })`,
then `run_native_tests()`), which share the manifest, both writers, and
the exit code with the scripts. Exceptions become errors. An abort or a
segfault can't be caught in-process, and nothing pretends otherwise — the
manifest was already on disk with that test `not_run`, so the run reads as
unfinished. Tests that must survive a crash belong in their own process,
which is what this runner is for.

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

Each job gets a free TCP port and a private temp dir, shared with its
spawned helpers so a server can bind and a client can connect:

- env: `E2E_PORT`, `E2E_TMPDIR` (also `TMPDIR`), `E2E_SCRIPT`, `E2E_INDEX`
- placeholders: `{port}`, `{tmp}`

A failed job's temp dir is kept (its path prints under the tail);
passing jobs clean up unless `--keep-tmp`.

## Sample run

```
PASS    menu (0.18s)
FAIL    combat (0.16s)  exit 3
    first
    boom
    (kept: /tmp/.../e2e-001-combat)
PASS    online (0.35s)
SKIP    needs_gpu (0.01s)  missing requires: cmd:no-such-cmd-xyz
---
run=4 passed=2 failed=1 timeout=0 skipped=1 errors=0
RESULT: FAIL
```

## Deferred

Screenshot baseline diffing (`expect_screenshot` / `--update-baselines`,
a separate gap) and multiplayer orchestration beyond spawn / free ports /
log-wait.
