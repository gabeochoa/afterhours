#!/usr/bin/env python3
"""Tests for ah_tests.py: the parts that can silently select too little.

A fake make -n, fake depfiles and fake test processes. The real manifest,
the real .d graph and real shards are exercised by running them.
Run: python3 -m unittest test_ah_tests (in tools/).
"""

from __future__ import annotations

import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))

import ah_tests  # noqa: E402


class SuiteCase(unittest.TestCase):

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name).resolve()
        (self.root / "tests").mkdir()
        (self.root / "output" / "obj").mkdir(parents=True)
        (self.root / "tests" / "ui_test_harness.h").write_text(
            "#pragma once\n")

    def source(self, name, text):
        (self.root / "tests" / name).write_text(text)

    def compile_line(self, source, output, flags=""):
        return (f"python3 {self.root}/tools/ah_compile.py --pch-dir "
                f"{self.root}/output/pch -- clang++ -std=c++20 -g {flags} "
                f"-MD -MP -MF {self.root}/output/obj/{output}.d "
                f"-c {source} -o {self.root}/output/obj/{output}")

    def link_line(self, name, *objects):
        objs = " ".join(f"{self.root}/output/obj/{o}" for o in objects)
        return f"clang++ {objs} -o {self.root}/output/{name}"

    def manifest(self):
        self.source("a_test.cpp", '#include "ui_test_harness.h"\n')
        self.source("b_test.cpp", "#include <afterhours/src/graphics.h>\n")
        self.source("c_test.cpp", "#include <afterhours/src/graphics.h>\n")
        self.source("d_test.cpp", "#include <afterhours/ah.h>\n")
        fixtures = self.root / "tests" / "fixtures"
        lines = [
            self.compile_line(
                "a_test.cpp", "a_test.o",
                f'-DAFTERHOURS_TEST_FIXTURES=\\"{fixtures}\\"'),
            self.compile_line("b_test.cpp", "b_test.o",
                              "-DAFTER_HOURS_USE_RAYLIB="),
            self.compile_line("c_test.cpp", "c_test.o",
                              "-DAFTER_HOURS_USE_SOKOL= -x objective-c++"),
            self.compile_line("d_test.cpp", "d_test.o", "-Wpedantic -Werror"),
            self.compile_line("../src/plugins/files.cpp", "files.o"),
            self.link_line("a_test", "a_test.o", "files.o"),
            self.link_line("b_test", "b_test.o", "files.o"),
            self.link_line("c_test", "c_test.o"),
            self.link_line("d_test", "d_test.o"),
        ]
        return ah_tests.parse_manifest("\n".join(lines), self.root)

    def depfile(self, suite, object_name, deps):
        output = next(o for o in suite.compiles if o.name == object_name)
        names = " ".join(str(self.root / d) if "/" in d else d for d in deps)
        Path(str(output) + ".d").write_text(f"{output}: {names}\n")

    def with_deps(self):
        suite = self.manifest()
        self.depfile(suite, "a_test.o",
                     ["a_test.cpp", "src/ui.h", "src/core.h"])
        self.depfile(suite, "b_test.o",
                     ["b_test.cpp", "src/graphics.h", "src/core.h"])
        self.depfile(suite, "c_test.o", ["c_test.cpp", "src/sokol.h"])
        self.depfile(suite, "d_test.o", ["d_test.cpp", "src/core.h"])
        self.depfile(suite, "files.o", ["src/plugins/files.cpp",
                                         "src/files.h"])
        return suite


class ManifestTests(SuiteCase):

    def test_backend_profile_and_shards_come_from_the_compile(self):
        suite = self.manifest()
        self.assertEqual(
            {n: (t.backend, t.profile, t.shard)
             for n, t in suite.tests.items()},
            {"a_test": ("none", "ui", "none-ui"),
             "b_test": ("raylib", "graphics", "raylib-graphics"),
             "c_test": ("sokol", "graphics", "sokol"),
             "d_test": ("raylib", "ecs", "outliers")})
        self.assertEqual(suite.tests["a_test"].data_paths,
                         [self.root / "tests" / "fixtures"])

    def test_an_object_no_test_owns_is_refused(self):
        suite_lines = self.compile_line("x.cpp", "probe.o")
        self.source("a_test.cpp", "#include <afterhours/ah.h>\n")
        text = "\n".join([
            self.compile_line("a_test.cpp", "a_test.o"), suite_lines,
            self.link_line("a_test", "a_test.o")])
        with self.assertRaisesRegex(ValueError, "EXTRA_OBJECTS"):
            ah_tests.parse_manifest(text, self.root)

    def test_a_large_group_splits_round_robin(self):
        tests = {}
        for i in range(120):
            name = f"t{i:03}_test"
            tests[name] = ah_tests.Test(
                name, self.root / "output" / name,
                self.root / "tests" / f"{name}.cpp", [], "none", "ui",
                False, "none-ui")
        ah_tests.assign_shards(tests)
        shards = {t.shard for t in tests.values()}
        self.assertEqual(shards, {"none-ui-1", "none-ui-2", "none-ui-3"})
        self.assertEqual(tests["t000_test"].shard, "none-ui-1")
        self.assertEqual(tests["t001_test"].shard, "none-ui-2")
        self.assertEqual(tests["t003_test"].shard, "none-ui-1")


class AffectedTests(SuiteCase):

    def names(self, selection):
        return [t.name for t in selection.tests]

    def test_missing_depfiles_fall_back_to_everything(self):
        selection = ah_tests.affected(self.manifest(), ["src/ui.h"])
        self.assertEqual(self.names(selection),
                         ["a_test", "b_test", "c_test", "d_test"])
        self.assertIn("depfiles missing", selection.fallback)

    def test_one_empty_depfile_is_still_everything(self):
        suite = self.with_deps()
        output = next(o for o in suite.compiles if o.name == "c_test.o")
        Path(str(output) + ".d").write_text("")
        self.assertIn("depfiles missing",
                      ah_tests.affected(suite, ["src/ui.h"]).fallback)

    def test_a_header_selects_its_dependents_only(self):
        suite = self.with_deps()
        selection = ah_tests.affected(suite, ["src/ui.h"])
        self.assertEqual(self.names(selection), ["a_test"])
        self.assertEqual(selection.reasons, {"a_test": ["src/ui.h"]})
        self.assertIsNone(selection.fallback)

    def test_a_shared_object_selects_every_consumer(self):
        selection = ah_tests.affected(self.with_deps(), ["src/files.h"])
        self.assertEqual(self.names(selection), ["a_test", "b_test"])

    def test_fixture_data_selects_the_test_that_named_it(self):
        selection = ah_tests.affected(
            self.with_deps(), ["tests/fixtures/Face.ttf"])
        self.assertEqual(self.names(selection), ["a_test"])

    def test_docs_and_unrelated_examples_select_nothing(self):
        selection = ah_tests.affected(
            self.with_deps(), ["docs/build-speed.md",
                               "examples/catalog/ui/hello/main.cpp",
                               "tests/check_test_hygiene.sh"])
        self.assertEqual(self.names(selection), [])
        self.assertIsNone(selection.fallback)

    def test_build_files_assets_and_unplaced_code_are_everything(self):
        suite = self.with_deps()
        for changed in ("tests/Makefile", "tools/ah_pch.py",
                        "src/assets/fonts/Roboto-Regular.ttf",
                        "resources/shaders/blur.fs", "src/new_widget.h",
                        "vendor/new.h", "ah.h"):
            with self.subTest(changed=changed):
                selection = ah_tests.affected(suite, [changed])
                self.assertEqual(len(selection.tests), 4)
                self.assertIsNotNone(selection.fallback)

    def test_the_pinned_include_symlink_maps_back_into_the_repo(self):
        name = str(self.root / "output" / ".afh-include" / "afterhours"
                   / "src" / "ui.h")
        self.assertEqual(ah_tests.repo_relative(self.root, name), "src/ui.h")
        self.assertIsNone(ah_tests.repo_relative(self.root, "/usr/include/x.h"))

    def test_changed_from_git_includes_the_working_tree(self):
        def git(*args):
            subprocess.run(["git", "-C", str(self.root), *args], check=True,
                           capture_output=True)
        git("init", "-q")
        git("config", "user.email", "t@example.com")
        git("config", "user.name", "t")
        (self.root / "src").mkdir()
        (self.root / "src" / "a.h").write_text("1\n")
        git("add", ".")
        git("commit", "-qm", "one")
        (self.root / "src" / "a.h").write_text("2\n")
        (self.root / "src" / "new.h").write_text("3\n")
        self.assertEqual(ah_tests.changed_from_git(self.root, "HEAD"),
                         ["src/a.h", "src/new.h"])


class RunnerTests(SuiteCase):

    def fake(self, name, script, backend="none", sources=()):
        binary = self.root / "output" / name
        binary.write_text("#!/bin/sh\n" + script + "\n")
        binary.chmod(0o755)
        return ah_tests.Test(
            name, binary, self.root / "tests" / f"{name}.cpp", [], backend,
            "plain", False, "g", local_sources=list(sources))

    def suite_of(self, *tests):
        return ah_tests.Suite(self.root, {t.name: t for t in tests}, {})

    def test_failure_and_timeout_are_reported_not_swallowed(self):
        bad = self.fake("bad_test", "echo why; exit 3")
        slow = self.fake("slow_test", "sleep 5")
        suite = self.suite_of(bad, slow)
        self.assertEqual(ah_tests.run_tests(suite, [bad], 1, 5, quiet=True),
                         1)
        result = ah_tests.run_one(suite, slow, timeout=0.1)
        self.assertEqual(result.code, 124)
        self.assertIn("TIMED OUT", result.output)

    def test_a_missing_binary_is_an_error_not_a_skip(self):
        test = ah_tests.Test("gone_test", self.root / "output" / "gone_test",
                             self.root / "tests" / "gone.cpp", [], "none",
                             "plain", False, "g")
        self.assertEqual(
            ah_tests.run_tests(self.suite_of(test), [test], 1, 5), 2)

    def test_each_test_gets_a_private_tmpdir(self):
        one = self.fake("one_test", 'test -d "$TMPDIR" && echo "$TMPDIR"')
        two = self.fake("two_test", 'echo "$TMPDIR"')
        suite = self.suite_of(one, two)
        self.assertNotEqual(ah_tests.run_one(suite, one, 5).output,
                            ah_tests.run_one(suite, two, 5).output)

    def test_sokol_and_shared_sources_never_overlap(self):
        shared = self.root / "tests" / "shared.cpp"
        tests = [
            self.fake("a_test", "true", backend="sokol"),
            self.fake("b_test", "true", backend="sokol"),
            self.fake("c_test", "true", sources=(shared,)),
            self.fake("d_test", "true", sources=(shared,)),
            self.fake("e_test", "true"),
        ]
        active: set[str] = set()
        overlaps = []
        lock = threading.Lock()

        def record(suite, test, timeout):
            with lock:
                if test.keys() & active:
                    overlaps.append(test.name)
                active.update(test.keys())
            time.sleep(0.05)
            with lock:
                active.difference_update(test.keys())
            return ah_tests.Result(test, 0, 0.05, "")

        with mock.patch.object(ah_tests, "run_one", record):
            code = ah_tests.run_tests(self.suite_of(*tests), tests, 4, 5,
                                      quiet=True)
        self.assertEqual((code, overlaps), (0, []))

    def test_dep_command_is_the_compile_as_a_preprocessor(self):
        compile = ah_tests.Compile(
            self.root / "output" / "obj" / "a.o",
            self.root / "tests" / "a.cpp",
            ["clang++", "-std=c++20", "-MD", "-MP", "-MF", "a.o.d",
             "-c", "a.cpp", "-o", "a.o"], [])
        command = ah_tests.dep_command(compile, Path("new.d"))
        self.assertNotIn("-c", command)
        self.assertNotIn("-MD", command)
        self.assertIn("-M", command)
        self.assertEqual(command[-2:], ["-MF", "new.d"])


if __name__ == "__main__":
    unittest.main()
