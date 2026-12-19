# Gate audit

`tools/gate_audit.py` breaks every gate on purpose and says which row went
red. A gate that cannot fail occupies the run and gets read as evidence, and
the only way to show a gate works is to plant the defect it exists to catch.

The project supplies one table, trusted project code like the builds it
names. Scenes stay where they already live, inside the gate commands.

```python
# scripts/gate_table.py
ROOT = ".."
BUILDS = {"app": ["zig", "build"], "none": None}
GATES = {
    "soak-gate": ["bash", "scripts/soak_gate.sh"],
    "scaling-gate": {"command": ["bash", "scripts/scaling_gate.sh"],
                     "timeout": 600},
}
DEFECTS = {
    "soak.bytes": dict(
        gate="soak-gate", build="app", expect=r"RSS\s+.*FAIL",
        patches=[("src/frame.h", "    configure_retirement();",
                  "    configure_retirement();\n    leak(512);")]),
    "scaling.cap": dict(
        gate="scaling-gate", build="app", expected_rc=0,
        blind_spot=dict(missed="removing the cap while the window remains",
                        rationale="the window still bounds the rows",
                        covered_by="soak-gate entity level"),
        patches=[("src/sidebar.h", "return cap;", "return total;")]),
}
```

```sh
python3 ../afterhours/tools/gate_audit.py scripts/gate_table.py --list
python3 ../afterhours/tools/gate_audit.py scripts/gate_table.py soak.bytes
python3 ../afterhours/tools/gate_audit.py scripts/gate_table.py --out /tmp/audit
```

Gates follow one convention: 0 passes, 1 means a measured failure, and 2
means infrastructure could not answer. Wrap a gate that speaks something
else, the way a screenshot summary needs wrapping before its exit code means
anything. Defects can also be env-only, can patch several places, and can
set their own timeout. A gate can carry a default `expect`, extra `env`, or
extra `inconclusive_patterns`.

## What the audit refuses to count

`expect` names the row that must fail, because "the gate went red" isn't the
result. Hanabi learned that one the expensive way: an unbounded defect grew
the app until the soak watchdog killed it, and the red row said the run
never reached a verdict. That run is `INCONCLUSIVE` here, never a pass, and
so are timeouts, crashes, infrastructure codes, and defects that don't
build. Size a defect so the gate survives measuring it.

The rest of the verdicts stay just as plain. A gate that stays green with
the defect planted is reported as vacuous. A red gate whose expected row
didn't fail is a wrong-row failure, since something else broke and the arm
under test may still be toothless. Before planting anything, the audit runs
each gate once on the clean tree, because a gate that was already red proves
nothing when it's red again. `--no-baseline` exists, and it buys speed with
exactly that certainty.

One stale anchor fails its own defect and costs the table nothing after it.
The audit restores every patched byte and rebuilds on the way out, so the
next clean run can't read a defective binary as a regression. A full run
also refuses a table where some gate has no defect at all.

Known blind spots are first-class rather than folklore. An `expected_rc=0`
defect must say what the gate misses, why, and which gate covers it. If that
gate learns to catch the defect later, the audit says the table is stale
instead of quietly enjoying the good news.

Exit codes match the gates: 0 means everything matched, 1 means a gate
failed the audit, and 2 means nothing failed but something couldn't be
measured. Table and usage errors are 2 too.
