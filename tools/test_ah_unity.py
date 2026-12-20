#!/usr/bin/env python3
"""Tests for ah_unity.py and the Make glue around it.

The game here is six tiny files and no afterhours headers, because what can
break silently is the object list: a source dropped by a group, an excluded
file also compiled loose, a plain file joining a neighbour, or unity
turning itself on for development. The real UI fixture is
tools/fixtures/unity-game, built in CI.
Run: python3 -m unittest test_ah_unity (in tools/).
"""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import ah_unity  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent


class GeneratorTests(unittest.TestCase):

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name).resolve()
        for name in "abcde":
            (self.root / f"{name}.cpp").write_text(f"int {name};\n")

    def test_groups_are_contiguous_in_listed_order(self):
        written = ah_unity.write_groups(
            self.root / "unity", "ui", 2,
            [str(self.root / f"{n}.cpp") for n in "cbaed"])
        self.assertEqual([p.name for p in written],
                         ["ui-0.cpp", "ui-1.cpp", "ui-2.cpp"])
        self.assertIn(f'#include "{self.root}/c.cpp"\n'
                      f'#include "{self.root}/b.cpp"',
                      written[0].read_text())

    def test_unchanged_groups_keep_their_timestamp_and_stale_ones_go(self):
        out = self.root / "unity"
        sources = [str(self.root / f"{n}.cpp") for n in "abc"]
        written = ah_unity.write_groups(out, "ui", 2, sources)
        before = written[0].stat().st_mtime_ns
        time.sleep(0.01)
        ah_unity.write_groups(out, "ui", 2, sources)
        self.assertEqual(written[0].stat().st_mtime_ns, before)
        ah_unity.write_groups(out, "ui", 8, sources)
        self.assertEqual(sorted(p.name for p in out.glob("*.cpp")),
                         ["ui-0.cpp"])

    def test_duplicates_and_missing_sources_are_refused(self):
        with self.assertRaisesRegex(ValueError, "twice"):
            ah_unity.write_groups(self.root / "u", "ui", 2,
                                  [str(self.root / "a.cpp")] * 2)
        with self.assertRaisesRegex(ValueError, "does not exist"):
            ah_unity.write_groups(self.root / "u", "ui", 2,
                                  [str(self.root / "gone.cpp")])


@unittest.skipUnless(subprocess.run(
    ["sh", "-c", "command -v clang++ && command -v make"],
    capture_output=True).returncode == 0, "needs clang++ and make")
class GameCase(unittest.TestCase):

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.game = Path(self.directory.name).resolve()
        (self.game / "src").mkdir()
        for name in ("hud", "settings", "menu", "map"):
            (self.game / "src" / f"{name}.cpp").write_text(
                f'namespace {name} {{ int value() {{ return {len(name)}; }} }}\n')
        (self.game / "src" / "sim.cpp").write_text(
            "namespace sim { int value() { return 5; } }\n")
        (self.game / "src" / "plain.cpp").write_text(
            "#define PLAIN_IMPLEMENTATION 1\n"
            "namespace plain { int value() { return 7; } }\n")
        (self.game / "src" / "main.cpp").write_text(
            "#include <cstdio>\n"
            + "".join(f"namespace {n} {{ int value(); }}\n"
                      for n in ("hud", "settings", "menu", "map", "sim",
                                "plain"))
            + "int main() { std::printf(\"%d\\n\", hud::value() + "
              "settings::value() + menu::value() + map::value() + "
              "sim::value() + plain::value()); }\n")
        (self.game / "Makefile").write_text(
            "AH_BACKEND := none\n"
            "AH_PCH := 0\n"
            "AH_IMPL :=\n"
            "AH_SRCS := src/main.cpp src/hud.cpp src/settings.cpp "
            "src/menu.cpp src/map.cpp\n"
            "AH_ECS_SRCS := src/sim.cpp\n"
            "AH_NO_PCH_SRCS := src/plain.cpp\n"
            "AH_BUILD_DIR ?= build\n"
            f"include {ROOT}/tools/afterhours.mk\n\n"
            "$(AH_BUILD_DIR)/game: $(AH_OBJECTS)\n"
            "\t$(CXX) $^ -o $@\n")

    def make(self, *args):
        env = dict(os.environ)
        # Boulder's default CLT SDK cannot link; CI sets no SDKROOT and its
        # own SDK is fine. Whatever the caller exported is passed through.
        return subprocess.run(["make", "-C", str(self.game), *args],
                              capture_output=True, text=True, env=env)

    def build(self, *args):
        done = self.make(*args, "build/game")
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        out = subprocess.run([str(self.game / "build" / "game")],
                             capture_output=True, text=True)
        return done, out.stdout.strip()

class MakeGlueTests(GameCase):

    def test_dev_is_loose_and_unity_has_no_dev_spelling(self):
        _done, answer = self.build()
        self.assertEqual(answer, "30")
        self.assertFalse((self.game / "build" / "unity").exists())
        for spelling in ("AH_UNITY=1", "AH_UNITY=dev", "AH_UNITY=true"):
            with self.subTest(spelling=spelling):
                done = self.make(spelling, "ah-print")
                self.assertNotEqual(done.returncode, 0)
                self.assertIn("edit-loop loss", done.stdout + done.stderr)

    def test_ci_groups_by_profile_and_plain_stays_out(self):
        _done, answer = self.build("AH_UNITY=ci", "AH_UNITY_SIZE=2")
        self.assertEqual(answer, "30")
        unity = sorted(p.name for p in
                       (self.game / "build" / "unity").glob("*.cpp"))
        self.assertEqual(unity, ["ecs-0.cpp", "ui-0.cpp", "ui-1.cpp",
                                 "ui-2.cpp"])
        text = "".join(p.read_text() for p in
                       (self.game / "build" / "unity").glob("*.cpp"))
        self.assertNotIn("plain.cpp", text)
        self.assertTrue((self.game / "build" / "obj" / "src"
                         / "plain.o").is_file())

    def test_an_excluded_source_keeps_its_own_object(self):
        _done, answer = self.build(
            "AH_UNITY=release", "AH_UNITY_SIZE=8",
            "AH_UNITY_EXCLUDE=src/menu.cpp")
        self.assertEqual(answer, "30")
        group = (self.game / "build" / "unity" / "ui-0.cpp").read_text()
        self.assertNotIn("menu.cpp", group)
        self.assertTrue((self.game / "build" / "obj" / "src"
                         / "menu.o").is_file())

    def test_touching_one_screen_rebuilds_only_its_group(self):
        self.build("AH_UNITY=ci", "AH_UNITY_SIZE=2")
        hud = self.game / "src" / "hud.cpp"
        hud.write_text(hud.read_text() + "// edit\n")
        # The make macOS ships reads timestamps in seconds.
        later = hud.stat().st_mtime + 2
        os.utime(hud, (later, later))
        done = self.make("AH_UNITY=ci", "AH_UNITY_SIZE=2", "-n", "build/game")
        self.assertIn("unity/ui-0.cpp", done.stdout)
        self.assertNotIn("unity/ui-1.cpp", done.stdout)
        self.assertNotIn("unity/ecs-0.cpp", done.stdout)


@unittest.skipUnless(subprocess.run(
    ["sh", "-c", "command -v zig"], capture_output=True).returncode == 0,
    "needs zig")
class ZigGlueTests(GameCase):
    # The same tiny game, because the two kinds of glue make the same
    # promises and only one of them is exercised by the fixture in CI.

    def test_zig_groups_and_excludes(self):
        (self.game / "afterhours").symlink_to(ROOT)
        (self.game / "build.zig").write_text(
            'const std = @import("std");\n'
            'const ah = @import("afterhours/tools/afterhours.zig");\n'
            'pub fn build(b: *std.Build) void {\n'
            '    const exe = b.addExecutable(.{ .name = "game", '
            '.root_module = b.createModule(.{'
            ' .target = b.standardTargetOptions(.{}),'
            ' .optimize = b.standardOptimizeOption(.{}),'
            ' .link_libcpp = true }) });\n'
            '    ah.add(b, exe, .{ .root = "afterhours", .backend = .none,'
            ' .pch = false,'
            ' .ui_sources = &.{ "src/main.cpp", "src/hud.cpp",'
            ' "src/settings.cpp", "src/menu.cpp", "src/map.cpp" },'
            ' .ecs_sources = &.{"src/sim.cpp"},'
            ' .plain_sources = &.{"src/plain.cpp"},'
            ' .impl = .{ .files = false }, .unity = .ci, .unity_size = 2,'
            ' .unity_exclude = &.{"src/menu.cpp"} });\n'
            '    b.installArtifact(exe);\n}\n')
        done = subprocess.run(["zig", "build"], cwd=self.game,
                              capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        out = subprocess.run([str(self.game / "zig-out" / "bin" / "game")],
                             capture_output=True, text=True)
        self.assertEqual(out.stdout.strip(), "30")
        unity = self.game / "build" / "afterhours" / "unity"
        self.assertEqual(sorted(p.name for p in unity.glob("*.cpp")),
                         ["ecs-0.cpp", "ui-0.cpp", "ui-1.cpp"])
        self.assertNotIn("menu.cpp",
                         "".join(p.read_text() for p in unity.glob("*.cpp")))


if __name__ == "__main__":
    unittest.main()
