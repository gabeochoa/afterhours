#!/usr/bin/env python3
"""Hash the shared gameplay sources into a header both binaries bake in.

A client and a server that simulate the same rules have to agree on
which rules they built, and a hand-bumped version string only says so
when somebody remembers. This discovers the source set instead, follows
quoted includes and companion implementation files from entry points,
and hashes each root-relative path with its exact bytes:

    python3 tools/compat_hash.py --root . \\
        --entry src/systems/battle_registry.cpp \\
        --source src/components --ext .json \\
        --ignore-include 'raylib.h' \\
        --out src/generated/shared_code_hash.h

Run it on every build, before either binary compiles. The header is
rewritten only when the hash changes, so that costs a walk of the
sources and no recompiles. See docs/wire-versioning.md for the
handshake field and for when exact equality is too strict.
"""

from __future__ import annotations

import argparse
import fnmatch
import hashlib
import os
import re
import sys
from pathlib import Path

SOURCE_EXTS = {".h", ".hh", ".hpp", ".hxx", ".inc", ".inl",
               ".c", ".cc", ".cpp", ".cxx", ".m", ".mm"}
HEADER_EXTS = {".h", ".hh", ".hpp", ".hxx"}
IMPL_EXTS = (".cpp", ".cc", ".cxx", ".c", ".mm")
INCLUDE = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.MULTILINE)
CONSTANT = re.compile(r"[A-Z][A-Z0-9_]*$")


class CompatHashError(Exception):
    pass


def under_root(root: Path, path: Path, what: str) -> Path:
    resolved = path.resolve()
    if not resolved.is_relative_to(root):
        raise CompatHashError(f"{what} is outside --root: {path}")
    return resolved


def discover(root: Path, entries: list[str], sources: list[str],
             include_dirs: list[str], excludes: list[str],
             ignore_includes: list[str], extra_exts: set[str],
             companions: bool = True,
             generated: Path | None = None) -> list[Path]:
    root = root.resolve()
    if not root.is_dir():
        raise CompatHashError(f"--root is not a directory: {root}")
    search = [under_root(root, root / d, "--include-dir") for d in include_dirs]
    for d in search:
        if not d.is_dir():
            raise CompatHashError(f"--include-dir is not a directory: {d}")
    generated = generated.resolve() if generated else None

    def excluded(path: Path) -> bool:
        rel = path.relative_to(root).as_posix()
        return path == generated or any(fnmatch.fnmatch(rel, p)
                                        for p in excludes)

    found: set[Path] = set()
    followed: set[Path] = set()
    pending: list[Path] = []

    def add(path: Path, follow: bool) -> None:
        if excluded(path):
            return
        found.add(path)
        if follow and path not in followed:
            followed.add(path)
            pending.append(path)

    for name in entries:
        path = under_root(root, root / name, "--entry")
        if not path.is_file():
            raise CompatHashError(f"--entry does not exist: {name}")
        add(path, follow=True)
    for name in sources:
        path = under_root(root, root / name, "--source")
        if path.is_file():
            add(path, follow=False)
        elif path.is_dir():
            for child in sorted(path.rglob("*")):
                if child.is_file() and child.suffix in SOURCE_EXTS | extra_exts:
                    add(under_root(root, child, "--source"), follow=False)
        else:
            raise CompatHashError(f"--source does not exist: {name}")

    while pending:
        path = pending.pop()
        if companions and path.suffix in HEADER_EXTS:
            for ext in IMPL_EXTS:
                sibling = path.with_suffix(ext)
                if sibling.is_file():
                    add(under_root(root, sibling, "companion"), follow=True)
        if path.suffix not in SOURCE_EXTS:
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        # Every branch counts: a header only one platform includes still
        # changes what that platform simulates.
        for name in INCLUDE.findall(text):
            candidates = [path.parent / name, root / name]
            candidates += [d / name for d in search]
            target = next((c for c in candidates if c.is_file()), None)
            if target is None:
                if any(fnmatch.fnmatch(name, p) for p in ignore_includes):
                    continue
                raise CompatHashError(
                    f"{path.relative_to(root)} includes \"{name}\", which "
                    f"wasn't found; add --include-dir, or declare it "
                    f"external with --ignore-include '{name}'")
            add(under_root(root, target, f"include \"{name}\""), follow=True)
    if not found:
        raise CompatHashError(
            "no source files discovered; check --entry/--source/--exclude "
            "(hashing nothing would let any two builds agree)")
    return sorted(found, key=lambda p: p.relative_to(root).as_posix())


def hash_files(root: Path, files: list[Path]) -> str:
    root = root.resolve()
    digest = hashlib.sha256(b"afterhours-compat-hash-v1\0")
    for path in sorted(files, key=lambda p: p.relative_to(root).as_posix()):
        data = path.read_bytes()
        digest.update(path.relative_to(root).as_posix().encode("utf-8"))
        digest.update(b"\0")
        digest.update(len(data).to_bytes(8, "big"))
        digest.update(data)
    return digest.hexdigest()


def render_header(name: str, digest: str, count: int) -> str:
    return ("#pragma once\n\n"
            "// Generated by tools/compat_hash.py; don't edit.\n"
            f'inline constexpr const char *{name} = "{digest}";\n'
            f"inline constexpr int {name}_FILES = {count};\n")


def write_if_changed(path: Path, text: str) -> bool:
    try:
        if path.read_text(encoding="utf-8") == text:
            return False
    except OSError:
        pass
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(f"{path.name}.tmp{os.getpid()}")
    tmp.write_text(text, encoding="utf-8")
    tmp.replace(path)
    return True


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        prog="compat_hash",
        description="Hash shared gameplay sources for a version handshake.")
    parser.add_argument("--root", default=".",
                        help="paths are hashed relative to this (default .)")
    parser.add_argument("--entry", action="append", default=[],
                        help="file whose quoted includes and companions join "
                             "the set (repeatable)")
    parser.add_argument("--source", action="append", default=[],
                        help="file, or directory walked for sources "
                             "(repeatable)")
    parser.add_argument("--include-dir", action="append", default=[],
                        help="extra directory for quoted includes")
    parser.add_argument("--exclude", action="append", default=[],
                        help="root-relative glob to leave out (repeatable)")
    parser.add_argument("--ignore-include", action="append", default=[],
                        help="quoted include that's external on purpose "
                             "(repeatable, globs work)")
    parser.add_argument("--ext", action="append", default=[],
                        help="extra extension for --source directories, "
                             "such as .json")
    parser.add_argument("--no-companions", action="store_true",
                        help="don't pull a header's .cpp in beside it")
    parser.add_argument("--out", help="generated header to write, relative to --root")
    parser.add_argument("--name", default="SHARED_CODE_HASH",
                        help="constant name (default SHARED_CODE_HASH)")
    parser.add_argument("--list", action="store_true",
                        help="print the discovered files")
    parser.add_argument("--check", action="store_true",
                        help="fail instead of writing when --out is stale")
    args = parser.parse_args(argv)
    if not args.entry and not args.source:
        parser.error("give --entry or --source")
    if not CONSTANT.match(args.name):
        parser.error("--name should be an ALL_CAPS constant")
    if args.check and not args.out:
        parser.error("--check needs --out")
    root = Path(args.root).resolve()
    out = (root / args.out) if args.out and not Path(args.out).is_absolute() \
        else Path(args.out) if args.out else None
    exts = {e if e.startswith(".") else f".{e}" for e in args.ext}
    try:
        files = discover(root, args.entry, args.source, args.include_dir,
                         args.exclude, args.ignore_include, exts,
                         companions=not args.no_companions, generated=out)
    except CompatHashError as exc:
        print(f"compat_hash: {exc}", file=sys.stderr)
        return 2
    digest = hash_files(root, files)
    if args.list:
        for path in files:
            print(path.relative_to(root).as_posix())
    if out is None:
        print(digest)
        return 0
    text = render_header(args.name, digest, len(files))
    if args.check:
        try:
            current = out.read_text(encoding="utf-8")
        except OSError:
            current = ""
        if current != text:
            print(f"compat_hash: {args.out} is stale; regenerate it",
                  file=sys.stderr)
            return 1
        return 0
    changed = write_if_changed(out, text)
    print(f"compat_hash: {digest} ({len(files)} files"
          f"{'' if changed else ', unchanged'})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
