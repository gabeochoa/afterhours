#!/usr/bin/env python3
"""Tests for tools/web.mk with a fake em++.

What breaks silently is the graph: a header edit that rebuilds nothing, a
phony link that pays Asyncify for no edit, a dev build reading release
objects, or a zip with a PCH in it. Real Emscripten builds are
tools/fixtures/web-game and examples/web, which need an SDK CI may not have.
Run: python3 -m unittest test_ah_web (in tools/).
"""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

FAKE_COMPILER = '''#!/usr/bin/env python3
import os, sys
from pathlib import Path

args = sys.argv[1:]
with open(os.environ["FAKE_LOG"], "a") as log:
    log.write(" ".join(args) + "\\n")
out = Path(args[args.index("-o") + 1])
out.parent.mkdir(parents=True, exist_ok=True)
if "-c" in args:
    source = args[args.index("-c") + 1]
    dep = Path(args[args.index("-MF") + 1])
    headers = " src/screens.h" if source.endswith(".cpp") else ""
    dep.write_text(f"{out}: {source}{headers}\\n")
    out.write_text("object\\n")
else:
    out.write_text("<html>\\n")
    for suffix in (".js", ".wasm", ".data"):
        out.with_suffix(suffix).write_text("built\\n")
'''


class WebMkTests(unittest.TestCase):

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.game = Path(self.directory.name).resolve()
        (self.game / "src").mkdir()
        (self.game / "resources").mkdir()
        (self.game / "resources" / "note.txt").write_text("note\n")
        (self.game / "src" / "screens.h").write_text("#pragma once\n")
        (self.game / "src" / "main.cpp").write_text('#include "screens.h"\n')
        (self.game / "src" / "hud.cpp").write_text('#include "screens.h"\n')
        (self.game / "src" / "yyjson.c").write_text("int yyjson;\n")
        (self.game / "libraylib.a").write_text("archive\n")
        self.fake = self.game / "fake-em++"
        self.fake.write_text(FAKE_COMPILER)
        self.fake.chmod(0o755)
        self.log = self.game / "commands.log"
        (self.game / "Makefile").write_text(
            "WEB_NAME := Fixture\n"
            "WEB_SRCS := src/main.cpp src/hud.cpp src/yyjson.c\n"
            "WEB_PCH := 0\n"
            f"WEB_EMXX := {self.fake}\n"
            f"WEB_EMCC := {self.fake}\n"
            "RAYLIB_WEB_A := libraylib.a\n"
            "OBJ_DIR := ./output\n"
            ".DEFAULT_GOAL := web-build\n"
            f"include {ROOT}/tools/web.mk\n")

    def make(self, *args):
        env = dict(os.environ)
        env["FAKE_LOG"] = str(self.log)
        done = subprocess.run(["make", "-C", str(self.game), *args],
                              capture_output=True, text=True, env=env)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        return done

    def commands(self):
        return self.log.read_text().splitlines() if self.log.exists() else []

    def test_release_blocks_with_asyncify_and_a_second_make_does_nothing(self):
        self.make()
        compiles = [c for c in self.commands() if " -c " in c]
        self.assertEqual(len(compiles), 3)
        self.assertTrue(all("-MD -MP" in c for c in compiles))
        link = self.commands()[-1]
        self.assertIn("-sASYNCIFY", link)
        self.assertIn("-sEXPORTED_RUNTIME_METHODS=ccall,cwrap,HEAPF32", link)
        self.assertNotIn("ALLOW_MEMORY_GROWTH", link)
        before = len(self.commands())
        self.make()
        self.assertEqual(len(self.commands()), before)

    def test_a_header_edit_rebuilds_its_cpp_and_the_link(self):
        self.make()
        self.log.write_text("")
        header = self.game / "src" / "screens.h"
        # The make macOS ships reads timestamps in seconds, and a fake
        # build is faster than one.
        for path in self.game.rglob("*"):
            if path.is_file():
                old = path.stat().st_mtime - 10
                os.utime(path, (old, old))
        header.write_text("#pragma once\n// edit\n")
        self.make()
        compiles = [c for c in self.commands() if " -c " in c]
        self.assertEqual(len(compiles), 2)
        self.assertFalse(any("yyjson.c" in c.split(" -c ")[1]
                             for c in compiles))
        self.assertIn("index.html", self.commands()[-1])

    def test_dev_callback_is_o1_without_asyncify_in_its_own_directory(self):
        self.make()
        self.log.write_text("")
        self.make("WEB_PROFILE=dev", "WEB_LOOP=callback")
        self.assertTrue((self.game / "output" / "web-dev"
                         / "index.wasm").is_file())
        compile = next(c for c in self.commands() if " -c src/main.cpp" in c)
        # The copied release list first, the dev profile after it: last -O
        # wins, and NDEBUG is off.
        self.assertLess(compile.index("-O2"), compile.index("-O1"))
        self.assertIn("-UNDEBUG", compile)
        self.assertNotIn("ASYNCIFY", self.commands()[-1])

    def test_the_zip_has_the_game_and_not_the_build(self):
        self.make("web")
        with zipfile.ZipFile(self.game / "output"
                             / "Fixture-0.1.0-web.zip") as archive:
            names = archive.namelist()
        self.assertIn("web/index.wasm", names)
        self.assertFalse(any("obj/" in n or "pch/" in n or n.endswith(".o")
                             for n in names), names)

    def test_bad_spellings_are_refused(self):
        for args in (("WEB_PROFILE=fast",), ("WEB_LOOP=sometimes",),
                     ("WEB_CACHE=magic",)):
            env = dict(os.environ)
            env["FAKE_LOG"] = str(self.log)
            done = subprocess.run(["make", "-C", str(self.game), *args],
                                  capture_output=True, text=True, env=env)
            self.assertNotEqual(done.returncode, 0, args)


if __name__ == "__main__":
    unittest.main()
