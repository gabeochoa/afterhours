#!/usr/bin/env python3
"""Tests for compat_hash. Run: python3 -m unittest test_compat_hash"""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))

import compat_hash  # noqa: E402


class CompatHashTests(unittest.TestCase):
    def setUp(self) -> None:
        self._td = tempfile.TemporaryDirectory()
        self.root = Path(self._td.name).resolve()

    def tearDown(self) -> None:
        self._td.cleanup()

    def write(self, rel: str, text: str) -> Path:
        path = self.root / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        return path

    def discover(self, **kw):
        args = dict(entries=[], sources=[], include_dirs=[], excludes=[],
                    ignore_includes=[], extra_exts=set())
        args.update(kw)
        return compat_hash.discover(self.root, **args)

    def digest(self, **kw):
        return compat_hash.hash_files(self.root, self.discover(**kw))

    def run_tool(self, *argv):
        return subprocess.run(
            [sys.executable, str(TOOLS / "compat_hash.py"),
             "--root", str(self.root), *argv],
            capture_output=True, text=True)

    def test_content_and_rename_change_the_hash_order_and_mtime_dont(self):
        self.write("src/a.h", "int a;\n")
        self.write("src/b.h", "int b;\n")
        one = self.digest(sources=["src/a.h", "src/b.h"])
        self.assertEqual(one, self.digest(sources=["src/b.h", "src/a.h"]))
        self.assertEqual(one, self.digest(sources=["src", "src/a.h"]))
        os.utime(self.root / "src/a.h", (1_000_000, 1_000_000))
        self.assertEqual(one, self.digest(sources=["src"]))
        self.write("src/a.h", "int a;  // a comment still counts\n")
        self.assertNotEqual(one, self.digest(sources=["src"]))
        self.write("src/a.h", "int a;\n")
        (self.root / "src/b.h").rename(self.root / "src/c.h")
        self.assertNotEqual(one, self.digest(sources=["src"]))

    def test_entry_follows_includes_companions_and_branches(self):
        self.write("src/registry.cpp", '#include "systems/combat.h"\n')
        self.write("src/systems/combat.h",
                   '#include "../dish.h"\n#ifdef WIN\n#include "win.h"\n#endif\n')
        self.write("src/systems/win.h", "int win;\n")
        self.write("src/dish.h", "int dish;\n")
        self.write("src/dish.cpp", "int ability() { return 1; }\n")
        self.write("src/ui/menu.h", "int menu;\n")
        files = [p.relative_to(self.root).as_posix()
                 for p in self.discover(entries=["src/registry.cpp"])]
        self.assertEqual(files, ["src/dish.cpp", "src/dish.h",
                                 "src/registry.cpp", "src/systems/combat.h",
                                 "src/systems/win.h"])
        before = self.digest(entries=["src/registry.cpp"])
        # The implementation a header-only walk misses is the whole point.
        self.write("src/dish.cpp", "int ability() { return 2; }\n")
        self.assertNotEqual(before, self.digest(entries=["src/registry.cpp"]))
        self.write("src/ui/menu.h", "int other_menu;\n")
        self.assertEqual(self.digest(entries=["src/registry.cpp"]),
                         self.digest(entries=["src/registry.cpp"]))

    def test_source_file_still_gets_followed_when_an_entry_reaches_it(self):
        self.write("src/entry.cpp", '#include "shared.h"\n')
        self.write("src/shared.h", '#include "elsewhere.h"\n')
        self.write("src/elsewhere.h", "int x;\n")
        files = self.discover(entries=["src/entry.cpp"],
                              sources=["src/shared.h"])
        self.assertEqual(len(files), 3)

    def test_missing_include_fails_until_declared_external(self):
        self.write("src/a.cpp", '#include "raylib.h"\n#include <vector>\n')
        with self.assertRaises(compat_hash.CompatHashError):
            self.discover(entries=["src/a.cpp"])
        files = self.discover(entries=["src/a.cpp"],
                              ignore_includes=["raylib.h"])
        self.assertEqual(len(files), 1)  # angle includes aren't ours

    def test_empty_set_fails_loudly_and_writes_nothing(self):
        (self.root / "src").mkdir()
        proc = self.run_tool("--source", "src", "--out", "gen/hash.h")
        self.assertEqual(proc.returncode, 2)
        self.assertIn("no source files discovered", proc.stderr)
        self.assertFalse((self.root / "gen/hash.h").exists())
        self.write("src/a.h", "int a;\n")
        proc = self.run_tool("--source", "src", "--exclude", "src/*")
        self.assertEqual(proc.returncode, 2)

    def test_generated_header_is_stable_and_not_hashed(self):
        self.write("src/a.h", "int a;\n")
        out = "src/generated/hash.h"
        first = self.run_tool("--source", "src", "--out", out)
        self.assertEqual(first.returncode, 0, first.stderr)
        header = (self.root / out).read_text()
        self.assertIn('SHARED_CODE_HASH = "', header)
        self.assertIn("SHARED_CODE_HASH_FILES = 1", header)
        stamp = (self.root / out).stat().st_mtime_ns
        again = self.run_tool("--source", "src", "--out", out)
        self.assertIn("unchanged", again.stdout)
        self.assertEqual(stamp, (self.root / out).stat().st_mtime_ns)
        self.assertEqual(self.run_tool("--source", "src", "--out", out,
                                       "--check").returncode, 0)
        self.write("src/a.h", "int changed;\n")
        self.assertEqual(self.run_tool("--source", "src", "--out", out,
                                       "--check").returncode, 1)

    def test_extensions_excludes_and_printed_hash(self):
        self.write("src/a.h", "int a;\n")
        self.write("src/balance.json", "{}\n")
        self.write("src/notes.md", "hi\n")
        self.assertEqual(len(self.discover(sources=["src"])), 1)
        self.assertEqual(len(self.discover(sources=["src"],
                                           extra_exts={".json"})), 2)
        proc = self.run_tool("--source", "src", "--ext", ".json", "--list")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("src/balance.json", proc.stdout)
        self.assertEqual(len(proc.stdout.strip().splitlines()[-1]), 64)


if __name__ == "__main__":
    unittest.main()
