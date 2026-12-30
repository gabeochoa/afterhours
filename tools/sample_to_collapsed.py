#!/usr/bin/env python3
"""
Convert macOS `sample` output into collapsed stack format:
  frameA;frameB;leaf <count>

This helper is intentionally standalone and opt-in.
"""

from __future__ import annotations

import glob
import re
import sys
from collections import Counter
from dataclasses import dataclass
from pathlib import Path

# A call-graph row starts with the column the count sits in, which carries
# the depth. sample draws vertical lines through that column with + | : !
# whenever a frame has siblings below it, so almost every row of a real
# capture is prefixed by those markers rather than plain spaces.
ROW_RE = re.compile(r"^([\s+|:!]*)(\d+)\s+(.+?)\s*$")
THREAD_RE = re.compile(r"Thread_\S+")
# The tail of a frame: an offset, a list of them for a frame seen at several
# instructions ("+ 48,56,..."), or nothing at all for "???", then addresses.
ADDRESS_RE = re.compile(r"\s+\[[^\]]*\]$")
OFFSET_RE = re.compile(
    r"\s+\+\s+(?:0x[0-9a-fA-F]+|\d+(?:,\d+)*(?:,\.\.\.)?)$")


@dataclass
class _Frame:
    indent: int
    name: str
    samples: int
    in_children: int = 0


def parse_file(path: Path, collapsed: Counter[str]) -> None:
    stack: list[_Frame] = []

    def pop() -> None:
        frame = stack.pop()
        # A frame owns the samples that stopped there rather than passing
        # into a child, so a leaf keeps its whole count and an interior
        # frame keeps only its remainder.
        own = frame.samples - frame.in_children
        if own > 0:
            names = [f.name for f in stack] + [frame.name]
            collapsed[";".join(names)] += own

    in_call_graph = False
    with path.open("r", encoding="utf-8", errors="ignore") as f:
        for line in f:
            if line.startswith("Call graph:"):
                while stack:
                    pop()
                in_call_graph = True
                continue
            if not in_call_graph:
                continue
            if line.strip() and not line[0].isspace():
                # "Total number in stack" and friends end the graph.
                in_call_graph = False
                continue
            m = ROW_RE.match(line.rstrip("\n"))
            if not m:
                continue
            if THREAD_RE.match(m.group(3)):
                while stack:
                    pop()
                continue
            indent = len(m.group(1).expandtabs())
            name = OFFSET_RE.sub("", ADDRESS_RE.sub("", m.group(3)))
            name = name.strip().replace(";", "_")
            if not name:
                continue
            while stack and stack[-1].indent >= indent:
                pop()
            frame = _Frame(indent, name, int(m.group(2)))
            if stack:
                stack[-1].in_children += frame.samples
            stack.append(frame)
    while stack:
        pop()


def main(argv: list[str]) -> int:
    if len(argv) < 2:
        print(
            "usage: sample_to_collapsed.py <sample.txt> [more sample files...]",
            file=sys.stderr,
        )
        return 2

    collapsed: Counter[str] = Counter()
    for arg in argv[1:]:
        # glob.glob takes absolute paths too; Path().glob rejects them, and
        # a pattern that matches nothing must fail rather than print an
        # empty profile that looks like a quiet program.
        matches = sorted(m for m in glob.glob(arg) if Path(m).is_file())
        if not matches:
            print(f"sample_to_collapsed: no file matches {arg}", file=sys.stderr)
            return 2
        for match in matches:
            parse_file(Path(match), collapsed)

    for stack, count in sorted(collapsed.items()):
        print(f"{stack} {count}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
