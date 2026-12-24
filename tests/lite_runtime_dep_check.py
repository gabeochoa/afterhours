#!/usr/bin/env python3
"""Dependency audit, not grep; --self-test is negative control."""

import argparse
import pathlib
import re
import subprocess
import sys
import tempfile

BANNED = {
    "filesystem",
    "format",
    "fstream",
    "sstream",
    "iostream",
    "istream",
    "ostream",
    "regex",
    "iomanip",
    "print",
    "chrono",
    "thread",
    "future",
    "httplib.h",
    "magic_enum.hpp",
}

ROOT = pathlib.Path(__file__).resolve().parent.parent


def dependencies(path):
    text = pathlib.Path(path).read_text()
    # Continuations, then escaped spaces in checkout paths.
    text = text.replace("\\\n", " ").replace("\\ ", "\0")
    found = []
    for token in text.split():
        token = token.replace("\0", " ")
        if token.endswith(":") and not token[1:3] == ":\\":
            token = token[:-1]
        if token:
            found.append(token)
    return found


def banned_in(path):
    found = dependencies(path)
    if len(found) < 50 or not any("/src/" in dep or dep.startswith("src/")
                                  for dep in found):
        return [f"{path}: {len(found)} dependencies and no library source, "
                "so this audit would prove nothing"]
    bad = []
    for dep in found:
        name = pathlib.PurePosixPath(dep.replace("\\", "/")).name
        if name in BANNED or "/fmt/" in dep.replace("\\", "/"):
            bad.append(f"{path}: {dep}")
    return bad


def enumerators(source, enum):
    text = (ROOT / source).read_text()
    start = re.search(rf"enum (?:struct|class) {enum}\b", text).start()
    body = text[text.index("{", start) + 1:text.index("};", start)]
    body = re.sub(r"//[^\n]*", "", body)
    return [name.strip().split("=")[0].strip()
            for name in body.split(",") if name.strip()]


def table_entries(source, enum):
    text = (ROOT / source).read_text()
    return re.findall(rf"\{{(?:\w+::)?{enum}::(\w+),", text)


def table_problems():
    problems = []
    for source, enum in [
        ("src/plugins/ui/context.h", "DefaultAction"),
        ("src/plugins/ui/theme.h", "Usage"),
        ("src/plugins/language.h", "Language"),
        ("src/plugins/ui/theme.h", "ClickActivationMode"),
        ("src/plugins/ui/theme.h", "HighlightMode"),
        ("src/plugins/ui/accessibility.h", "AccessibleRole"),
    ]:
        declared = enumerators(source, enum)
        tabled = table_entries(source, enum)
        # AccessibleRole table is second spelling of some roles.
        if sorted(set(tabled)) != sorted(declared):
            problems.append(
                f"{source}: {enum} is {declared} and its table holds "
                f"{sorted(set(tabled))}")
    motion = (ROOT / "src/plugins/ui_motion.h").read_text()
    counted = int(re.search(r"kMotionProperties = (\d+)", motion).group(1))
    if counted != len(enumerators("src/plugins/ui_motion.h", "MotionProperty")):
        problems.append("src/plugins/ui_motion.h: kMotionProperties is not "
                        "the number of motion properties")
    return problems


def compiles(cxx, source, extra=()):
    with tempfile.TemporaryDirectory() as tmp:
        unit = pathlib.Path(tmp) / "probe.cpp"
        unit.write_text(source)
        result = subprocess.run(
            [cxx, "-std=c++20", "-DAFTER_HOURS_LITE_RUNTIME",
             f"-I{ROOT}", "-c", str(unit), "-o", str(pathlib.Path(tmp) / "p.o"),
             *extra],
            capture_output=True, text=True)
        return result.returncode == 0, result.stderr


def self_test(cxx):
    problems = table_problems()
    with tempfile.TemporaryDirectory() as tmp:
        tmp = pathlib.Path(tmp)
        banned_unit = tmp / "banned.cpp"
        banned_unit.write_text(
            '#include <filesystem>\n#include "src/format_text.h"\n'
            "int main() { return 0; }\n")
        dep = tmp / "banned.d"
        result = subprocess.run(
            [cxx, "-std=c++20", f"-I{ROOT}", "-MD", "-MF", str(dep),
             "-c", str(banned_unit), "-o", str(tmp / "banned.o")],
            capture_output=True, text=True)
        if result.returncode != 0:
            problems.append(f"the banned probe did not compile: {result.stderr}")
        elif not banned_in(dep):
            problems.append("a unit including <filesystem> passed the audit")
        empty = tmp / "empty.d"
        empty.write_text("nothing:\n")
        if not banned_in(empty):
            problems.append("an empty dependency file passed the audit")

    header = '#include "src/format_text.h"\nusing namespace afterhours;\n'
    good, why = compiles(
        cxx, header + 'std::string f() { return format_text("{:05.2f} {}", '
                      '1.5f, 3); }\n')
    if not good:
        problems.append(f"a good format string was refused: {why}")
    # Last two: named outside formatter, not spelled wrongly.
    for label, body in [
        ("a missing argument", 'format_text("{} {}", 1)'),
        ("mixed indexes", 'format_text("{} {0}", 1)'),
        ("a spec a string cannot take", 'format_text("{:d}", "hi")'),
        ("precision on an integer", 'format_text("{:.5d}", 1)'),
        ("an unformattable type", 'format_text("{}", std::pair{1, 2})'),
        ("a single brace", 'format_text("{", 1)'),
        ("locale", 'format_text("{:L}", 1)'),
        ("alternate float", 'format_text("{:#g}", 1.0)'),
    ]:
        ok, _ = compiles(
            cxx, header + "#include <utility>\n"
            f"std::string f() {{ return {body}; }}\n")
        if ok:
            problems.append(f"the checked formatter accepted {label}")
    return problems


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--cxx", default="clang++")
    parser.add_argument("deps", nargs="*")
    args = parser.parse_args()

    problems = self_test(args.cxx) if args.self_test else []
    for dep in args.deps:
        problems += banned_in(dep)
    if not args.self_test and not args.deps:
        problems.append("no dependency files named")
    for problem in problems:
        print(f"lite runtime audit: {problem}", file=sys.stderr)
    if problems:
        return 1
    if args.deps:
        total = sum(len(set(dependencies(dep))) for dep in args.deps)
        print(f"lite runtime audit ok: {len(args.deps)} units, "
              f"{total} dependencies, none banned")
    return 0


if __name__ == "__main__":
    sys.exit(main())
