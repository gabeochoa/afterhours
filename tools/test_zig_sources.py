#!/usr/bin/env python3
"""Tests for collectCpp in tools/afterhours.zig.

CI has no Zig, and a test that quietly skips itself there would say the walk
works when nothing ran it. So the two halves are separate on purpose:
StaticTest checks the helper and its one consumer and runs anywhere, while
ZigTest builds real games and fails outright when zig isn't installed.

    python3 -m unittest test_zig_sources.StaticTest   # what CI runs
    python3 -m unittest test_zig_sources              # needs zig 0.16
"""

from __future__ import annotations

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
HELPER = (TOOLS / "afterhours.zig").read_text()
FIXTURE = (ROOT / "examples" / "zig_game" / "build.zig").read_text()

BUILD = """
const std = @import("std");
const ah = @import("vendor/afterhours/tools/afterhours.zig");

pub fn build(b: *std.Build) void {
    const sources = ah.collectCpp(b, "src", %s);
    for (sources) |source| std.debug.print("SRC {s}\\n", .{source});
    const mod = b.createModule(.{
        .target = b.standardTargetOptions(.{}),
        .optimize = b.standardOptimizeOption(.{}),
        .link_libcpp = true,
    });
    const exe = b.addExecutable(.{ .name = "game", .root_module = mod });
    ah.add(b, exe, .{
        .root = "vendor/afterhours",
        .backend = .none,
        .plain_sources = sources,
        .impl = .{ .files = true, .settings = true, .yyjson = true },
    });
    b.installArtifact(exe);
}
"""


class StaticTest(unittest.TestCase):
    def test_the_walk_sorts_before_it_returns(self):
        body = HELPER[HELPER.index("pub fn collectCpp"):]
        self.assertLess(body.index("std.mem.sort"), body.index("return list.items"))

    def test_nothing_found_is_an_error_not_an_empty_game(self):
        self.assertIn("collectCpp found no .cpp files", HELPER)
        self.assertIn("collectCpp cannot open", HELPER)

    def test_yyjson_is_c_and_files_comes_with_it(self):
        self.assertIn(".files = true, .settings = true, .yyjson = true", FIXTURE)
        yyjson = HELPER[HELPER.index("options.impl.yyjson"):]
        self.assertIn(".language = .c", yyjson[:600])

    def test_the_fixture_lists_no_sources(self):
        self.assertIn("ah.collectCpp", FIXTURE)
        self.assertNotIn("main.cpp", FIXTURE)
        excluded = ROOT / "examples/zig_game/src/testing/not_in_the_game.cpp"
        self.assertTrue(excluded.exists())
        self.assertIn("#error", excluded.read_text())


class ZigTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not shutil.which("zig"):
            raise RuntimeError(
                "zig is not installed; run test_zig_sources.StaticTest, "
                "which is the half CI can run")

    def game(self, options=".{ }", files=None):
        work = Path(tempfile.mkdtemp(prefix="zig-sources-test-"))
        (work / "vendor").mkdir()
        (work / "vendor" / "afterhours").symlink_to(ROOT)
        (work / "build.zig").write_text(BUILD % options)
        for name, text in (files or {}).items():
            path = work / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        return work

    def build(self, work):
        env = {**os.environ}
        sdk = Path("/Library/Developer/CommandLineTools/SDKs/MacOSX26.5.sdk")
        if sdk.exists():
            env.setdefault("SDKROOT", str(sdk))
        return subprocess.run(["zig", "build", "-j2"], cwd=work, env=env,
                              capture_output=True, text=True)

    def test_walk_is_recursive_sorted_and_excludes(self):
        work = self.game('.{ .exclude = &.{"src/testing/"} }', {
            "src/zeta.cpp": "int zeta() { return 1; }\n",
            "src/main.cpp": (
                "#include <cstdio>\n"
                "#include <afterhours/src/plugins/settings.h>\n"
                "int zeta(); int deep();\n"
                "int main() { auto v = json::parse(\"{}\"); (void)v;"
                " return zeta() + deep() == 3 ? 0 : 1; }\n"),
            "src/a/deep.cpp": "int deep() { return 2; }\n",
            "src/a/notes.txt": "not a source\n",
            "src/testing/broken.cpp": "#error excluded\n",
        })
        result = self.build(work)
        out = result.stdout + result.stderr
        self.assertEqual(result.returncode, 0, out)
        sources = [line[4:] for line in out.splitlines()
                   if line.startswith("SRC ")]
        self.assertEqual(sources, ["src/a/deep.cpp", "src/main.cpp",
                                   "src/zeta.cpp"])
        self.assertEqual(subprocess.run([work / "zig-out/bin/game"]).returncode, 0)

    def test_flat_stays_flat(self):
        work = self.game(".{ .depth = .flat }", {
            "src/main.cpp": "int main() { return 0; }\n",
            "src/a/broken.cpp": "#error flat should not reach this\n",
        })
        result = self.build(work)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("SRC src/main.cpp", result.stdout + result.stderr)
        self.assertNotIn("broken", result.stdout + result.stderr)

    def test_missing_and_empty_directories_stop_the_build(self):
        for files in ({}, {"src/readme.md": "no code\n"}):
            result = self.build(self.game(files=files))
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("collectCpp", result.stdout + result.stderr)

    def test_the_committed_fixture_builds_and_runs(self):
        work = Path(tempfile.mkdtemp(prefix="zig-fixture-"))
        shutil.copytree(ROOT / "examples/zig_game", work / "game",
                        symlinks=True,
                        ignore=shutil.ignore_patterns(".zig-cache", "zig-out",
                                                      "build"))
        # The committed symlink is relative to the checkout, so a copy
        # elsewhere has to point it back.
        (work / "game/vendor/afterhours").unlink()
        (work / "game/vendor/afterhours").symlink_to(ROOT)
        result = self.build(work / "game")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        run = subprocess.run([work / "game/zig-out/bin/zig_game"],
                             capture_output=True, text=True)
        self.assertEqual(run.returncode, 0)
        self.assertIn("zig_game ran, volume 7", run.stdout)


if __name__ == "__main__":
    unittest.main()
