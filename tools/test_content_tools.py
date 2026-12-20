#!/usr/bin/env python3
"""Tests for audio_tools.write_wav and sprite_tools."""

import math
import struct
import sys
import tempfile
import unittest
import wave
from pathlib import Path

from PIL import Image, ImageDraw

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))

import audio_tools  # noqa: E402
import sprite_tools  # noqa: E402


def read_pcm(path):
    with wave.open(str(path), "rb") as wf:
        header = (wf.getnchannels(), wf.getsampwidth(), wf.getframerate())
        data = wf.readframes(wf.getnframes())
    return header, [v / 32767 for v in
                    struct.unpack("<%dh" % (len(data) // 2), data)]


class WavTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def test_rms_is_the_convention_and_peak_only_limits(self):
        sine = [math.sin(2 * math.pi * i / 64) for i in range(6400)]
        quiet = audio_tools.write_wav(self.dir / "a.wav",
                                      [s * 0.01 for s in sine], 22050)
        loud = audio_tools.write_wav(self.dir / "b.wav",
                                     [s * 30 for s in sine], 22050)
        # Input level doesn't matter, which is the whole point.
        self.assertEqual((self.dir / "a.wav").read_bytes(),
                         (self.dir / "b.wav").read_bytes())
        self.assertAlmostEqual(quiet["rms_db"], -20.0, delta=0.05)
        self.assertFalse(quiet["limited"] or loud["limited"])
        header, samples = read_pcm(self.dir / "a.wav")
        self.assertEqual(header, (1, 2, 22050))
        self.assertAlmostEqual(
            20 * math.log10(math.sqrt(sum(s * s for s in samples)
                                      / len(samples))),
            -20.0, delta=0.05)

    def test_silence_counts_toward_the_rms(self):
        tone = [0.5, -0.5] * 500
        audio_tools.write_wav(self.dir / "full.wav", tone, 44100)
        audio_tools.write_wav(self.dir / "half.wav", tone + [0.0] * 1000, 44100)
        _, full = read_pcm(self.dir / "full.wav")
        _, half = read_pcm(self.dir / "half.wav")
        self.assertAlmostEqual(max(half) / max(full), math.sqrt(2), delta=0.01)

    def test_transient_hits_the_ceiling_and_says_so(self):
        samples = [0.01] * 999 + [1.0]
        report = audio_tools.write_wav(self.dir / "t.wav", samples, 16000)
        self.assertTrue(report["limited"])
        self.assertLess(report["rms_db"], -20.0)
        _, written = read_pcm(self.dir / "t.wav")
        self.assertAlmostEqual(max(abs(s) for s in written), 0.92, delta=0.001)

    def test_broken_input_fails_instead_of_writing(self):
        for samples in ([], [0.0] * 100, [0.5, float("nan")],
                        [0.5, float("inf")]):
            with self.assertRaises(ValueError):
                audio_tools.write_wav(self.dir / "x.wav", samples, 22050)
        self.assertFalse((self.dir / "x.wav").exists())
        with self.assertRaises(ValueError):
            audio_tools.write_wav(self.dir / "x.wav", [0.5], 0)


class SpriteTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        Image.new("RGB", (200, 100), (9, 9, 9)).save(self.dir / "wide.png")
        Image.new("RGB", (50, 100), (9, 9, 9)).save(self.dir / "tall.png")

    def tearDown(self):
        self.tmp.cleanup()

    def sprites(self):
        return [("SPRITE_ASPECT_WIDE", self.dir / "wide.png"),
                ("SPRITE_ASPECT_TALL", self.dir / "tall.png")]

    def test_dims_come_from_the_pngs(self):
        header = sprite_tools.dims_header(self.sprites())
        self.assertIn("SPRITE_ASPECT_WIDE = 2.000000f; // wide.png 200x100",
                      header)
        self.assertIn("SPRITE_ASPECT_TALL = 0.500000f;", header)
        (self.dir / "not.png").write_bytes(b"GIF89a not really")
        with self.assertRaises(ValueError):
            sprite_tools.png_size(self.dir / "not.png")
        with self.assertRaises(ValueError):
            sprite_tools.dims_header([])

    def test_order_drift_fails_the_build(self):
        rules = self.dir / "rules.h"
        pattern = r'"sprites/([^"]+\.png)"'
        rules.write_text('{"sprites/wide.png"}, {"sprites/tall.png"}')
        sprite_tools.check_order(self.sprites(), rules, pattern)
        rules.write_text('{"sprites/tall.png"}, {"sprites/wide.png"}')
        with self.assertRaises(ValueError):
            sprite_tools.check_order(self.sprites(), rules, pattern)
        rules.write_text('{"sprites/wide.png"}')
        with self.assertRaises(ValueError):
            sprite_tools.check_order(self.sprites(), rules, pattern)

    def test_a_directory_out_gets_the_default_header_name(self):
        out = self.dir / "generated"
        out.mkdir()
        written = sprite_tools.write_dims(self.sprites(), out)
        self.assertEqual(written, out / "sprite_dims.h")
        self.assertTrue(written.exists())

    def test_cutout_keeps_enclosed_white(self):
        img = Image.new("RGB", (120, 90), (250, 250, 248))
        d = ImageDraw.Draw(img)
        d.ellipse([20, 15, 100, 75], outline=(20, 20, 20), width=5,
                  fill=(255, 255, 255))
        d.rectangle([50, 35, 70, 55], fill=(220, 60, 40))
        img.save(self.dir / "art.png")
        out = sprite_tools.cutout(self.dir / "art.png")
        self.assertLess(out.width, 120)
        self.assertLess(out.height, 90)
        self.assertEqual(out.getpixel((0, 0))[3], 0)
        centre = out.getpixel((out.width // 2, out.height // 2))
        self.assertEqual(centre, (220, 60, 40, 255))
        white = [p for p in (out.getpixel((x, out.height // 2))
                             for x in range(out.width))
                 if p[:3] == (255, 255, 255) and p[3] == 255]
        self.assertGreater(len(white), 5)
        self.assertEqual(sprite_tools.cutout(self.dir / "art.png",
                                             max_width=40).width, 40)

    def test_cutout_of_a_blank_page_fails(self):
        Image.new("RGB", (40, 40), (252, 252, 250)).save(self.dir / "b.png")
        with self.assertRaises(ValueError):
            sprite_tools.cutout(self.dir / "b.png")

    def test_cli_round_trip(self):
        self.assertEqual(sprite_tools.main([
            "dims", "--out", str(self.dir / "dims.h"),
            "--sprite", f"SPRITE_ASPECT_WIDE={self.dir / 'wide.png'}"]), 0)
        self.assertIn("2.000000f", (self.dir / "dims.h").read_text())
        self.assertEqual(sprite_tools.main([
            "dims", "--out", str(self.dir / "dims.h"),
            "--sprite", "no-equals"]), 1)


if __name__ == "__main__":
    unittest.main()
