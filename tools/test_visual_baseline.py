#!/usr/bin/env python3
"""visual_baseline: PNG, capture resume, ranked diff.

Run: python3 -m unittest test_visual_baseline (in tools/).
"""
import json
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import visual_baseline as vb  # noqa: E402


def solid(width, height, colour, patch=None):
    rgba = bytearray(bytes(colour) * width * height)
    if patch:
        x0, y0, x1, y1, value = patch
        for y in range(y0, y1):
            for x in range(x0, x1):
                rgba[(y * width + x) * 4:(y * width + x) * 4 + 4] = bytes(value)
    return vb.Image(width, height, bytes(rgba))


class Baseline(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def test_png_roundtrip_and_filters(self):
        image = solid(17, 9, (10, 40, 90, 255), (3, 2, 12, 7, (250, 200, 30, 128)))
        path = self.root / "a.png"
        vb.write_png(path, image)
        self.assertEqual(vb.read_png(path), image)
        # A Paeth-filtered file, the way real encoders write them.
        stride = image.width * 4
        raw, previous = b"", bytes(stride)
        for y in range(image.height):
            line = image.rgba[y * stride:(y + 1) * stride]
            encoded = bytearray()
            for i, value in enumerate(line):
                left = line[i - 4] if i >= 4 else 0
                up, corner = previous[i], previous[i - 4] if i >= 4 else 0
                p = left + up - corner
                pa, pb, pc = abs(p-left), abs(p-up), abs(p-corner)
                guess = left if pa <= pb and pa <= pc else up if pb <= pc else corner
                encoded.append((value - guess) & 0xFF)
            raw += b"\x04" + bytes(encoded)
            previous = line
        def chunk(kind, payload):
            return (struct.pack(">I", len(payload)) + kind + payload +
                    struct.pack(">I", zlib.crc32(kind + payload) & 0xFFFFFFFF))
        path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(
            b"IHDR", struct.pack(">IIBBBBB", 17, 9, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
        self.assertEqual(vb.read_png(path), image)

    def test_ranked_diff_and_zero_drift(self):
        before, after = self.root / "before", self.root / "after"
        for root, big, small in ((before, None, None),
                                 (after, (0, 0, 50, 100, (255, 0, 0, 255)),
                                  (0, 0, 5, 100, (255, 0, 0, 255)))):
            vb.write_png(root / "valley/big.png", solid(100, 100, (20, 30, 40, 255), big))
            vb.write_png(root / "valley/small.png", solid(100, 100, (20, 30, 40, 255), small))
            vb.write_png(root / "same.png", solid(40, 40, (1, 2, 3, 255)))
        vb.write_png(before / "gone.png", solid(10, 10, (0, 0, 0, 255)))
        code = vb.main(["diff", str(before), str(after),
                        "--out", str(self.root / "report")])
        self.assertEqual(code, 1, "a missing point fails")
        page = (self.root / "report/index.html").read_text()
        self.assertLess(page.index("valley/big"), page.index("valley/small"),
                        "worst first")
        self.assertIn("50.000% changed", page)
        self.assertTrue((self.root / "report/assets/valley/big/diff.png").exists())
        self.assertIn("MISSING", page)

        self.assertEqual(vb.main(["diff", str(before), str(before),
                                  "--out", str(self.root / "clean"),
                                  "--fail-over-pct", "0"]), 0)
        self.assertIn("0.000%", (self.root / "clean/index.html").read_text())
        self.assertIn("Zero drift", (self.root / "clean/index.html").read_text())

    def test_tolerance_and_size(self):
        a = solid(10, 10, (100, 100, 100, 255))
        b = solid(10, 10, (105, 100, 100, 255))
        self.assertEqual(vb.compare("x", a, b, 8).status, "same")
        self.assertEqual(vb.compare("x", a, b, 2).percent, 100.0)
        self.assertEqual(vb.compare("x", a, solid(11, 10, (0,0,0,255)), 8).status,
                         "size")

    def test_capture_resumes(self):
        maker = self.root / "make.py"
        maker.write_text(
            "import sys; sys.path.insert(0, %r)\n"
            "import visual_baseline as vb\n"
            "from pathlib import Path\n"
            "point, seed, out = sys.argv[1:4]\n"
            "vb.write_png(Path(out), vb.Image(8, 8, bytes((int(seed) %% 255, 4, 5, 255)) * 64))\n"
            % str(Path(__file__).resolve().parent))
        manifest = self.root / "survey.json"
        manifest.write_text(json.dumps({
            "seed": 1337,
            "command": f"{sys.executable} {maker} {{point}} {{seed}} {{out}}",
            "points": ["valley/ridge", {"name": "valley/lake",
                                        "args": {"time": "dusk"}}]}))
        out = self.root / "baseline"
        self.assertEqual(vb.main(["capture", "--manifest", str(manifest),
                                  "--out", str(out), "--jobs", "2"]), 0)
        self.assertTrue((out / "valley/ridge.png").exists())
        self.assertEqual(json.loads((out / "manifest.json").read_text())["seed"], 1337)
        stamp = (out / "valley/ridge.png").stat().st_mtime_ns
        self.assertEqual(vb.main(["capture", "--manifest", str(manifest),
                                  "--out", str(out)]), 0)
        self.assertEqual((out / "valley/ridge.png").stat().st_mtime_ns, stamp,
                         "a resumed survey does not recapture")


if __name__ == "__main__":
    unittest.main()
