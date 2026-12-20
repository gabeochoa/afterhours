#!/usr/bin/env python3
"""Compile one translation unit, with a PCH when one is honest.

tools/afterhours.mk can ask a game which profile each source wants. This
repo cannot: tests/Makefile has a few hundred targets whose configuration
lives in target-specific flags, in the source file, in a harness header
that defaults the backend, and in src/config.h defaulting it again. Plain
test flags hide three backends. Writing that matrix out a second time in
make would give two places to be wrong, so the makefiles keep owning the
flags and this wrapper reads the compile it was actually handed:

    python3 tools/ah_compile.py --pch-dir output/pch -- \\
        clang++ -std=c++20 -g -MD -MP -MF x.o.d -c tests/x.cpp -o x.o

It decides the backend from the flags, the source and the harness, in that
order; the profile from what the file includes; and whether a PCH may be
used at all from tools/ah_pch.py's check. Anything it cannot prove compiles
plain, unchanged, which is the point: an optimised benchmark, a pedantic
-Werror test that exists to parse the headers, a web-simulation file, an
STB implementation and replaced logging all keep their old compile exactly.

Profiles are conservative on purpose. The UI profile goes to files that
include the UI (the test harness, ui.h, or the example helper's UI
section), graphics to files that include graphics.h, ECS to files that
include ah.h. A file that includes autolayout and ah.h gets the ECS PCH and
parses autolayout itself, rather than being handed menus, theme I/O and
whatever symbols come with them.

--allow-optimised is for a build that is optimised everywhere, which is
the web: an -O2 benchmark singleton is not worth a PCH, and an -O2 game is
exactly the clean build one is for.

--shared is for implementation objects several parallel makes may want at
once, which is how the catalog runs: locked, freshness decided inside the
lock from the depfile, and renamed into place so no link reads half an
object. --explain prints the decision as JSON and compiles nothing.
"""

from __future__ import annotations

import argparse
import fcntl
import json
import os
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ah_pch  # noqa: E402

ROOT = ah_pch.ROOT
SOURCE_SUFFIXES = {".cpp", ".cc", ".mm", ".c", ".m"}

# Per-target data, not library configuration. Left in, each of these would
# hash a private 110 MB PCH for one test that happens to know where its
# fixtures are. A list rather than "any quoted define", because
# AFTERHOURS_ROBOTO_FONT_PATH is a quoted define the library does read.
DATA_DEFINES = {
    "AFTERHOURS_TEST_FIXTURES", "AFTERHOURS_MODEL_FIXTURE",
    "AFTERHOURS_MODELS_DIR", "SCRIPT_PATH", "MODEL_PATH", "MODELS_DIR",
    "FONT_DIR", "FONT_PATH", "IMAGE_PATH", "WEB_METAL_AUDIT_PATH",
}

# The one in-source toggle common enough to be worth a configuration of its
# own: fourteen harness tests and the catalog's e2e examples. Profiling,
# single-collection and debug-text-overflow are one or two files each, where
# building a PCH costs about what it saves, so they compile plain.
PROMOTED = {"AFTER_HOURS_ENABLE_E2E_TESTING"}

# Compiles that must stay exactly as they were.
def plain_reason(flags: list[str], defines: dict[str, str],
                 allow_optimised: bool = False) -> str | None:
    if any(flag.startswith("-Werror") for flag in flags):
        return "a -Werror test exists to parse the headers"
    # The last -O wins, which is how a dev web profile puts -O1 after the
    # -O2 a game copied into its flag list years ago.
    optimisation = [f for f in flags if f.startswith("-O")]
    if not allow_optimised and optimisation \
            and optimisation[-1] in ("-O2", "-O3", "-Os", "-O4"):
        return "an optimised singleton, not the edit loop"
    if "__EMSCRIPTEN__" in defines:
        return "a web simulation, not a native configuration"
    if "-fblocks" in flags:
        return "one file with its own language flags"
    return None


def split_command(command: list[str]) -> tuple[list[str], list[str]]:
    """Compiler words, then everything else. `ccache clang++` is two."""
    at = 0
    while at < len(command) and not command[at].startswith("-") \
            and Path(command[at]).suffix not in SOURCE_SUFFIXES:
        at += 1
    if at == 0:
        raise ValueError("no compiler before the flags")
    return command[:at], command[at:]


def parse(arguments: list[str]) -> dict:
    """Source, output, language and the flags that are configuration."""
    source = None
    output = None
    language = None
    flags: list[str] = []
    i = 0
    while i < len(arguments):
        word = arguments[i]
        if word == "-c":
            i += 1
            continue
        if word == "-o":
            output = arguments[i + 1]
            i += 2
            continue
        if word == "-x":
            language = arguments[i + 1]
            i += 2
            continue
        if word in ("-MF", "-MT", "-MQ", "-MJ"):
            i += 2
            continue
        if word in ah_pch.KEPT_WITH_ARGUMENT:
            flags += [word, arguments[i + 1]]
            i += 2
            continue
        if word.startswith("-"):
            flags.append(word)
            i += 1
            continue
        if Path(word).suffix in SOURCE_SUFFIXES and source is None:
            source = word
            i += 1
            continue
        raise ValueError(f"cannot tell what {word!r} is in this compile")
    if source is None or output is None:
        raise ValueError("one source and one -o, please")
    return {"source": source, "output": output, "language": language,
            "flags": flags}


def local_files(path: Path, seen: set[Path] | None = None) -> list[Path]:
    """The file and the quoted includes outside src/ and vendor/."""
    seen = set() if seen is None else seen
    path = path.resolve()
    if path in seen or not path.is_file():
        return []
    seen.add(path)
    files = [path]
    for _number, line in ah_pch.logical_lines(path.read_text(errors="replace")):
        included = re.match(r'\s*#\s*include\s*"([^"]+)"', line)
        if not included:
            continue
        target = (path.parent / included.group(1)).resolve()
        if any(target == base or base in target.parents
               for base in (ROOT / "src", ROOT / "vendor")):
            continue
        files += local_files(target, seen)
    return files


def includes_of(files: list[Path]) -> list[str]:
    names = []
    for path in files:
        # Their includes are conditional sections, decided by the defines
        # in decide(): reading example_helper.h literally gives a pure ECS
        # example the full UI.
        if path.name in ("example_helper.h", "ui_test_harness.h"):
            continue
        for _number, line in ah_pch.logical_lines(
                path.read_text(errors="replace")):
            included = re.match(r'\s*#\s*include\s*[<"]([^>"]+)[>"]', line)
            if included:
                names.append(included.group(1))
    return names


def source_defines(path: Path) -> dict[str, str]:
    """Defines in one file, guarded or not, first spelling wins."""
    defines: dict[str, str] = {}
    for _number, line in ah_pch.logical_lines(path.read_text(errors="replace")):
        named = re.match(
            r"\s*#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)(\([^)]*\))?\s*(.*)$",
            line)
        if named:
            name, _parameters, value = named.groups()
            defines.setdefault(name, " ".join(value.split()))
    return defines


def decide(source: Path, flags: list[str],
           allow_optimised: bool = False) -> dict:
    """Backend, profile, added defines and why not, from one real compile."""
    defines = ah_pch.defines_from(flags)
    reason = plain_reason(flags, defines, allow_optimised)
    files = local_files(source)
    names = [path.name for path in files]
    includes = includes_of(files)
    mine = source_defines(source)
    harness = "ui_test_harness.h" in names
    helper = "example_helper.h" in names

    def included(*endings: str) -> bool:
        return any(name == ending or name.endswith("/" + ending)
                   for name in includes for ending in endings)

    if harness or included("plugins/ui.h") \
            or (helper and "AFTER_HOURS_EXAMPLE_UI" in mine):
        profile = "ui"
    elif included("src/graphics.h", "graphics.h") or (
            helper and {"AFTER_HOURS_EXAMPLE_GRAPHICS",
                        "AFTER_HOURS_EXAMPLE_TEST_INPUT"} & set(mine)):
        profile = "graphics"
    elif included("ah.h", "src/ecs.h") or helper:
        profile = "ecs"
    else:
        profile = None
        reason = reason or "includes no profile this can prove"

    # Flags, then the source, then the harness, then src/config.h.
    backend = None
    added: dict[str, str] = {}
    for name, spellings in ah_pch.BACKEND_SPELLINGS.items():
        if spellings & set(defines):
            backend = name
    if backend is None:
        for path in files:
            for name, spellings in ah_pch.BACKEND_SPELLINGS.items():
                here = source_defines(path)
                found = spellings & set(here)
                if found and path.name != "ui_test_harness.h":
                    backend = name
                    spelling = sorted(found)[0]
                    value = here[spelling]
                    # A guarded `#define X 1` is a default, not a spelling
                    # worth a private PCH: the command line says it empty
                    # and the guard skips the rest.
                    text = path.read_text(errors="replace")
                    if re.search(r"#\s*ifndef\s+" + spelling +
                                 r"|!\s*defined\s*\(?\s*" + spelling, text):
                        value = ""
                    added[spelling] = value
                    break
            if backend:
                break
    if backend is None:
        backend = "none" if harness else "raylib"
        added[ah_pch.BACKEND_DEFINES[backend]] = ""
    if profile == "graphics" and backend in ah_pch.NO_GRAPHICS_BACKENDS:
        profile = None
        reason = reason or f"graphics.h on the {backend} backend"

    if "FMT_HEADER_ONLY" not in defines:
        # Nothing in this repo links a fmt library, so header-only is the
        # only linkage that can work, and the harness already defines it.
        # Empty, so a source that defines it empty does not warn.
        added["FMT_HEADER_ONLY"] = ""
    for name in PROMOTED & set(mine):
        if name not in defines:
            added[name] = mine[name]

    if profile and not reason:
        problems = ah_pch.source_problems(source, {**defines, **added})
        if problems:
            reason = problems[0]
    return {"backend": backend, "profile": profile if not reason else None,
            "wanted": profile, "added": added, "harness": harness,
            "reason": reason, "files": [str(p) for p in files]}


def pch_flags(flags: list[str], added: dict[str, str]) -> list[str]:
    """Configuration only: no fixture paths, no duplicate include dirs.

    Catalog leaves spell the brew include twice and the repo root four ways.
    Resolving and de-duplicating is the difference between four PCHs and
    eleven. Include dirs inside the repo are dropped apart from vendor and
    the pinned afterhours symlink: the profile headers cannot need a test's
    helper directory, and -I../examples should not hash a private PCH.
    """
    def needed(path: str) -> bool:
        here = Path(path)
        return ROOT not in here.parents and here != ROOT or \
            here.name == ".afh-include" or ROOT / "vendor" in \
            (here, *here.parents)
    out: list[str] = []
    seen: set[tuple[str, str]] = set()
    i = 0
    while i < len(flags):
        flag = flags[i]
        if flag in ("-isystem", "-I", "-iquote", "-idirafter", "-F",
                    "-iframework"):
            path = str(Path(flags[i + 1]).resolve())
            if needed(path) and (flag, path) not in seen:
                seen.add((flag, path))
                out += [flag, path]
            i += 2
            continue
        if re.match(r"^-(I|F).+", flag):
            kind, path = flag[:2], str(Path(flag[2:]).resolve())
            if needed(path) and (kind, path) not in seen:
                seen.add((kind, path))
                out.append(kind + path)
            i += 1
            continue
        if flag in ah_pch.KEPT_WITH_ARGUMENT:
            if flag != "-D" or flags[i + 1].split("=")[0] not in DATA_DEFINES:
                out += [flag, flags[i + 1]]
            i += 2
            continue
        if flag.startswith("-D") and flag[2:].split("=")[0] in DATA_DEFINES:
            i += 1
            continue
        if flag in ah_pch.DROPPED:
            i += 1
            continue
        out.append(flag)
        i += 1
    # Defines sorted at the end, wherever the makefile or this wrapper put
    # them: a promoted E2E and a target-specific E2E are one configuration,
    # not two PCHs that differ by argument order. Undefines are applied in
    # order first, because sorting -DNDEBUG after a dev profile's -UNDEBUG
    # builds a PCH clang then refuses to use with the original flags.
    defines = {}
    undefines = set()
    rest = []
    i = 0
    while i < len(out):
        if out[i] == "-D":
            name, _sep, value = out[i + 1].partition("=")
            defines[name] = value if _sep else "1"
            undefines.discard(name)
            i += 2
        elif out[i].startswith("-D"):
            name, _sep, value = out[i][2:].partition("=")
            defines[name] = value if _sep else "1"
            undefines.discard(name)
            i += 1
        elif out[i] == "-U" or out[i].startswith("-U"):
            name = out[i + 1] if out[i] == "-U" else out[i][2:]
            defines.pop(name, None)
            undefines.add(name)
            i += 2 if out[i] == "-U" else 1
        else:
            rest.append(out[i])
            i += 1
    defines.update(added)
    return rest + [f"-U{name}" for name in sorted(undefines - set(defines))] \
        + [f"-D{name}={value}" for name, value in sorted(defines.items())]


def build_pch(args: argparse.Namespace, compiler: list[str], parsed: dict,
              decision: dict) -> Path:
    # ccache caches the files that include a PCH; the PCH itself is locked,
    # depfile-checked and built by the compiler it is for.
    if Path(compiler[0]).name == "ccache" and len(compiler) > 1:
        compiler = compiler[1:]
    flags = pch_flags(parsed["flags"], decision["added"])
    after = []
    if decision["harness"]:
        harness = next(Path(p) for p in decision["files"]
                       if Path(p).name == "ui_test_harness.h")
        flags += ["-I", str(harness.parent)]
        after = ["ui_test_harness.h"]
    namespace = argparse.Namespace(
        out=args.pch_dir, backend=decision["backend"],
        profile=decision["profile"], cxx=" ".join(compiler),
        language=parsed["language"] or (
            "objective-c++" if parsed["source"].endswith(".mm") else "c++"), include_before=[],
        include_after=after, no_warm=False, force=False)
    configuration = ah_pch.configuration_flags(
        decision["backend"], ah_pch.normalize_flags(flags))
    header = ah_pch.generated_header(decision["profile"],
                                     decision["backend"], [], after, True)
    version = ah_pch.compiler_version(compiler)
    path = ah_pch.pch_path(namespace, configuration, header, version)
    if args.explain:
        return path
    # ah_pch.build prints the path; a compile recipe should not.
    import contextlib
    import io
    with contextlib.redirect_stdout(io.StringIO()):
        code = ah_pch.build(namespace, configuration, header, path)
    if code != 0:
        raise SystemExit(code)
    return path


def is_fresh(output: Path, depends: list[str]) -> bool:
    if not output.is_file() or output.stat().st_size == 0:
        return False
    dependencies = ah_pch.depfile_dependencies(Path(str(output) + ".d"))
    if not dependencies:
        return False
    built = output.stat().st_mtime_ns
    for dependency in dependencies + [Path(d) for d in depends] \
            + [Path(__file__).resolve()]:
        try:
            if dependency.stat().st_mtime_ns > built:
                return False
        except OSError:
            return False
    return True


def run_shared(command: list[str], parsed: dict, depends: list[str]) -> int:
    output = Path(parsed["output"])
    output.parent.mkdir(parents=True, exist_ok=True)
    with open(str(output) + ".lock", "w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if is_fresh(output, depends + [parsed["source"]]):
            return 0
        temporary = output.with_name(f"{output.name}.tmp.{os.getpid()}")
        rewritten = []
        i = 0
        while i < len(command):
            if command[i] == "-o":
                rewritten += ["-o", str(temporary)]
                i += 2
            elif command[i] == "-MF":
                rewritten += ["-MF", str(temporary) + ".d",
                              "-MT", str(output)]
                i += 2
            else:
                rewritten.append(command[i])
                i += 1
        done = subprocess.run(rewritten)
        if done.returncode != 0:
            temporary.unlink(missing_ok=True)
            Path(str(temporary) + ".d").unlink(missing_ok=True)
            return done.returncode
        if Path(str(temporary) + ".d").is_file():
            os.replace(str(temporary) + ".d", str(output) + ".d")
        os.replace(temporary, output)
        return 0


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--pch-dir", default="output/pch")
    parser.add_argument("--no-pch", action="store_true")
    parser.add_argument("--allow-optimised", action="store_true",
                        help="a build that is optimised everywhere, "
                             "like the web, still gets a PCH")
    parser.add_argument("--shared", action="store_true",
                        help="locked, atomic, freshness inside the lock")
    parser.add_argument("--depends", action="append", default=[],
                        metavar="FILE")
    parser.add_argument("--explain", action="store_true")
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args(argv)
    command = args.command[1:] if args.command[:1] == ["--"] else args.command
    try:
        compiler, arguments = split_command(command)
        parsed = parse(arguments)
    except (ValueError, IndexError) as error:
        print(f"ah_compile.py: {error}", file=sys.stderr)
        return 2

    source = Path(parsed["source"])
    off = args.no_pch or os.environ.get("AH_PCH") == "0" \
        or source.suffix in (".c", ".m")
    decision = {"backend": None, "profile": None, "wanted": None,
                "added": {}, "harness": False,
                "reason": "PCH off" if off else None, "files": []}
    if not off:
        decision = decide(source, parsed["flags"], args.allow_optimised)
    pch = None
    if decision["profile"]:
        try:
            pch = build_pch(args, compiler, parsed, decision)
        except ValueError as error:
            decision["reason"] = str(error)
            decision["profile"] = None
    if args.explain:
        print(json.dumps({**decision, "source": parsed["source"],
                          "output": parsed["output"],
                          "language": parsed["language"],
                          "pch": str(pch) if pch else None}, sort_keys=True))
        return 0
    if os.environ.get("AH_PCH_VERBOSE"):
        print(f"ah_compile: {parsed['source']}: "
              f"{decision['profile'] or 'plain'} "
              f"({decision['reason'] or decision['backend']})",
              file=sys.stderr)

    if pch is not None:
        added = [f"-D{name}={value}"
                 for name, value in sorted(decision["added"].items())]
        at = command.index(parsed["source"])
        command = command[:at] + added + ["-include-pch", str(pch)] \
            + command[at:]
    Path(parsed["output"]).parent.mkdir(parents=True, exist_ok=True)
    if args.shared:
        return run_shared(command, parsed, args.depends)
    return subprocess.run(command).returncode


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
