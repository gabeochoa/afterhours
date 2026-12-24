#!/usr/bin/env python3
"""Pack a resource tree into an APAK pack, or append one to a binary copy.

This writes exactly the format src/plugins/asset_pack.h reads: APAK v1,
little-endian, an index and then file bytes with offsets relative to the
start of the pack. A plain pack carries no footer. An appended pack gets a
24-byte footer directly after it saying where the pack starts and how long
it is, which is how the runtime finds an overlay inside a larger file even
when a signer appends its own bytes afterwards.

Keys are paths relative to --root, sorted, with forward slashes. That
choice decides what your loads look like, so make it deliberately. A game
that loads "resources/levels/a.json" wants

    pack_assets.py pack --root . --output assets.pak resources

while a game whose loose root is the resource folder itself wants
--root resources. Nothing here guesses a directory name.

There's no compression and there are no timestamps, because APAK has
neither. The same tree always produces the same bytes. Empty directories
don't survive, since the format only stores files; the runtime still sees
empty directories on the loose side.
"""

from __future__ import annotations

import argparse
import fnmatch
import os
import struct
import sys
import tempfile
from pathlib import Path

MAGIC = b"APAK"
VERSION = 1
FOOTER_MAGIC = b"APAKFTR1"
FOOTER = struct.Struct("<8sQQ")
TAIL_SCAN = 256 * 1024
CHUNK = 1024 * 1024


class PackError(Exception):
    pass


def normalize_key(raw: str) -> str | None:
    """The same rules as AssetPack::normalize_key, kept in step by the tests."""
    if "\0" in raw or raw.startswith(("/", "\\")):
        return None
    if len(raw) >= 2 and raw[1] == ":" and raw[0].isascii() and raw[0].isalpha():
        return None
    parts: list[str] = []
    for seg in raw.replace("\\", "/").split("/"):
        if seg in ("", "."):
            continue
        if seg == "..":
            if not parts:
                return None
            parts.pop()
            continue
        parts.append(seg)
    return "/".join(parts) or None


def _inside(root: Path, path: Path) -> bool:
    return path == root or root in path.parents


def collect(root: Path, selected: list[str], excludes: list[str],
            skip: set[Path]) -> list[tuple[str, Path]]:
    """Resolve the selection to sorted (key, file) pairs under root.

    Symlinked files are followed only when their target stays inside the
    root, and symlinked directories are refused outright, since walking
    them can cycle and quietly pull in a tree nobody named.
    """
    root = root.resolve()
    if not root.is_dir():
        raise PackError(f"root {root} is not a directory")
    found: dict[str, Path] = {}

    def add(path: Path) -> None:
        resolved = path.resolve()
        if not _inside(root, resolved):
            raise PackError(f"{path} resolves outside the root")
        if resolved in skip:
            return
        # Key from the path as selected, not the resolved target, so a
        # symlink keeps the name the game loads it by.
        try:
            relative = path.absolute().relative_to(root)
        except ValueError:
            relative = resolved.relative_to(root)
        key = normalize_key(relative.as_posix())
        if key is None:
            raise PackError(f"{path} has no usable pack key")
        try:
            key.encode()
        except UnicodeEncodeError as exc:
            raise PackError(f"{path} has a name that isn't UTF-8") from exc
        if any(fnmatch.fnmatch(key, pat) or fnmatch.fnmatch(path.name, pat)
               for pat in excludes):
            return
        if key in found and found[key] != resolved:
            raise PackError(f"{key} would come from two different files")
        found[key] = resolved

    for item in selected or ["."]:
        if Path(item).is_absolute():
            raise PackError(f"{item} is absolute; selections are relative to --root")
        start = root / item
        if not start.exists() and not start.is_symlink():
            raise PackError(f"{item} does not exist under {root}")
        if start.is_symlink() and start.is_dir():
            raise PackError(f"{item} is a symlinked directory")
        if start.is_file() or start.is_symlink():
            add(start)
            continue
        if not _inside(root, start.resolve()):
            raise PackError(f"{item} resolves outside the root")
        for dirpath, dirnames, filenames in os.walk(start):
            dirnames.sort()
            for name in list(dirnames):
                if (Path(dirpath) / name).is_symlink():
                    raise PackError(
                        f"{Path(dirpath) / name} is a symlinked directory")
            for name in sorted(filenames):
                path = Path(dirpath) / name
                if path.is_file() or path.is_symlink():
                    add(path)
    if not found:
        raise PackError("the selection contains no files")
    return sorted(found.items())


def pack_length(entries: list[tuple[str, int]]) -> int:
    return 12 + sum(4 + len(key.encode()) + 16 + size for key, size in entries)


def write_pack(out, files: list[tuple[str, Path]]) -> int:
    """Stream one APAK body to out and return its length.

    Sizes come from a stat before the index is written, so each file has to
    produce exactly that many bytes afterwards. A tree that changes mid-pack
    fails instead of producing a pack whose index lies.
    """
    sizes = []
    for key, path in files:
        if len(key.encode()) > 0xFFFFFFFF:
            raise PackError(f"{key} is too long for an APAK name")
        sizes.append(path.stat().st_size)
    if len(files) > 0xFFFFFFFF:
        raise PackError("too many files for an APAK index")
    out.write(MAGIC + struct.pack("<II", VERSION, len(files)))
    cursor = 12 + sum(4 + len(key.encode()) + 16 for key, _ in files)
    for (key, _), size in zip(files, sizes):
        name = key.encode()
        out.write(struct.pack("<I", len(name)) + name +
                  struct.pack("<QQ", cursor, size))
        cursor += size
    for (key, path), size in zip(files, sizes):
        copied = 0
        with path.open("rb") as src:
            while True:
                chunk = src.read(min(CHUNK, size - copied) if size > copied else 1)
                if not chunk:
                    break
                copied += len(chunk)
                if copied > size:
                    raise PackError(f"{key} grew while it was being packed")
                out.write(chunk)
        if copied != size:
            raise PackError(f"{key} changed size while it was being packed")
    return cursor


def read_index(path: Path) -> tuple[int, int, bool, list[tuple[str, int, int]]]:
    """(pack_offset, pack_length, has_footer, [(key, offset, size)]).

    Mirrors the C++ reader's checks so `list` refuses the same files the
    runtime would, including a footer whose bounds don't land on an APAK
    header.
    """
    data_size = path.stat().st_size
    with path.open("rb") as f:
        def parse(offset: int, length: int):
            if length < 4:
                return None
            f.seek(offset)
            if f.read(4) != MAGIC:
                return None
            if length < 12:
                raise PackError(f"{path} has a truncated APAK header")
            version, count = struct.unpack("<II", f.read(8))
            if version != VERSION:
                raise PackError(f"{path} is APAK version {version}, not {VERSION}")
            if count and count > (length - 12) // 21:
                raise PackError(f"{path} claims more entries than its index holds")
            pos = 12
            entries = []
            seen = set()
            for _ in range(count):
                if length - pos < 4:
                    raise PackError(f"{path} has a truncated index")
                (name_len,) = struct.unpack("<I", f.read(4))
                pos += 4
                if not name_len or length - pos < 16 or name_len > length - pos - 16:
                    raise PackError(f"{path} has a truncated index")
                raw = f.read(name_len)
                pos += name_len
                entry_offset, size = struct.unpack("<QQ", f.read(16))
                pos += 16
                try:
                    name = normalize_key(raw.decode())
                except UnicodeDecodeError as exc:
                    raise PackError(f"{path} has a name that isn't UTF-8") from exc
                if name is None or name in seen:
                    raise PackError(f"{path} has an unusable or duplicate name")
                seen.add(name)
                entries.append((name, entry_offset, size))
            for name, entry_offset, size in entries:
                if entry_offset < pos or entry_offset > length or \
                        size > length - entry_offset:
                    raise PackError(f"{name} points outside the pack in {path}")
            return entries

        if data_size >= FOOTER.size:
            scan_len = min(data_size, TAIL_SCAN)
            scan_start = data_size - scan_len
            f.seek(scan_start)
            tail = f.read(scan_len)
            at = len(tail)
            while True:
                at = tail.rfind(FOOTER_MAGIC, 0, at)
                if at < 0 or at + FOOTER.size > len(tail):
                    if at < 0:
                        break
                    continue
                footer_at = scan_start + at
                _, offset, length = FOOTER.unpack(tail[at:at + FOOTER.size])
                at_eof = footer_at + FOOTER.size == data_size
                if length < 12 or offset > footer_at or length != footer_at - offset:
                    if at_eof:
                        raise PackError(f"{path} has a footer with broken bounds")
                    continue
                entries = parse(offset, length)
                if entries is None:
                    if at_eof:
                        raise PackError(f"{path}'s footer doesn't point at a pack")
                    continue
                return offset, length, True, entries
        entries = parse(0, data_size)
        if entries is None:
            raise PackError(f"{path} is not an APAK pack")
        return 0, data_size, False, entries


def has_pack(path: Path) -> bool:
    try:
        read_index(path)
    except (PackError, OSError, struct.error):
        return False
    return True


def cmd_pack(args: argparse.Namespace) -> int:
    output = Path(args.output)
    # The output may sit inside the tree being packed. Excluding it by
    # resolved path, and writing through a temp file beside it, keeps a
    # rerun from packing yesterday's pack into today's.
    files = collect(Path(args.root), args.paths, args.exclude,
                    {output.resolve()} if output.exists() else set())
    output.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(dir=output.parent, prefix=output.name + ".",
                               suffix=".tmp")
    try:
        with os.fdopen(fd, "wb") as out:
            length = write_pack(out, files)
        os.replace(tmp, output)
    except BaseException:
        Path(tmp).unlink(missing_ok=True)
        raise
    print(f"{output}: {len(files)} files, {length} bytes")
    return 0


def cmd_append(args: argparse.Namespace) -> int:
    target = Path(args.target)
    if not target.is_file():
        raise PackError(f"{target} does not exist; append to a copy of the binary")
    if has_pack(target):
        raise PackError(f"{target} already carries a pack; start from a fresh copy")
    files = collect(Path(args.root), args.paths, args.exclude,
                    {target.resolve()})
    original = target.stat().st_size
    try:
        with target.open("ab") as out:
            length = write_pack(out, files)
            out.write(FOOTER.pack(FOOTER_MAGIC, original, length))
    except BaseException:
        with target.open("r+b") as f:
            f.truncate(original)
        raise
    print(f"{target}: appended {len(files)} files, pack at {original}, "
          f"{length} bytes plus a {FOOTER.size}-byte footer")
    return 0


def cmd_list(args: argparse.Namespace) -> int:
    path = Path(args.pack)
    offset, length, footer, entries = read_index(path)
    kind = f"embedded at {offset}" if footer else "plain"
    print(f"{path}: {kind}, {length} bytes, {len(entries)} files")
    for name, _, size in sorted(entries):
        print(f"{size:>12}  {name}")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Pack resources into APAK, append a pack to a binary "
                    "copy, or list a pack.")
    sub = parser.add_subparsers(dest="command", required=True)
    for name, help_text in (("pack", "write a plain assets.pak"),
                            ("append", "append a pack and footer to a copy")):
        p = sub.add_parser(name, help=help_text)
        p.add_argument("--root", default=".",
                       help="keys are paths relative to this directory")
        p.add_argument("--output" if name == "pack" else "--target",
                       required=True)
        p.add_argument("--exclude", action="append", default=[],
                       metavar="GLOB",
                       help="skip keys or filenames matching GLOB (repeatable)")
        p.add_argument("paths", nargs="*",
                       help="files or directories under --root (default: all of it)")
    listing = sub.add_parser("list", help="show a plain or embedded pack")
    listing.add_argument("pack")
    args = parser.parse_args(argv)
    try:
        return {"pack": cmd_pack, "append": cmd_append,
                "list": cmd_list}[args.command](args)
    except (PackError, OSError) as exc:
        print(f"pack_assets: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
