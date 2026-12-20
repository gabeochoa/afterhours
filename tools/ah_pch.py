#!/usr/bin/env python3
"""Generate a per-configuration clang PCH for afterhours.

The PCH is generated, never shipped. A prebuilt one cannot be honest here:
backend, component limits, host types, logging mode, E2E, compiler, SDK,
standard library and raylib all change what the headers mean, and clang
rejects or (worse) misreads a PCH built for another configuration. So the
file name carries a hash of everything the caller says the configuration is,
the build is locked and atomic so parallel makes can share a directory, and
a depfile beside it says which headers it was built from.

    python3 tools/ah_pch.py build --out build/pch --backend raylib -- \\
        -std=c++20 -O0 -g '-DFMT_HEADER_ONLY=' \\
        -isystem vendor -isystem "$BREW/include" -I"$RAYLIB/include"
    # prints build/pch/ui-raylib-<hash>.pch; compile game files with
    # the same flags plus -include-pch <that path>

`path` prints the same name without building, for makefiles that need the
target name before the recipe runs. `check` answers whether one source file
may use a PCH at all: a file that defines configuration macros in the source
(the backend, REPLACE_LOGGING, an STB implementation, ...) would have those
macros silently pre-empted by headers the PCH already parsed, so it must
either move the defines to the command line or compile without a PCH.

Clang-shaped on purpose. Apple clang, upstream clang and `zig c++` work;
GCC precompiled headers and MSVC /Yc are different mechanisms with different
rules, and this script refuses them instead of pretending. See
docs/build-speed.md for the limits.
"""

from __future__ import annotations

import argparse
import fcntl
import hashlib
import json
import os
import re
import shlex
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

BACKEND_DEFINES = {
    "raylib": "AFTER_HOURS_USE_RAYLIB",
    "sokol": "AFTER_HOURS_USE_SOKOL",
    "none": "AFTER_HOURS_USE_NONE",
    "psx": "AFTER_HOURS_USE_PSX",
}

# Spellings src/config.h accepts for one backend. A caller that already said
# AFTER_HOURS_USE_VULKAN is building the sokol family and must not also be
# handed AFTER_HOURS_USE_SOKOL as if that settled the API.
BACKEND_SPELLINGS = {
    "raylib": {"AFTER_HOURS_USE_RAYLIB"},
    "sokol": {"AFTER_HOURS_USE_SOKOL", "AFTER_HOURS_USE_METAL",
              "AFTER_HOURS_USE_VULKAN"},
    "none": {"AFTER_HOURS_USE_NONE"},
    "psx": {"AFTER_HOURS_USE_PSX"},
}

PROFILE_INCLUDES = {
    "ecs": ["afterhours/ah.h"],
    "graphics": ["afterhours/ah.h", "afterhours/src/graphics.h"],
    "ui": ["afterhours/ah.h", "afterhours/src/graphics.h",
           "afterhours/src/plugins/ui.h"],
}

# graphics.h says so itself: none and psx have no graphics API, and it
# #errors. Their UI is the UI without it, which is what the test harness
# has always compiled.
NO_GRAPHICS_BACKENDS = {"none", "psx"}

# The measured part. Including the UI parses it; this also instantiates the
# DefaultAction setup and both render bridges, which is what main() and most
# screens would otherwise instantiate again in every translation unit. A
# game with its own action enum still gets the parse, and instantiates its
# own enum as before.
WARM_UI = """
namespace ah_pch_warm {
inline void warm_default_action(afterhours::SystemManager &systems) {
  afterhours::ui::setup_with_resolution<>(systems, {1280, 720});
  afterhours::ui::register_render_systems<afterhours::ui::DefaultAction>(
      systems);
  afterhours::ui::register_batched_render_systems<
      afterhours::ui::DefaultAction>(systems);
}
} // namespace ah_pch_warm
"""

LANGUAGES = {
    "c++": "c++-header",
    "objective-c++": "objective-c++-header",
}

# Flags that describe where one compile writes, not what the code means.
# Makefiles hold one flag list for every compile, so these are dropped from
# the configuration rather than refused.
DROPPED_WITH_ARGUMENT = {"-o", "-MF", "-MT", "-MQ", "-MJ"}
DROPPED = {"-c", "-MD", "-MMD", "-MP", "-M", "-MM", "-MG", "-S", "-E",
           "-fpch-instantiate-templates", "-fno-pch-timestamp"}
KEPT_WITH_ARGUMENT = {"-isystem", "-I", "-D", "-U", "-include", "-isysroot",
                      "-target", "--target", "-arch", "-Xclang",
                      "-Xpreprocessor", "-imacros", "-iquote", "-idirafter",
                      "-iframework", "-F", "-std", "--sysroot",
                      "-resource-dir"}

RELEVANT_ENV = ("SDKROOT", "MACOSX_DEPLOYMENT_TARGET", "CPATH",
                "CPLUS_INCLUDE_PATH", "C_INCLUDE_PATH")

# Macros that change what the headers in a profile mean. Deliberately a
# pattern, not the list in src/config.h today: a new AFTER_HOURS_ toggle
# should fail safe (no PCH for files that define it in the source) instead
# of silently compiling the old meaning.
CONFIG_MACRO = re.compile(
    r"^(AFTER_?HOURS_|FMT_|SOKOL_|STB_|FONTSTASH_|DR_MP3_|PLATFORM_|"
    r"RAYLIB_|GL_SILENCE_|__EMSCRIPTEN__$|NDEBUG$)")
HOST_TYPE_MACROS = {
    "Vector2Type", "Vector3Type", "Vector4Type", "MatrixType",
    "RectangleType", "TextureType", "ColorType", "FontType",
    "BoundingBoxType", "MeshType",
}
# Dead legacy gates (nothing in src/ reads them) and the example-helper
# sections, which gate a header that is not in any profile. A caller who
# puts example_helper.h in --include-after changes that and should put the
# section defines on the command line too.
SAFE_MACROS = {
    "AFTER_HOURS_IMM_UI", "AFTER_HOURS_SYSTEM", "AFTER_HOURS_ENTITY_HELPER",
    "AFTER_HOURS_ENTITY_QUERY",
}
SAFE_MACRO_PREFIX = "AFTER_HOURS_EXAMPLE_"
# Never safe from the source, even when the command line agrees: replaced
# logging needs the host log_* macros visible inside the library headers,
# and an implementation macro turns one translation unit's definitions into
# every translation unit's.
ALWAYS_REFUSED = {
    "AFTER_HOURS_REPLACE_LOGGING", "AFTER_HOURS_REPLACE_VALIDATE",
    "SOKOL_IMPL", "log_trace", "log_info", "log_warn", "log_error",
    "log_once_per",
}


def fail(message: str) -> int:
    print(f"ah_pch.py: {message}", file=sys.stderr)
    return 2


def normalize_flags(flags: list[str]) -> list[str]:
    """Compile flags minus output and depfile spelling, order preserved."""
    if flags and flags[0] == "--":
        flags = flags[1:]
    out: list[str] = []
    i = 0
    while i < len(flags):
        flag = flags[i]
        if flag in DROPPED or flag.startswith("-fpch-"):
            i += 1
            continue
        if flag in DROPPED_WITH_ARGUMENT:
            i += 2
            continue
        if any(flag.startswith(d) and flag != d
               for d in ("-MF", "-MT", "-MQ", "-MJ")):
            i += 1
            continue
        if flag.startswith("-include-pch"):
            raise ValueError("-include-pch is what this script produces, "
                             "not an input flag")
        if flag == "-x":
            raise ValueError("pass --language instead of -x")
        if flag in KEPT_WITH_ARGUMENT:
            if i + 1 >= len(flags):
                raise ValueError(f"{flag} needs an argument")
            out += [flag, flags[i + 1]]
            i += 2
            continue
        if not flag.startswith("-"):
            raise ValueError(f"unexpected argument {flag!r}: flags only, "
                             "no source or object files")
        out.append(flag)
        i += 1
    return out


def defines_from(flags: list[str]) -> dict[str, str]:
    """Command-line -D values. `-DX` is 1 and `-DX=` is empty, as in clang."""
    defines: dict[str, str] = {}
    i = 0
    while i < len(flags):
        flag = flags[i]
        if flag == "-D" and i + 1 < len(flags):
            spec = flags[i + 1]
            i += 1
        elif flag.startswith("-D") and len(flag) > 2:
            spec = flag[2:]
        elif flag == "-U" and i + 1 < len(flags):
            defines.pop(flags[i + 1], None)
            i += 2
            continue
        elif flag.startswith("-U") and len(flag) > 2:
            defines.pop(flag[2:], None)
            i += 1
            continue
        else:
            i += 1
            continue
        name, sep, value = spec.partition("=")
        defines[name] = value if sep else "1"
        i += 1
    return defines


def configuration_flags(backend: str, flags: list[str]) -> list[str]:
    """Caller flags plus the backend define, refusing a second backend."""
    defines = defines_from(flags)
    present = {name for spellings in BACKEND_SPELLINGS.values()
               for name in spellings if name in defines}
    mine = BACKEND_SPELLINGS[backend]
    if present - mine:
        raise ValueError(
            f"--backend {backend} but the flags define "
            f"{', '.join(sorted(present - mine))}")
    if present & mine:
        return flags
    # Empty, not 1: sources and src/config.h mostly test defined(), and an
    # unguarded `#define AFTER_HOURS_USE_NONE` in a consumer then redefines
    # the macro identically instead of warning on every file.
    return flags + [f"-D{BACKEND_DEFINES[backend]}="]


def generated_header(profile: str, backend: str, before: list[str],
                     after: list[str], warm: bool) -> str:
    includes = PROFILE_INCLUDES[profile]
    if backend in NO_GRAPHICS_BACKENDS:
        if profile == "graphics":
            raise ValueError(
                f"the {backend} backend has no graphics API, so it has no "
                "graphics profile; use ecs or ui")
        includes = [name for name in includes
                    if name != "afterhours/src/graphics.h"]
    lines = ["// Generated by tools/ah_pch.py. Do not edit; the file name",
             "// beside this one hashes the configuration that produced it.",
             "#pragma once", ""]
    lines += [f'#include "{name}"' for name in before]
    lines += [f"#include <{name}>" for name in includes]
    lines += [f'#include "{name}"' for name in after]
    text = "\n".join(lines) + "\n"
    if warm and profile == "ui":
        text += WARM_UI
    return text


def compiler_version(cxx: list[str]) -> str:
    try:
        done = subprocess.run(cxx + ["--version"], capture_output=True,
                              text=True, timeout=30)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise ValueError(f"cannot run {' '.join(cxx)} --version: {error}")
    version = (done.stdout or done.stderr).strip()
    if done.returncode != 0 or "clang" not in version.lower():
        first = version.splitlines()[:1]
        raise ValueError(
            f"{' '.join(cxx)} is not a clang ({first}). "
            "This PCH is clang-shaped: Apple clang, upstream clang and "
            "zig c++ work; GCC and MSVC need their own mechanism")
    return version


def pch_path(args: argparse.Namespace, flags: list[str], header: str,
             version: str) -> Path:
    material = {
        "root": str(ROOT),
        "profile": args.profile,
        "backend": args.backend,
        "language": args.language,
        "cxx": args.cxx,
        "compiler": version,
        "flags": flags,
        "header": header,
        "env": {name: os.environ.get(name) for name in RELEVANT_ENV},
    }
    digest = hashlib.sha256(
        json.dumps(material, sort_keys=True).encode()).hexdigest()[:12]
    return Path(args.out) / f"{args.profile}-{args.backend}-{digest}.pch"


def depfile_dependencies(depfile: Path) -> list[Path] | None:
    if not depfile.is_file():
        return None
    text = depfile.read_text(errors="replace").replace("\\\n", " ")
    # The first rule only. -MP follows it with a phony target per header,
    # and reading those as dependencies makes every file look missing and
    # every PCH look stale, which is how this was found. Escaped spaces and
    # hashes are the only quoting make depfiles have.
    first = next((line for line in text.splitlines() if ":" in line), "")
    _, sep, rest = first.partition(":")
    if not sep:
        return None
    names = re.findall(r"(?:\\ |\\#|[^\s])+", rest)
    return [Path(name.replace("\\ ", " ").replace("\\#", "#"))
            for name in names if name != "\\"]


def is_fresh(pch: Path, header_path: Path) -> bool:
    if not pch.is_file() or pch.stat().st_size == 0:
        return False
    dependencies = depfile_dependencies(Path(str(pch) + ".d"))
    if not dependencies:
        return False
    built = pch.stat().st_mtime_ns
    for dependency in dependencies + [header_path, Path(__file__).resolve()]:
        try:
            if dependency.stat().st_mtime_ns > built:
                return False
        except OSError:
            return False
    return True


def write_if_changed(path: Path, text: str) -> None:
    if path.is_file() and path.read_text() == text:
        return
    temporary = path.with_name(f"{path.name}.tmp.{os.getpid()}")
    temporary.write_text(text)
    os.replace(temporary, path)


def pin_include(out: Path) -> Path:
    include_root = out / ".include"
    include_root.mkdir(parents=True, exist_ok=True)
    link = include_root / "afterhours"
    if link.is_symlink() and Path(os.readlink(link)) == ROOT:
        return include_root
    # Two profiles in one parallel make reach here together, and unlink then
    # symlink is how one of them used to die with FileExistsError. A private
    # link renamed over the top has no moment where the name is wrong.
    temporary = include_root / f".afterhours.tmp.{os.getpid()}"
    temporary.unlink(missing_ok=True)
    temporary.symlink_to(ROOT, target_is_directory=True)
    os.replace(temporary, link)
    return include_root


def build(args: argparse.Namespace, flags: list[str], header: str,
          pch: Path) -> int:
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    # <afterhours/...> must name this checkout even when the directory is
    # not called afterhours. The caller's own include path comes first in
    # the flags and wins; this is the fallback that makes the script usable
    # on its own. (It is not part of the hash: it always points at ROOT,
    # which is.)
    include_root = pin_include(out)

    header_path = pch.with_suffix(".h")
    # Catalog examples and test makes run in parallel processes against one
    # output directory, so the lock is a file, not a make jobserver promise.
    with open(str(pch) + ".lock", "w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        write_if_changed(header_path, header)
        if not args.force and is_fresh(pch, header_path):
            print(pch)
            return 0
        temporary = pch.with_name(f"{pch.name}.tmp.{os.getpid()}")
        temporary_dep = Path(str(temporary) + ".d")
        command = shlex.split(args.cxx) + flags + [
            "-isystem", str(include_root),
            "-fpch-instantiate-templates",
            # Reproducible, and the spelling ccache needs before it will
            # cache a translation unit that includes this. Apple clang only
            # accepts it as a cc1 flag.
            "-Xclang", "-fno-pch-timestamp",
            "-MD", "-MP", "-MF", str(temporary_dep), "-MT", str(pch),
            "-x", LANGUAGES[args.language], str(header_path),
            "-o", str(temporary),
        ]
        done = subprocess.run(command)
        if done.returncode != 0:
            temporary.unlink(missing_ok=True)
            temporary_dep.unlink(missing_ok=True)
            return done.returncode
        # Depfile first, PCH last: a reader that sees the new PCH by rename
        # always sees a complete file, never a truncated one.
        os.replace(temporary_dep, Path(str(pch) + ".d"))
        os.replace(temporary, pch)
    print(pch)
    return 0


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/",
                  lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def logical_lines(text: str) -> list[tuple[int, str]]:
    lines: list[tuple[int, str]] = []
    pending = ""
    start = 1
    for number, line in enumerate(strip_comments(text).splitlines(), 1):
        if not pending:
            start = number
        if line.rstrip().endswith("\\"):
            pending += line.rstrip()[:-1] + " "
            continue
        lines.append((start, pending + line))
        pending = ""
    if pending:
        lines.append((start, pending))
    return lines


def branch_is_dead(conditions: list[str], defines: dict[str, str]) -> bool:
    """Only the shape the tree uses, not a preprocessor.

    A conjunction that requires !defined(X) for an X on the command line
    cannot run: that is ui_test_harness.h defaulting to the none backend,
    and image_test.cpp picking none only when nobody picked anything.
    Anything with || or a comparison is left alone and fails safe.
    """
    for condition in conditions:
        if "||" in condition:
            continue
        required_absent = re.findall(
            r"!\s*defined\s*\(?\s*([A-Za-z_][A-Za-z0-9_]*)", condition)
        if any(name in defines for name in required_absent):
            return True
    return False


def source_problems(path: Path, defines: dict[str, str],
                    seen: set[Path] | None = None) -> list[str]:
    """Why this file may not use a PCH built with these command-line defines.

    Follows quoted includes outside src/ and vendor/, because a wrapper
    test that includes another .cpp, or a harness header, is where the
    defines actually live. Library headers are not scanned: they are what
    the PCH is.
    """
    seen = set() if seen is None else seen
    path = path.resolve()
    if path in seen:
        return []
    seen.add(path)
    try:
        text = path.read_text(errors="replace")
    except OSError as error:
        return [f"{path}: cannot read ({error})"]

    problems: list[str] = []
    conditions: list[str] = []
    for number, line in logical_lines(text):
        directive = re.match(r"\s*#\s*(\w+)\s*(.*)$", line)
        if not directive:
            continue
        kind, rest = directive.groups()
        if kind in ("if", "ifdef", "ifndef"):
            if kind == "ifdef":
                rest = f"defined({rest.strip()})"
            elif kind == "ifndef":
                rest = f"!defined({rest.strip()})"
            conditions.append(rest)
            continue
        if kind in ("else", "elif"):
            # The dead-branch proof does not survive negation.
            if conditions:
                conditions[-1] = "<else>"
            continue
        if kind == "endif":
            if conditions:
                conditions.pop()
            continue
        if kind == "include":
            quoted = re.match(r'"([^"]+)"', rest.strip())
            if quoted:
                included = (path.parent / quoted.group(1)).resolve()
                inside_library = any(
                    included == base or base in included.parents
                    for base in (ROOT / "src", ROOT / "vendor"))
                if included.is_file() and not inside_library \
                        and included != ROOT / "ah.h":
                    problems += source_problems(included, defines, seen)
            continue
        if kind not in ("define", "undef"):
            continue
        named = re.match(r"([A-Za-z_][A-Za-z0-9_]*)(\([^)]*\))?\s*(.*)$",
                         rest.strip())
        if not named:
            continue
        name, _parameters, value = named.groups()
        value = " ".join(value.split())
        if name in SAFE_MACROS or name.startswith(SAFE_MACRO_PREFIX):
            continue
        if not (CONFIG_MACRO.match(name) or name in HOST_TYPE_MACROS
                or name in ALWAYS_REFUSED):
            continue
        where = f"{path}:{number}: #{kind} {name}"
        if branch_is_dead(conditions, defines):
            continue
        elif name in ALWAYS_REFUSED or name.endswith("_IMPLEMENTATION"):
            problems.append(
                f"{where} must be seen by the library headers themselves")
        elif kind == "undef":
            problems.append(f"{where} changes headers the PCH already parsed")
        elif defines.get(name) == value:
            continue
        elif name in defines:
            problems.append(
                f"{where} is {value!r} here and {defines[name]!r} on the "
                "command line")
        else:
            problems.append(
                f"{where} is configuration the PCH was not built with; "
                "move it to the command line or compile without a PCH")
    return problems


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands = parser.add_subparsers(dest="command", required=True)
    for name in ("build", "path"):
        sub = commands.add_parser(name)
        sub.add_argument("--out", required=True, help="PCH directory")
        sub.add_argument("--backend", choices=sorted(BACKEND_DEFINES),
                         default="raylib")
        sub.add_argument("--profile", choices=sorted(PROFILE_INCLUDES),
                         default="ui")
        sub.add_argument("--cxx", default="clang++",
                         help='compiler, may be several words ("zig c++")')
        sub.add_argument("--language", choices=sorted(LANGUAGES),
                         default="c++")
        sub.add_argument("--include-before", action="append", default=[],
                         metavar="HEADER",
                         help="config header, before afterhours")
        sub.add_argument("--include-after", action="append", default=[],
                         metavar="HEADER",
                         help="extra header, after the profile")
        sub.add_argument("--no-warm", action="store_true",
                         help="parse only, no DefaultAction instantiation")
        if name == "build":
            sub.add_argument("--force", action="store_true")
        sub.add_argument("flags", nargs=argparse.REMAINDER,
                         help="-- then the consumer compile flags")
    check = commands.add_parser("check")
    check.add_argument("source", nargs="+",
                       help="sources, then -- and the consumer compile flags")

    # `check a.cpp -- -D..`: argparse eats the -- and then cannot tell a
    # flag from a file, so that one command is split by hand first.
    checked_flags: list[str] = []
    if argv[:1] == ["check"] and "--" in argv:
        at = argv.index("--")
        argv, checked_flags = argv[:at], argv[at + 1:]
    args = parser.parse_args(argv)
    try:
        if args.command == "check":
            sources, raw = args.source, checked_flags
            defines = defines_from(normalize_flags(raw))
            problems = [problem for source in sources
                        for problem in source_problems(Path(source), defines)]
            for problem in problems:
                print(problem)
            return 1 if problems else 0

        flags = configuration_flags(args.backend,
                                    normalize_flags(args.flags))
        header = generated_header(args.profile, args.backend,
                                  args.include_before,
                                  args.include_after, not args.no_warm)
        version = compiler_version(shlex.split(args.cxx))
        pch = pch_path(args, flags, header, version)
        if args.command == "path":
            print(pch)
            return 0
        return build(args, flags, header, pch)
    except ValueError as error:
        return fail(str(error))


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
