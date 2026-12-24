#!/usr/bin/env python3
"""Tests for pack_assets, against temporary resource trees.

The golden pack here is the same one tests/vfs_overlay_test.cpp holds the
C++ writer to, which is what keeps the two writers byte-identical rather
than merely similar.
Run: python3 -m unittest test_pack_assets (in tools/).
"""

from __future__ import annotations

import os
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))

import pack_assets  # noqa: E402

GOLDEN = bytes([
    0x41, 0x50, 0x41, 0x4B, 0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
    0x05, 0x00, 0x00, 0x00, 0x61, 0x2E, 0x74, 0x78, 0x74, 0x42, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x09, 0x00, 0x00, 0x00, 0x64, 0x69, 0x72, 0x2F, 0x62, 0x2E, 0x62,
    0x69, 0x6E, 0x47, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x68, 0x65, 0x6C, 0x6C, 0x6F, 0x00,
    0xFF, 0x0A,
])


class PackAssetsTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name) / "game"
        (self.root / "resources" / "levels").mkdir(parents=True)
        self.addCleanup(self.tmp.cleanup)

    def write(self, relative: str, data: bytes | str) -> Path:
        path = self.root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data.encode() if isinstance(data, str) else data)
        return path

    def cli(self, *args: str) -> subprocess.CompletedProcess:
        return subprocess.run(
            [sys.executable, str(TOOLS / "pack_assets.py"), *args],
            capture_output=True, text=True)

    def test_golden_bytes_match_the_cpp_writer(self) -> None:
        tree = Path(self.tmp.name) / "golden"
        (tree / "dir").mkdir(parents=True)
        (tree / "a.txt").write_bytes(b"hello")
        (tree / "dir" / "b.bin").write_bytes(bytes([0, 0xFF, 0x0A]))
        out = Path(self.tmp.name) / "golden.pak"
        result = self.cli("pack", "--root", str(tree), "--output", str(out))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(out.read_bytes(), GOLDEN)

    def test_keys_are_root_relative_and_sorted(self) -> None:
        self.write("resources/b.txt", "b")
        self.write("resources/levels/a.json", "{}")
        self.write("resources/a.txt", "a")
        self.write("unrelated.txt", "no")
        files = pack_assets.collect(self.root, ["resources"], [], set())
        self.assertEqual([k for k, _ in files], [
            "resources/a.txt", "resources/b.txt", "resources/levels/a.json"])
        inside = pack_assets.collect(self.root / "resources", [], [], set())
        self.assertEqual(inside[0][0], "a.txt")

    def test_pack_is_deterministic_and_skips_itself(self) -> None:
        self.write("resources/a.txt", "a")
        out = self.root / "resources" / "assets.pak"
        runs = []
        for _ in range(2):
            result = self.cli("pack", "--root", str(self.root),
                              "--output", str(out), "resources")
            self.assertEqual(result.returncode, 0, result.stderr)
            runs.append(out.read_bytes())
        self.assertEqual(runs[0], runs[1])
        _, _, footer, entries = pack_assets.read_index(out)
        self.assertFalse(footer)  # a plain pack carries no footer
        self.assertEqual([e[0] for e in entries], ["resources/a.txt"])

    def test_excludes_and_empty_files(self) -> None:
        self.write("resources/a.txt", "")
        self.write("resources/a.png", b"png")
        self.write("resources/.DS_Store", b"junk")
        out = Path(self.tmp.name) / "assets.pak"
        result = self.cli("pack", "--root", str(self.root), "--output", str(out),
                          "--exclude", ".DS_Store", "--exclude", "resources/*.png",
                          "resources")
        self.assertEqual(result.returncode, 0, result.stderr)
        _, _, _, entries = pack_assets.read_index(out)
        self.assertEqual(entries[0][0], "resources/a.txt")
        self.assertEqual(entries[0][2], 0)

    def test_append_to_a_copy_and_list_it(self) -> None:
        self.write("resources/a.txt", "embedded")
        binary = Path(self.tmp.name) / "game_copy"
        prefix = b"FAKE-EXECUTABLE" + bytes(5000)
        binary.write_bytes(prefix)
        result = self.cli("append", "--root", str(self.root),
                          "--target", str(binary), "resources")
        self.assertEqual(result.returncode, 0, result.stderr)
        whole = binary.read_bytes()
        self.assertEqual(whole[:len(prefix)], prefix)
        magic, offset, length = pack_assets.FOOTER.unpack(whole[-24:])
        self.assertEqual((magic, offset), (b"APAKFTR1", len(prefix)))
        self.assertEqual(len(prefix) + length + 24, len(whole))
        self.assertEqual(pack_assets.read_index(binary)[2], True)

        listed = self.cli("list", str(binary))
        self.assertEqual(listed.returncode, 0, listed.stderr)
        self.assertIn(f"embedded at {len(prefix)}", listed.stdout)
        self.assertIn("resources/a.txt", listed.stdout)

        # Bytes a signer appends afterwards don't hide the footer.
        with binary.open("ab") as f:
            f.write(b"s" * 4096)
        self.assertEqual(pack_assets.read_index(binary)[3][0][0],
                         "resources/a.txt")
        again = self.cli("append", "--root", str(self.root),
                         "--target", str(binary), "resources")
        self.assertEqual(again.returncode, 1)
        self.assertIn("already carries a pack", again.stderr)

    def test_refusals(self) -> None:
        self.write("resources/a.txt", "a")
        outside = Path(self.tmp.name) / "outside.txt"
        outside.write_text("outside")
        with self.assertRaises(pack_assets.PackError):
            pack_assets.collect(self.root, ["../outside.txt"], [], set())
        with self.assertRaises(pack_assets.PackError):
            pack_assets.collect(self.root, ["/etc/hosts"], [], set())
        with self.assertRaises(pack_assets.PackError):
            pack_assets.collect(self.root, ["nope"], [], set())
        with self.assertRaises(pack_assets.PackError):
            pack_assets.collect(self.root, [], ["*"], set())

        try:
            os.symlink(outside, self.root / "resources" / "escape.txt")
        except OSError:
            self.skipTest("symlinks aren't available here")
        with self.assertRaises(pack_assets.PackError):
            pack_assets.collect(self.root, ["resources"], [], set())
        (self.root / "resources" / "escape.txt").unlink()
        os.symlink(self.root / "resources" / "a.txt",
                   self.root / "resources" / "alias.txt")
        files = pack_assets.collect(self.root, ["resources"], [], set())
        self.assertIn("resources/alias.txt", [k for k, _ in files])

    def test_list_refuses_what_the_runtime_refuses(self) -> None:
        junk = Path(self.tmp.name) / "junk.pak"
        junk.write_bytes(b"not a pack at all")
        self.assertEqual(self.cli("list", str(junk)).returncode, 1)
        newer = Path(self.tmp.name) / "v2.pak"
        newer.write_bytes(b"APAK" + struct.pack("<II", 2, 0))
        result = self.cli("list", str(newer))
        self.assertEqual(result.returncode, 1)
        self.assertIn("version 2", result.stderr)
        broken = Path(self.tmp.name) / "broken.bin"
        broken.write_bytes(GOLDEN + b"APAKFTR1" + bytes([0xFF] * 16))
        self.assertEqual(self.cli("list", str(broken)).returncode, 1)

    def test_normalize_key_rules(self) -> None:
        self.assertEqual(pack_assets.normalize_key("a\\b/./c"), "a/b/c")
        self.assertEqual(pack_assets.normalize_key("a/b/../c"), "a/c")
        for bad in ("../a", "a/../../b", "/a", "C:/a", "", "."):
            self.assertIsNone(pack_assets.normalize_key(bad), bad)


if __name__ == "__main__":
    unittest.main()
