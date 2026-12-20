# Procedural model kit

`tools/model_kit.py` builds low-poly glTF models from polygons, with
one shared palette texture and no Blender in the loop. The game keeps
its models, palette, and units. The kit keeps the primitives,
validation, and file format. It needs Python 3 and Pillow.

```python
import sys
sys.path.insert(0, "vendor/afterhours/tools")
from model_kit import Model, Palette, cbox, cyl, lathe, write_model

palette = Palette("palette", [("wood", (150, 102, 62)),
                              ("metal", (84, 84, 90))])
m = Model("lamp", palette)
m.add(cbox(0, 0, 0, 0.6, 0.1, 0.6), "wood")
m.add(cyl((0, 0.1, 0), (0, 0.9, 0), 0.04, n=8), "metal")
m.add(lathe([(0.30, 0), (0.18, 0.30)], segs=12, center=(0, 0.9, 0)),
      "wood", fix=False)
write_model(m, "resources/models/generated", strict=True)
```

Boxes, chamfered and bevelled boxes, beams, frustums, cylinders,
bent tubes with a ring shared at each joint, extrusions, lathes,
icospheres, lumpy blobs, and pyramids all return polygon lists, so
`rot_*`, `move`, `scale`, and `orient` compose over any of them.
`Model.add` orients faces outward from the part centroid. Bent tubes
and open lathes ask for `fix=False`, since their winding's already
outward and a centroid can't tell. Normals are flat unless the model
or the call sets `smooth_deg`, which averages face normals that meet
within an angle and leaves box edges crisp; `soft=center` blends
toward radial normals instead.

Colour comes from palette UVs, so a model needs one material. V
runs light at the top of a part to dark at the bottom, over the
part's own height or a `grad=(y0, y1)` you pass. `gradient=False`
writes flat swatches. Decals and alpha-cutout cards get their own
primitive and texture, `solid()` boxes land in a
`<name>.collider.json`, and `sway` plus `flag_b` travel in COLOR_0
when a shader wants them: green is 255 minus 64 times the sway
weight, blue is the flag.

`validate_model(m)` returns problems rather than printing and hoping.
Degenerate polygons that `add` dropped count, and so do degenerate
triangles, non-finite values, and coplanar faces from different
palette cells whose bounds overlap, which is the z-fighting bug that
kept coming back. `write_model(..., strict=True)` refuses a model
with any of them.

## Preview and rebuild

`tools/model_preview.py contact.png --dir resources/models` renders a
labelled contact sheet offscreen, in pure Python. Back faces are
culled unless you pass `--double-sided`, so a face wound the wrong
way shows as a hole. The loader handles glTF and GLB, node
transforms, and each primitive's own material.

`tools/asset_stages.py` rebuilds only stale stages by file mtime. A
stage names its command, inputs, and outputs; a missing output or an
input newer than the oldest output makes it stale, and a stage with
nothing to check raises instead of reporting fresh.

```python
from asset_stages import run_stages
sys.exit(run_stages([{"name": "models",
                      "cmd": ["python3", "scripts/make_models.py"],
                      "inputs": ["scripts/make_models.py", "scripts/models"],
                      "outputs": ["resources/models/lamp.gltf"]}],
                    root=REPO, check=args.check))
```

`tests/fixtures/model_kit` holds a lamp the kit wrote, and
`model_kit_fixture_test` loads it through `ModelLibrary`, so CI
catches a writer raylib won't read even without Pillow installed.
