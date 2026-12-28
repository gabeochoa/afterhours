#!/usr/bin/env python3
"""Tests for ah_pch.py's configuration and eligibility rules.

No compiler runs here on purpose: what breaks silently is not clang, it is
a configuration that hashes to the wrong file or a source file whose defines
a PCH would pre-empt. The compile itself is exercised by building the test
suite and the catalog.
Run: python3 -m unittest test_ah_pch (in tools/).
"""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
import unittest
from argparse import Namespace
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))

import ah_pch  # noqa: E402


class FlagTests(unittest.TestCase):

    def test_output_and_depfile_flags_are_not_configuration(self):
        flags = ah_pch.normalize_flags(
            ["--", "-std=c++20", "-MD", "-MP", "-MF", "x.d", "-MTx.o",
             "-c", "-o", "x.o", "-isystem", "vendor", "-g"])
        self.assertEqual(flags,
                         ["-std=c++20", "-isystem", "vendor", "-g"])

    def test_source_files_are_refused(self):
        with self.assertRaises(ValueError):
            ah_pch.normalize_flags(["-std=c++20", "main.cpp"])

    def test_an_existing_pch_is_refused(self):
        with self.assertRaises(ValueError):
            ah_pch.normalize_flags(["-include-pch", "old.pch"])

    def test_define_spellings_match_clang(self):
        defines = ah_pch.defines_from(
            ["-DA", "-DB=", "-DC=3", "-D", "E=4", "-UA"])
        self.assertEqual(defines, {"B": "", "C": "3", "E": "4"})

    def test_backend_define_is_added_empty(self):
        flags = ah_pch.configuration_flags("none", ["-std=c++20"])
        self.assertIn("-DAFTER_HOURS_USE_NONE=", flags)

    def test_a_second_backend_is_refused(self):
        with self.assertRaises(ValueError):
            ah_pch.configuration_flags(
                "none", ["-DAFTER_HOURS_USE_RAYLIB="])

    def test_vulkan_is_already_the_sokol_family(self):
        flags = ah_pch.configuration_flags(
            "sokol", ["-DAFTER_HOURS_USE_VULKAN="])
        self.assertEqual(flags, ["-DAFTER_HOURS_USE_VULKAN="])


class HeaderTests(unittest.TestCase):

    def test_ui_profile_warms_default_action(self):
        header = ah_pch.generated_header("ui", "raylib", [], [], warm=True)
        self.assertIn("src/plugins/ui.h", header)
        self.assertIn("setup_with_resolution", header)
        self.assertIn("register_batched_render_systems", header)

    def test_ecs_profile_stays_ecs_and_unwarmed(self):
        header = ah_pch.generated_header("ecs", "raylib", [], [], warm=True)
        self.assertNotIn("graphics.h", header)
        self.assertNotIn("ah_pch_warm", header)

    def test_none_ui_has_no_graphics_header(self):
        header = ah_pch.generated_header("ui", "none", [], [], warm=True)
        self.assertNotIn("src/graphics.h", header)
        self.assertIn("src/plugins/ui.h", header)
        with self.assertRaises(ValueError):
            ah_pch.generated_header("graphics", "none", [], [], warm=False)

    def test_config_header_comes_first_and_extras_last(self):
        header = ah_pch.generated_header(
            "ui", "raylib", ["game_config.h"], ["ui_test_harness.h"], warm=False)
        self.assertLess(header.index("game_config.h"),
                        header.index("afterhours/ah.h"))
        self.assertLess(header.index("src/plugins/ui.h"),
                        header.index("ui_test_harness.h"))


class PathTests(unittest.TestCase):

    def args(self, **extra):
        values = dict(out="/tmp/pch", profile="ui", backend="none",
                      language="c++", cxx="clang++")
        values.update(extra)
        return Namespace(**values)

    def test_configuration_changes_the_name(self):
        header = ah_pch.generated_header("ui", "raylib", [], [], warm=True)
        base = ah_pch.pch_path(self.args(), ["-std=c++20"], header, "clang 1")
        cases = [
            ah_pch.pch_path(self.args(),
                            ["-std=c++20", "-DAFTER_HOURS_MAX_COMPONENTS=192"],
                            header, "clang 1"),
            ah_pch.pch_path(self.args(), ["-std=c++20", "-gmodules"],
                            header, "clang 1"),
            ah_pch.pch_path(self.args(language="objective-c++"),
                            ["-std=c++20"], header, "clang 1"),
            ah_pch.pch_path(self.args(), ["-std=c++20"], header, "clang 2"),
            ah_pch.pch_path(self.args(), ["-std=c++23"], header, "clang 1"),
        ]
        self.assertEqual(len({base, *cases}), 6)

    def test_sdk_changes_the_name(self):
        # The SDK changes the target triple a PCH is compiled for, and clang
        # rejects the old one. Measured on this machine, where the default
        # SDK and Xcode's disagree.
        header = ah_pch.generated_header("ecs", "raylib", [], [], warm=False)
        with mock.patch.dict(os.environ, {"SDKROOT": "/one.sdk"}):
            one = ah_pch.pch_path(self.args(), [], header, "clang")
        with mock.patch.dict(os.environ, {"SDKROOT": "/two.sdk"}):
            two = ah_pch.pch_path(self.args(), [], header, "clang")
        self.assertNotEqual(one, two)

    def test_non_clang_is_refused_by_name(self):
        with tempfile.TemporaryDirectory() as directory:
            fake = Path(directory) / "g++"
            fake.write_text("#!/bin/sh\necho 'g++ (GCC) 14.1'\n")
            fake.chmod(0o755)
            with self.assertRaises(ValueError) as caught:
                ah_pch.compiler_version([str(fake)])
            self.assertIn("clang-shaped", str(caught.exception))


class CheckTests(unittest.TestCase):

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)

    def problems(self, text, defines=None, name="screen.cpp"):
        path = self.root / name
        path.write_text(text)
        return ah_pch.source_problems(path, defines or {})

    def test_plain_screen_is_eligible(self):
        self.assertEqual(self.problems(
            "#include <afterhours/src/plugins/ui.h>\n"
            "#define CHECK(x) (x)\n"), [])

    def test_source_backend_must_move_to_the_command_line(self):
        problems = self.problems("#define AFTER_HOURS_USE_NONE\n")
        self.assertEqual(len(problems), 1)
        self.assertIn("move it to the command line", problems[0])

    def test_identical_command_line_define_is_fine(self):
        self.assertEqual(
            self.problems("#define AFTER_HOURS_USE_NONE\n"
                          "#define FMT_HEADER_ONLY\n",
                          {"AFTER_HOURS_USE_NONE": "",
                           "FMT_HEADER_ONLY": ""}), [])

    def test_same_macro_different_value_is_not(self):
        problems = self.problems(
            "#define AFTER_HOURS_MAX_COMPONENTS 192\n",
            {"AFTER_HOURS_MAX_COMPONENTS": "256"})
        self.assertEqual(len(problems), 1)
        self.assertIn("192", problems[0])

    def test_harness_default_backend_is_a_dead_branch(self):
        text = ("#if !defined(AFTER_HOURS_USE_RAYLIB) && \\\n"
                "    !defined(AFTER_HOURS_USE_NONE)\n"
                "#define AFTER_HOURS_USE_NONE 1\n"
                "#endif\n")
        self.assertEqual(self.problems(text,
                                       {"AFTER_HOURS_USE_RAYLIB": ""}), [])
        self.assertEqual(self.problems(text,
                                       {"AFTER_HOURS_USE_NONE": ""}), [])
        self.assertEqual(len(self.problems(text)), 1)

    def test_replaced_logging_and_implementations_never(self):
        for macro in ("AFTER_HOURS_REPLACE_LOGGING",
                      "AFTERHOURS_STB_IMAGE_IMPLEMENTATION",
                      "FONTSTASH_IMPLEMENTATION"):
            problems = self.problems(f"#define {macro}\n", {macro: ""})
            self.assertEqual(len(problems), 1, macro)

    def test_host_types_and_undef(self):
        self.assertEqual(
            len(self.problems("#define RectangleType MyRect\n")), 1)
        self.assertEqual(
            len(self.problems("#undef AFTER_HOURS_USE_NONE\n",
                              {"AFTER_HOURS_USE_NONE": ""})), 1)

    def test_dead_gates_and_example_sections_are_safe(self):
        self.assertEqual(self.problems(
            "#define AFTER_HOURS_IMM_UI\n"
            "#define AFTER_HOURS_EXAMPLE_UI\n"), [])

    def test_wrapper_inherits_the_wrapped_files_defines(self):
        (self.root / "inner.cpp").write_text(
            "#define AFTER_HOURS_UI_SINGLE_COLLECTION\n")
        problems = self.problems('#include "inner.cpp"\n')
        self.assertEqual(len(problems), 1)
        self.assertIn("inner.cpp", problems[0])

    def test_comments_do_not_define_anything(self):
        self.assertEqual(self.problems(
            "// #define AFTER_HOURS_USE_NONE\n"
            "/*\n#define AFTER_HOURS_REPLACE_LOGGING\n*/\n"), [])


class DepfileTests(unittest.TestCase):

    def test_escaped_spaces_and_continuations(self):
        with tempfile.TemporaryDirectory() as directory:
            depfile = Path(directory) / "x.pch.d"
            depfile.write_text(
                "/tmp/x.pch: /tmp/x.h /with\\ space/ui.h \\\n"
                "  /tmp/ah.h\n"
                "\n/tmp/x.h:\n\n/tmp/ah.h:\n")
            self.assertEqual(
                ah_pch.depfile_dependencies(depfile),
                [Path("/tmp/x.h"), Path("/with space/ui.h"),
                 Path("/tmp/ah.h")])


class PinIncludeTests(unittest.TestCase):

    def test_two_profiles_in_one_parallel_make(self):
        with tempfile.TemporaryDirectory() as directory:
            code = ("import sys; sys.path.insert(0, %r); import ah_pch; "
                    "from pathlib import Path; "
                    "ah_pch.pin_include(Path(%r))"
                    % (str(Path(ah_pch.__file__).parent), directory))
            processes = [
                subprocess.Popen([sys.executable, "-c", code],
                                 stdout=subprocess.PIPE,
                                 stderr=subprocess.PIPE, text=True)
                for _ in range(8)]
            for process in processes:
                _out, err = process.communicate()
                self.assertEqual(process.returncode, 0, err)
            link = Path(directory) / ".include" / "afterhours"
            self.assertEqual(Path(os.readlink(link)), ah_pch.ROOT)


if __name__ == "__main__":
    unittest.main()
