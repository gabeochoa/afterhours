# Gate audit

`tools/gate_audit.py` plants each defect and checks the named gate row goes red. Project supplies one trusted table; scenes live in gate commands.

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

Gate codes: 0 pass, 1 measured failure, 2 infrastructure. Wrap other conventions. Defects may be env-only, multi-patch, own timeout; gates may default `expect`, `env`, `inconclusive_patterns`.

## Verdicts

`expect` names failing row. Timeout, crash, watchdog/no-verdict, infrastructure, and build failure are `INCONCLUSIVE`, never caught; size defects so gate survives measuring them. Green is vacuous, red without row is wrong-row. Clean baseline runs first unless `--no-baseline`, because already-red proves nothing.

Stale anchor fails only its defect. Bytes restore and clean rebuild runs on exit. Full run refuses gates with no defect. `expected_rc=0` blind spots must state missed, rationale, covered_by; later catch means stale table.

Exit 0 matched, 1 gate failed, 2 unmeasured/table/usage error.
