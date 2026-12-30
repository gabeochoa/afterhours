# Procedural model kit

`tools/model_kit.py` builds low-poly glTF from polygons and one palette texture. Game owns models, palette, units; kit owns primitives, validation, format. Needs Pillow.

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

All primitives return polygons for `rot_*`, `move`, `scale`, `orient`. `Model.add` orients from part centroid; bent tubes/open lathes need `fix=False`. `smooth_deg` averages normals within an angle, leaving box edges crisp; `soft=center` blends radial normals.

Palette UVs give one material. V is light-to-dark over part height or `grad=(y0, y1)`; `gradient=False` is flat. Decals/cards get own textures, `solid()` writes `<name>.collider.json`, and COLOR_0 encodes sway as green `255 - 64*weight`, `flag_b` as blue.

`validate_model(m)` returns dropped/degenerate geometry, non-finite values, and overlapping coplanar different-cell faces. `strict=True` refuses any.

## Preview and rebuild

`tools/model_preview.py contact.png --dir resources/models` renders labelled pure-Python contact sheets. Back faces cull unless `--double-sided`, exposing wrong winding. glTF/GLB, node transforms, and per-primitive materials load.

`tools/asset_stages.py` rebuilds by mtime; missing output or input newer than oldest output is stale, nothing to check raises.

```python
from asset_stages import run_stages
sys.exit(run_stages([{"name": "models",
                      "cmd": ["python3", "scripts/make_models.py"],
                      "inputs": ["scripts/make_models.py", "scripts/models"],
                      "outputs": ["resources/models/lamp.gltf"]}],
                    root=REPO, check=args.check))
```

Checked-in lamp fixture lets CI test `ModelLibrary` without Pillow.
