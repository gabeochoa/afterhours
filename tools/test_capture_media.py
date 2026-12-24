#!/usr/bin/env python3
"""Drive capture_media.py over media ffmpeg generates, then probe the output.

Skips cleanly without ffmpeg, because CI images don't all carry it and a
media tool can't be tested against media that doesn't exist.
"""
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOL = HERE / "capture_media.py"


def probe(path):
    out = subprocess.check_output(
        ["ffprobe", "-v", "error", "-show_entries",
         "stream=width,height,codec_name,codec_type", "-show_entries",
         "format=duration", "-of", "json", str(path)], text=True)
    return json.loads(out)


@unittest.skipUnless(shutil.which("ffmpeg") and shutil.which("ffprobe"),
                     "ffmpeg/ffprobe not installed")
class CaptureMedia(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.dir, True)

    def tool(self, *args, expect=0):
        result = subprocess.run([sys.executable, str(TOOL), *args],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, expect, result.stderr)
        return result

    def png(self, name, size, color):
        path = self.dir / name
        subprocess.check_call(
            ["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi", "-i",
             f"color=c={color}:s={size}", "-frames:v", "1", str(path)])
        return path

    def test_grid_tiles_mixed_sizes_without_cropping_the_sheet(self):
        shots = [self.png("a.png", "640x360", "red"),
                 self.png("b.png", "200x400", "green"),
                 self.png("c.png", "640x360", "blue"),
                 self.png("d.png", "640x360", "yellow")]
        out = self.dir / "sheet.png"
        self.tool("grid", "--out", str(out), "--cols", "3", "--cell", "160x90",
                  *[str(s) for s in shots])
        stream = probe(out)["streams"][0]
        self.assertEqual((stream["width"], stream["height"]), (480, 180))

    def test_grid_refuses_a_missing_capture(self):
        self.tool("grid", "--out", str(self.dir / "x.png"),
                  str(self.dir / "nope.png"), expect=1)

    def test_clip_cuts_the_asked_length_and_goes_vertical(self):
        source = self.dir / "in.mp4"
        subprocess.check_call(
            ["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi", "-i",
             "testsrc2=s=640x360:r=30:d=6", "-f", "lavfi", "-i",
             "sine=frequency=440:d=6", "-shortest", str(source)])
        out = self.dir / "clip.mp4"
        self.tool("clip", "--out", str(out), "--start", "2", "--seconds", "2",
                  "--vertical", str(source))
        info = probe(out)
        video = [s for s in info["streams"] if s["codec_type"] == "video"][0]
        self.assertEqual(video["codec_name"], "h264")
        self.assertEqual(video["height"], 360)
        self.assertAlmostEqual(video["width"] / video["height"], 9 / 16,
                               delta=0.02)
        self.assertAlmostEqual(float(info["format"]["duration"]), 2.0, delta=0.2)
        self.assertTrue(any(s["codec_type"] == "audio" for s in info["streams"]))

        muted = self.dir / "muted.mp4"
        self.tool("clip", "--out", str(muted), "--seconds", "1", "--mute",
                  "--width", "320", str(source))
        info = probe(muted)
        self.assertFalse(any(s["codec_type"] == "audio" for s in info["streams"]))
        self.assertEqual(info["streams"][0]["width"], 320)


if __name__ == "__main__":
    unittest.main()
