#!/usr/bin/env python3
"""Tests for model_kit, model_preview, and asset_stages.

The lamp fixture is also checked in under tests/fixtures/model_kit, so
tests/model_kit_fixture_test.cpp can load exactly these bytes through
the library's model loader in CI, where Pillow isn't installed.
Regenerate it with: python3 tools/test_model_kit.py --write-fixture
"""

import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

from PIL import Image

TOOLS = Path(__file__).resolve().parent
FIXTURE = TOOLS.parent / "tests" / "fixtures" / "model_kit"
sys.path.insert(0, str(TOOLS))

import asset_stages  # noqa: E402
import model_kit as kit  # noqa: E402
import model_preview as preview  # noqa: E402

PALETTE = kit.Palette("fixture_palette", [
    ("wood", (150, 102, 62)), ("metal", (84, 84, 90)),
    ("red", (176, 52, 44)), ("cream", (238, 230, 208))])


def lamp(name="kit_lamp"):
    m = kit.Model(name, PALETTE)
    m.add(kit.cbox(0, 0, 0, 0.6, 0.1, 0.6), "wood")          # 12 tris
    m.add(kit.cyl((0, 0.1, 0), (0, 0.9, 0), 0.04, n=8), "metal")  # 28
    m.add(kit.lathe([(0.30, 0.0), (0.18, 0.30)], segs=12,
                    center=(0, 0.9, 0)), "red", fix=False)    # 24
    m.add(kit.blob((0, 0.95, 0), (0.08, 0.08, 0.08), subdiv=0,
                   jitter=0.0), "cream")                      # 20
    return m


def write_fixture(out):
    return kit.write_model(lamp(), str(out), strict=True)


class KitTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def test_palette_rejects_what_wont_fit(self):
        with self.assertRaises(ValueError):
            kit.Palette("p", [("a", (0, 0, 0)), ("a", (1, 1, 1))])
        with self.assertRaises(ValueError):
            kit.Palette("p", [("a", (0, 0, 0))], cols=1, rows=0)
        with self.assertRaises(ValueError):
            kit.Palette("p", [(str(i), (0, 0, 0)) for i in range(5)],
                        cols=2, rows=2)
        flat = kit.Palette("f", [("a", (10, 20, 30))], cell=4, gradient=False)
        flat.write(self.dir / "f.png")
        with Image.open(self.dir / "f.png") as im:
            self.assertEqual(im.size, (32, 32))
            self.assertEqual(im.getpixel((0, 0))[:3], (10, 20, 30))
            self.assertEqual(im.getpixel((0, 3))[:3], (10, 20, 30))

    def test_primitives_have_known_shape(self):
        self.assertEqual(len(kit.box(0, 0, 0, 1, 1, 1)), 6)
        self.assertEqual(len(kit.box(0, 0, 0, 1, 1, 1, bottom=False)), 5)
        square = [(0, 0), (1, 0), (1, 1), (0, 1)]
        self.assertEqual(len(kit.extrude_z(square, 0, 1)), 6)
        self.assertEqual(len(kit.lathe([(1, 0), (1, 1), (0.5, 2)], segs=10)), 20)
        bent = kit.tube([(0, 0, 0), (0, 1, 0), (1, 1, 0)], 0.1, 6)
        self.assertEqual(len(bent), 14)  # two runs of six, plus two caps
        self.assertEqual(kit.blob((0, 0, 0), (1, 1, 1), seed=3),
                         kit.blob((0, 0, 0), (1, 1, 1), seed=3))
        self.assertNotEqual(kit.blob((0, 0, 0), (1, 1, 1), seed=3),
                            kit.blob((0, 0, 0), (1, 1, 1), seed=4))
        # The caller asked for 12 segments; no donor clamp takes four away.
        self.assertEqual(len(kit.cyl((0, 0, 0), (0, 1, 0), 0.2, n=12)), 14)
        with self.assertRaises(ValueError):
            kit.tube([(0, 0, 0)], [0.1], 6)

    def test_smooth_normals_still_leave_box_edges_crisp(self):
        curved = kit.Model("c", PALETTE, smooth_deg=55.0)
        curved.add(kit.cyl((0, 0, 0), (0, 1, 0), 0.2, n=8), "metal")
        flat = kit.Model("f", PALETTE)
        flat.add(kit.cyl((0, 0, 0), (0, 1, 0), 0.2, n=8), "metal")
        self.assertNotEqual(curved.N, flat.N)
        box = kit.Model("b", PALETTE, smooth_deg=55.0)
        box.add(kit.cbox(0, 0, 0, 1, 1, 1), "wood")
        for n in box.N:
            self.assertEqual(sorted(abs(c) for c in n), [0.0, 0.0, 1.0])

    def test_gltf_parses_back_with_known_counts_and_bounds(self):
        report = write_fixture(self.dir)
        self.assertEqual((report["tris"], report["warnings"]), (84, []))
        g, buffers, accessor = preview.read_gltf(str(self.dir / "kit_lamp.gltf"))
        self.assertEqual(g["asset"]["version"], "2.0")
        self.assertEqual(g["buffers"][0]["byteLength"],
                         (self.dir / "kit_lamp.bin").stat().st_size)
        prim = g["meshes"][0]["primitives"][0]
        pos = accessor(prim["attributes"]["POSITION"])
        idx = [i[0] for i in accessor(prim["indices"])]
        self.assertEqual(len(idx), 84 * 3)
        self.assertTrue(all(0 <= i < len(pos) for i in idx))
        bounds = g["accessors"][prim["attributes"]["POSITION"]]
        for got, want in zip(bounds["min"], (-0.3, 0.0, -0.3)):
            self.assertAlmostEqual(got, want, places=6)
        for got, want in zip(bounds["max"], (0.3, 1.2, 0.3)):
            self.assertAlmostEqual(got, want, places=6)
        for k in range(3):
            self.assertAlmostEqual(min(p[k] for p in pos), bounds["min"][k],
                                   places=6)
            self.assertAlmostEqual(max(p[k] for p in pos), bounds["max"][k],
                                   places=6)
        tris = preview.load_triangles(str(self.dir / "kit_lamp.gltf"))
        self.assertEqual(len(tris), 84)
        self.assertTrue(any(t[4][0] > 120 and t[4][1] < 90 for t in tris))

    def test_checked_in_fixture_is_what_the_kit_writes_now(self):
        write_fixture(self.dir)
        for name in ("kit_lamp.gltf", "kit_lamp.bin"):
            self.assertEqual((self.dir / name).read_bytes(),
                             (FIXTURE / name).read_bytes(), name)
        with Image.open(self.dir / "fixture_palette.png") as a, \
                Image.open(FIXTURE / "fixture_palette.png") as b:
            self.assertEqual((a.size, a.tobytes()),
                             (b.size, b.tobytes()))

    def test_validation_catches_degenerate_and_zfighting(self):
        clean = lamp()
        self.assertEqual(kit.validate_model(clean), [])

        broken = kit.Model("broken", PALETTE)
        broken.add(kit.cbox(0, 0, 0, 1, 1, 1), "wood")
        broken.add([[(0, 2, 0), (1, 2, 0), (2, 2, 0)]], "red")  # collinear
        broken.add([[(0, 3, 0), (0, 3, 0), (1, 3, 0)]], "red")  # a segment
        problems = kit.validate_model(broken)
        self.assertTrue(any("degenerate" in p for p in problems), problems)
        with self.assertRaises(ValueError):
            kit.write_model(broken, str(self.dir), strict=True)

        fighting = kit.Model("fighting", PALETTE)
        fighting.add(kit.box(0, 0, 0, 2, 1, 2), "wood")
        fighting.add(kit.box(0.5, 0.5, 0.5, 1.5, 1, 1.5), "red")
        self.assertGreater(kit.check_coplanar_zfight(fighting), 0)
        self.assertTrue(any("coplanar" in p
                            for p in kit.validate_model(fighting)))
        lifted = kit.Model("lifted", PALETTE)
        lifted.add(kit.box(0, 0, 0, 2, 1, 2), "wood")
        lifted.add(kit.box(0.5, 0.5, 0.5, 1.5, 1.02, 1.5), "red")
        self.assertEqual(kit.check_coplanar_zfight(lifted), 0)

    def test_write_refuses_empty_and_non_finite(self):
        with self.assertRaises(ValueError):
            kit.Model("empty", PALETTE).write(str(self.dir))
        m = kit.Model("nan", PALETTE)
        m.add(kit.cbox(0, 0, 0, 1, 1, 1), "wood")
        m.P[0] = (float("nan"), 0, 0)
        with self.assertRaises(ValueError):
            m.write(str(self.dir))
        with self.assertRaises(KeyError):
            kit.Model("c", PALETTE).add(kit.cbox(0, 0, 0, 1, 1, 1), "taupe")

    def test_color0_decals_cards_and_collider(self):
        m = kit.Model("sign", PALETTE)
        m.flag_b = 128
        m.add(kit.cbox(0, 0, 0, 1, 2, 0.2), "wood", sway=0.5)
        m.solid(-0.5, 0, -0.1, 0.5, 2, 0.1)
        m.collider_extra = {"slope_exempt": False}

        def texture(rgb):
            return lambda p: Image.new("RGBA", (8, 8), rgb + (255,)).save(p)

        quad = [(-0.4, 0.5, 0.11), (0.4, 0.5, 0.11),
                (0.4, 1.5, 0.11), (-0.4, 1.5, 0.11)]
        uvs = [(0, 1), (1, 1), (1, 0), (0, 0)]
        m.decal(quad, uvs, "sign.png", texture((200, 30, 30)))
        m.add_card(quad, uvs, "leaves.png", texture((30, 160, 60)), sway=1.0)
        with self.assertRaises(ValueError):
            m.decal(quad, uvs, "other.png", texture((0, 0, 0)))
        kit.write_model(m, str(self.dir))
        g, _, accessor = preview.read_gltf(str(self.dir / "sign.gltf"))
        prims = g["meshes"][0]["primitives"]
        self.assertEqual(len(prims), 3)
        self.assertEqual(g["materials"][2]["alphaMode"], "MASK")
        colours = accessor(prims[0]["attributes"]["COLOR_0"])
        self.assertEqual(set(colours), {(255, 223, 128, 255)})
        collider = json.loads((self.dir / "sign.collider.json").read_text())
        self.assertEqual(collider, {"boxes": [[-0.5, 0, -0.1, 0.5, 2, 0.1]],
                                    "slope_exempt": False})
        # Each primitive reads its own texture, not images[0].
        seen = {t[4] for t in preview.load_triangles(str(self.dir / "sign.gltf"))}
        self.assertIn((200, 30, 30), seen)
        self.assertIn((30, 160, 60), seen)

    def test_ground_centres_the_marked_footprint(self):
        m = kit.Model("tree", PALETTE)
        m.add(kit.cbox(3, 2, -1, 1, 1, 1), "wood")
        m.mark_footprint()
        m.add(kit.blob((5, 4, -1), (0.5, 0.5, 0.5), subdiv=0, jitter=0),
              "red")
        m.ground()
        e = m.extents()
        self.assertEqual(e[2], 0)
        self.assertAlmostEqual(m.footprint[0], -0.5)
        self.assertAlmostEqual(m.footprint[1], 0.5)


class StagesTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        (self.dir / "in.txt").write_text("v1")
        (self.dir / "out.txt").write_text("out")
        os.utime(self.dir / "in.txt", (1000, 1000))
        os.utime(self.dir / "out.txt", (2000, 2000))
        self.stage = {"name": "s", "inputs": ["in.txt"],
                      "outputs": ["out.txt"],
                      "cmd": [sys.executable, "-c",
                              "open('ran.txt','w').write('yes')"]}

    def tearDown(self):
        self.tmp.cleanup()

    def test_fresh_skips_and_changed_input_rebuilds(self):
        self.assertEqual(asset_stages.run_stages([self.stage], self.dir), 0)
        self.assertFalse((self.dir / "ran.txt").exists())
        self.assertEqual(
            asset_stages.run_stages([self.stage], self.dir, check=True), 0)
        os.utime(self.dir / "in.txt", (3000, 3000))
        self.assertEqual(
            asset_stages.run_stages([self.stage], self.dir, check=True), 1)
        self.assertEqual(asset_stages.run_stages([self.stage], self.dir), 0)
        self.assertEqual((self.dir / "ran.txt").read_text(), "yes")

    def test_missing_and_empty_never_read_as_fresh(self):
        (self.dir / "out.txt").unlink()
        self.assertTrue(asset_stages.stage_stale(self.stage, self.dir)[0])
        (self.dir / "out.txt").write_text("out")
        os.utime(self.dir / "out.txt", (2000, 2000))
        (self.dir / "in.txt").unlink()
        self.assertTrue(asset_stages.stage_stale(self.stage, self.dir)[0])
        with self.assertRaises(ValueError):
            asset_stages.stage_stale({"name": "x", "inputs": [], "outputs": []},
                                     self.dir)
        with self.assertRaises(ValueError):
            asset_stages.run_stages([], self.dir)

    def test_directory_input_drives_staleness(self):
        models = self.dir / "models"
        models.mkdir()
        (models / "a.py").write_text("a")
        os.utime(models / "a.py", (1000, 1000))
        stage = dict(self.stage, inputs=["models"])
        self.assertFalse(asset_stages.stage_stale(stage, self.dir)[0])
        (models / "b.py").write_text("b")
        os.utime(models / "b.py", (3000, 3000))
        stale, why = asset_stages.stage_stale(stage, self.dir)
        self.assertTrue(stale)
        self.assertIn("models", why)


class PreviewTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        write_fixture(self.dir)
        kit.write_model(lamp("second"), str(self.dir))

    def tearDown(self):
        self.tmp.cleanup()

    def test_contact_sheet_dimensions_and_pixels(self):
        sheet = preview.contact_sheet(
            [str(self.dir / "kit_lamp.gltf"), str(self.dir / "second.gltf")],
            tile=120, cols=2, gap=6)
        self.assertEqual(sheet.size, (2 * 120 + 3 * 6, 120 + 2 * 6))
        px = sheet.load()
        pixels = [px[x, y] for y in range(sheet.height)
                  for x in range(sheet.width)]
        drawn = sum(1 for p in pixels
                    if p not in (preview.BACKGROUND, preview.SHEET))
        self.assertGreater(drawn, 1500)
        self.assertGreater(len(set(pixels)), 8)  # shaded parts, not a slab
        with self.assertRaises(ValueError):
            preview.contact_sheet([])

    def test_back_faces_cull_unless_asked_for_both(self):
        tri = [((-1, 0, 0), (1, 0, 0), (0, 1, 0), (0, 0, 1), (200, 80, 40))]
        flipped = [(c, b, a, n, col) for a, b, c, n, col in tri]

        def drawn(tile):
            px = tile.load()
            return sum(1 for y in range(tile.height) for x in range(tile.width)
                       if px[x, y] != preview.BACKGROUND)

        self.assertGreater(drawn(preview.render_tile(tri, size=120)), 500)
        self.assertEqual(drawn(preview.render_tile(flipped, size=120)), 0)
        self.assertGreater(
            drawn(preview.render_tile(flipped, size=120, double_sided=True)),
            500)

if __name__ == "__main__":
    if "--write-fixture" in sys.argv:
        FIXTURE.mkdir(parents=True, exist_ok=True)
        print(write_fixture(FIXTURE))
    else:
        unittest.main()
