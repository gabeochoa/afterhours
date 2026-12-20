#!/usr/bin/env python3
"""Tests for ah_compile.py's decision, which is the part that can be wrong
silently. Compiling is clang's job and is exercised by the suites.
Run: python3 -m unittest test_ah_compile (in tools/).
"""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import ah_compile  # noqa: E402

FLAGS = ["-std=c++20", "-g", "-isystem", "vendor"]


class CommandTests(unittest.TestCase):

    def test_ccache_is_part_of_the_compiler(self):
        compiler, rest = ah_compile.split_command(
            ["ccache", "clang++", "-std=c++20", "-c", "x.cpp", "-o", "x.o"])
        self.assertEqual(compiler, ["ccache", "clang++"])
        self.assertEqual(ah_compile.parse(rest)["source"], "x.cpp")

    def test_language_and_depfile_are_not_configuration(self):
        parsed = ah_compile.parse(
            ["-std=c++20", "-x", "objective-c++", "-MD", "-MP", "-MF",
             "x.o.d", "-c", "x.cpp", "-o", "x.o"])
        self.assertEqual(parsed["language"], "objective-c++")
        self.assertEqual(parsed["flags"], ["-std=c++20", "-MD", "-MP"])

    def test_fixture_paths_do_not_hash_a_private_pch(self):
        flags = ah_compile.pch_flags(
            ["-std=c++20", '-DAFTERHOURS_TEST_FIXTURES="/tmp/fixtures"',
             "-DAFTERHOURS_ENABLE_E2E_TESTING",
             '-DAFTERHOURS_ROBOTO_FONT_PATH="/tmp/font.ttf"'], {})
        self.assertFalse(any("FIXTURES" in f for f in flags))
        self.assertTrue(any("E2E" in f for f in flags))
        self.assertTrue(any("ROBOTO" in f for f in flags))

    def test_a_dev_undefine_survives_define_sorting(self):
        flags = ah_compile.pch_flags(
            ["-std=c++20", "-O2", "-DNDEBUG", "-O1", "-UNDEBUG",
             "-USOMETHING_PREDEFINED"], {})
        self.assertNotIn("-DNDEBUG=1", flags)
        self.assertIn("-UNDEBUG", flags)
        self.assertIn("-USOMETHING_PREDEFINED", flags)
        self.assertLess(flags.index("-O2"), flags.index("-O1"))

    def test_duplicate_include_dirs_collapse(self):
        with tempfile.TemporaryDirectory() as directory:
            flags = ah_compile.pch_flags(
                ["-isystem", directory, "-isystem", directory + "/"], {})
            self.assertEqual(flags.count("-isystem"), 1)


class DecideTests(unittest.TestCase):

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)

    def decide(self, text, flags=None, name="x_test.cpp", **kwargs):
        path = self.root / name
        path.write_text(text)
        return ah_compile.decide(path, FLAGS + (flags or []), **kwargs)

    def test_harness_defaults_to_none_and_full_ui(self):
        (self.root / "ui_test_harness.h").write_text(
            "#if !defined(AFTER_HOURS_USE_RAYLIB) && "
            "!defined(AFTER_HOURS_USE_NONE)\n"
            "#define AFTER_HOURS_USE_NONE 1\n#endif\n"
            "#define FMT_HEADER_ONLY\n")
        decision = self.decide('#include "ui_test_harness.h"\n')
        self.assertEqual((decision["backend"], decision["profile"]),
                         ("none", "ui"))
        self.assertTrue(decision["harness"])

    def test_flags_beat_the_harness_default(self):
        (self.root / "ui_test_harness.h").write_text(
            "#if !defined(AFTER_HOURS_USE_RAYLIB) && "
            "!defined(AFTER_HOURS_USE_NONE)\n"
            "#define AFTER_HOURS_USE_NONE 1\n#endif\n"
            "#define FMT_HEADER_ONLY\n")
        decision = self.decide('#include "ui_test_harness.h"\n',
                               ["-DAFTER_HOURS_USE_RAYLIB"])
        self.assertEqual(decision["backend"], "raylib")

    def test_source_backend_and_config_default(self):
        none = self.decide("#define AFTER_HOURS_USE_NONE\n"
                           "#include <afterhours/ah.h>\n")
        self.assertEqual((none["backend"], none["profile"]), ("none", "ecs"))
        plain = self.decide("#include <afterhours/ah.h>\n", name="y.cpp")
        self.assertEqual(plain["backend"], "raylib")

    def test_autolayout_gets_ecs_not_the_whole_ui(self):
        decision = self.decide(
            "#include <afterhours/ah.h>\n"
            "#include <afterhours/src/plugins/autolayout.h>\n")
        self.assertEqual(decision["profile"], "ecs")

    def test_e2e_is_promoted_to_the_command_line(self):
        decision = self.decide(
            "#define AFTER_HOURS_ENABLE_E2E_TESTING\n"
            "#include <afterhours/src/plugins/ui.h>\n")
        self.assertEqual(decision["profile"], "ui")
        self.assertIn("AFTER_HOURS_ENABLE_E2E_TESTING", decision["added"])

    def test_logging_implementations_and_pedantic_stay_plain(self):
        for text, flags in (
                ("#define AFTER_HOURS_REPLACE_LOGGING\n"
                 "#include <afterhours/ah.h>\n", []),
                ("#define AFTERHOURS_STB_IMAGE_IMPLEMENTATION\n"
                 "#include <afterhours/ah.h>\n", []),
                ("#include <afterhours/ah.h>\n", ["-Werror=pedantic"]),
                ("#include <afterhours/ah.h>\n", ["-O3"]),
                ("#include <afterhours/ah.h>\n", ["-D__EMSCRIPTEN__"])):
            decision = self.decide(text, flags)
            self.assertIsNone(decision["profile"], text + str(flags))
            self.assertTrue(decision["reason"])

    def test_example_helper_sections_are_the_defines(self):
        (self.root / "example_helper.h").write_text(
            '#include "../ah.h"\n#ifdef AFTER_HOURS_EXAMPLE_UI\n'
            '#include "../src/plugins/ui.h"\n#endif\n')
        pure = self.decide('#include "example_helper.h"\n')
        self.assertEqual(pure["profile"], "ecs")
        ui = self.decide("#define AFTER_HOURS_EXAMPLE_UI\n"
                         '#include "example_helper.h"\n', name="ui.cpp")
        self.assertEqual(ui["profile"], "ui")

    def test_an_optimised_game_can_ask_for_the_pch_back(self):
        # The web is -O2 everywhere, which is a game and not a benchmark
        # singleton. A dev profile's -O1 after the copied -O2 wins too.
        web = self.decide("#include <afterhours/src/plugins/ui.h>\n",
                          ["-O2"], allow_optimised=True)
        self.assertEqual(web["profile"], "ui")
        dev = self.decide("#include <afterhours/src/plugins/ui.h>\n",
                          ["-O2", "-O1"], name="dev.cpp")
        self.assertEqual(dev["profile"], "ui")

    def test_no_afterhours_no_pch(self):
        decision = self.decide("#include <cstdio>\nint main() {}\n")
        self.assertIsNone(decision["profile"])


if __name__ == "__main__":
    unittest.main()
