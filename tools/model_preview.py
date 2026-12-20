#!/usr/bin/env python3
"""Offscreen contact sheets for glTF/GLB models, in pure Python.

    python3 tools/model_preview.py contact.png model.gltf ...
    python3 tools/model_preview.py contact.png --dir resources/models

The rasterizer is an orthographic 3/4 view with a z-buffer and Lambert
shading. It culls back faces by default, so inside-out geometry shows
up as holes rather than as a plausible solid; --double-sided draws
both sides for models that mean to have them.
"""

import argparse
import base64
import io
import json
import math
import os
import struct
import sys

from PIL import Image, ImageDraw

BACKGROUND = (42, 46, 52)
SHEET = (24, 26, 30)


def _mat4_mul(a, b):
    return [sum(a[k * 4 + r] * b[c * 4 + k] for k in range(4))
            for c in range(4) for r in range(4)]


def _mat4_from_trs(t=(0, 0, 0), r=(0, 0, 0, 1), s=(1, 1, 1)):
    x, y, z, w = r
    xx, yy, zz = x * x, y * y, z * z
    xy, xz, yz = x * y, x * z, y * z
    wx, wy, wz = w * x, w * y, w * z
    return [
        (1 - 2 * (yy + zz)) * s[0], (2 * (xy + wz)) * s[0],
        (2 * (xz - wy)) * s[0], 0.0,
        (2 * (xy - wz)) * s[1], (1 - 2 * (xx + zz)) * s[1],
        (2 * (yz + wx)) * s[1], 0.0,
        (2 * (xz + wy)) * s[2], (2 * (yz - wx)) * s[2],
        (1 - 2 * (xx + yy)) * s[2], 0.0,
        t[0], t[1], t[2], 1.0,
    ]


def _xform(m, p):
    return tuple(m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r]
                 for r in range(3))


def read_gltf(path):
    """The parsed document, its buffers, and an accessor reader."""
    base = os.path.dirname(path)
    bin_chunk = None
    if path.endswith(".glb"):
        with open(path, "rb") as f:
            raw = f.read()
        if raw[:4] != b"glTF":
            raise ValueError(f"not a GLB: {path}")
        pos, g = 12, None
        while pos + 8 <= len(raw):
            clen, ctype = struct.unpack_from("<II", raw, pos)
            pos += 8
            chunk = raw[pos:pos + clen]
            pos += clen
            if ctype == 0x4E4F534A:
                g = json.loads(chunk.decode("utf-8"))
            elif ctype == 0x004E4942:
                bin_chunk = chunk
        if g is None:
            raise ValueError(f"GLB without a JSON chunk: {path}")
    else:
        with open(path) as f:
            g = json.load(f)

    buffers = []
    for buf in g.get("buffers", []):
        uri = buf.get("uri")
        if uri is None:
            buffers.append(bin_chunk)
        elif uri.startswith("data:"):
            buffers.append(base64.b64decode(uri.split(",", 1)[1]))
        else:
            with open(os.path.join(base, uri), "rb") as f:
                buffers.append(f.read())

    def accessor(i):
        a = g["accessors"][i]
        bv = g["bufferViews"][a["bufferView"]]
        n = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[a["type"]]
        fmt = {5126: "f", 5123: "H", 5125: "I", 5121: "B",
               5122: "h", 5120: "b"}[a["componentType"]]
        off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
        stride = bv.get("byteStride", struct.calcsize(fmt) * n)
        data = buffers[bv["buffer"]]
        return [struct.unpack_from("<" + fmt * n, data, off + k * stride)
                for k in range(a["count"])]

    return g, buffers, accessor


def load_triangles(path):
    """[(a, b, c, normal, rgb)] in world space. Colour comes from the
    primitive's own material, never from the first image in the file."""
    g, buffers, accessor = read_gltf(path)
    base = os.path.dirname(path)
    textures = {}

    def image(i):
        if i not in textures:
            spec = g["images"][i]
            uri = spec.get("uri")
            if uri and uri.startswith("data:"):
                im = Image.open(io.BytesIO(
                    base64.b64decode(uri.split(",", 1)[1])))
            elif uri:
                im = Image.open(os.path.join(base, uri))
            else:
                bv = g["bufferViews"][spec["bufferView"]]
                data = buffers[bv["buffer"]]
                off = bv.get("byteOffset", 0)
                im = Image.open(io.BytesIO(data[off:off + bv["byteLength"]]))
            textures[i] = im.convert("RGB")
        return textures[i]

    meshes = []
    nodes = g.get("nodes", [])
    ident = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]

    def visit(ni, parent):
        nd = nodes[ni]
        local = nd.get("matrix") or _mat4_from_trs(
            nd.get("translation", (0, 0, 0)), nd.get("rotation", (0, 0, 0, 1)),
            nd.get("scale", (1, 1, 1)))
        world = _mat4_mul(parent, local)
        if "mesh" in nd:
            meshes.append((nd["mesh"], world))
        for child in nd.get("children", []):
            visit(child, world)

    if nodes:
        scenes = g.get("scenes", [])
        roots = (scenes[g.get("scene", 0)].get("nodes", []) if scenes
                 else range(len(nodes)))
        for r in roots:
            visit(r, ident)
    else:
        meshes = [(i, ident) for i in range(len(g.get("meshes", [])))]

    tris = []
    for mi, world in meshes:
        for prim in g["meshes"][mi]["primitives"]:
            attrs = prim["attributes"]
            if "POSITION" not in attrs:
                continue
            P = [_xform(world, p) for p in accessor(attrs["POSITION"])]
            N = accessor(attrs["NORMAL"]) if "NORMAL" in attrs else None
            T = accessor(attrs["TEXCOORD_0"]) if "TEXCOORD_0" in attrs else None
            idx = ([i[0] for i in accessor(prim["indices"])]
                   if "indices" in prim else list(range(len(P))))
            colour, tex = (185, 185, 190), None
            mats = g.get("materials", [])
            if prim.get("material", -1) < len(mats) and "material" in prim:
                pbr = mats[prim["material"]].get("pbrMetallicRoughness", {})
                if "baseColorFactor" in pbr:
                    f = pbr["baseColorFactor"]
                    colour = tuple(int(f[k] * 255) for k in range(3))
                if "baseColorTexture" in pbr:
                    texs = g.get("textures", [])
                    ti = pbr["baseColorTexture"]["index"]
                    if ti < len(texs) and "source" in texs[ti]:
                        tex = image(texs[ti]["source"])
            for t in range(0, len(idx) - 2, 3):
                a, b, c = idx[t:t + 3]
                col = colour
                if tex is not None and T is not None:
                    u = sum(T[i][0] for i in (a, b, c)) / 3
                    v = sum(T[i][1] for i in (a, b, c)) / 3
                    col = tex.getpixel((
                        max(0, min(tex.width - 1,
                                   int((u - math.floor(u)) * tex.width))),
                        max(0, min(tex.height - 1,
                                   int((v - math.floor(v)) * tex.height)))))
                if N is not None:
                    n = [sum(N[i][k] for i in (a, b, c)) / 3 for k in range(3)]
                else:
                    u_ = [P[b][k] - P[a][k] for k in range(3)]
                    v_ = [P[c][k] - P[a][k] for k in range(3)]
                    n = [u_[1] * v_[2] - u_[2] * v_[1],
                         u_[2] * v_[0] - u_[0] * v_[2],
                         u_[0] * v_[1] - u_[1] * v_[0]]
                tris.append((P[a], P[b], P[c], n, col))
    return tris


def render_tile(tris, size=240, yaw_deg=35.0, pitch_deg=26.0,
                double_sided=False):
    img = Image.new("RGB", (size, size), BACKGROUND)
    if not tris:
        return img
    px = img.load()
    zbuf = [-1e9] * (size * size)
    cy, sy = math.cos(math.radians(yaw_deg)), math.sin(math.radians(yaw_deg))
    cp, sp = math.cos(math.radians(pitch_deg)), math.sin(math.radians(pitch_deg))

    def rot(p):
        x = p[0] * cy + p[2] * sy
        z = -p[0] * sy + p[2] * cy
        return (x, p[1] * cp - z * sp, p[1] * sp + z * cp)

    rtris, xs, ys = [], [], []
    light = (0.45, 0.72, 0.53)
    for a, b, c, n, col in tris:
        ra, rb, rc = rot(a), rot(b), rot(c)
        area = ((rb[0] - ra[0]) * (rc[1] - ra[1])
                - (rb[1] - ra[1]) * (rc[0] - ra[0]))
        if abs(area) < 1e-12 or (area <= 0 and not double_sided):
            continue
        rn = rot(n)
        if area < 0:
            rn = tuple(-v for v in rn)
        length = math.sqrt(sum(v * v for v in rn)) or 1.0
        rn = tuple(v / length for v in rn)
        shade = 0.42 + 0.58 * max(0.0, sum(rn[k] * light[k] for k in range(3)))
        rtris.append((ra, rb, rc, tuple(min(255, int(ch * shade))
                                        for ch in col)))
        xs.extend((ra[0], rb[0], rc[0]))
        ys.extend((ra[1], rb[1], rc[1]))
    if not rtris:
        return img

    pad, top, bottom = 22, 14, 34
    avail_w, avail_h = size - 2 * pad, size - top - bottom
    scale = min(avail_w / max(1e-5, max(xs) - min(xs)),
                avail_h / max(1e-5, max(ys) - min(ys)))
    cx, cy_mid = (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2

    def screen(p):
        return (size / 2 + (p[0] - cx) * scale,
                top + avail_h / 2 - (p[1] - cy_mid) * scale, p[2])

    for ra, rb, rc, scol in rtris:
        sa, sb, sc = screen(ra), screen(rb), screen(rc)
        x0 = max(0, int(math.floor(min(sa[0], sb[0], sc[0]))))
        x1 = min(size - 1, int(math.ceil(max(sa[0], sb[0], sc[0]))))
        y0 = max(0, int(math.floor(min(sa[1], sb[1], sc[1]))))
        y1 = min(size - 1, int(math.ceil(max(sa[1], sb[1], sc[1]))))
        denom = ((sb[1] - sc[1]) * (sa[0] - sc[0])
                 + (sc[0] - sb[0]) * (sa[1] - sc[1]))
        if abs(denom) < 1e-9:
            continue
        for py in range(y0, y1 + 1):
            for px_i in range(x0, x1 + 1):
                w1 = ((sb[1] - sc[1]) * (px_i + 0.5 - sc[0])
                      + (sc[0] - sb[0]) * (py + 0.5 - sc[1])) / denom
                w2 = ((sc[1] - sa[1]) * (px_i + 0.5 - sc[0])
                      + (sa[0] - sc[0]) * (py + 0.5 - sc[1])) / denom
                w3 = 1.0 - w1 - w2
                if w1 >= -1e-4 and w2 >= -1e-4 and w3 >= -1e-4:
                    z = w1 * sa[2] + w2 * sb[2] + w3 * sc[2]
                    k = py * size + px_i
                    if z > zbuf[k]:
                        zbuf[k] = z
                        px[px_i, py] = scol
    return img


def contact_sheet(paths, tile=240, cols=5, gap=6, double_sided=False):
    if not paths:
        raise ValueError("contact sheet needs at least one model")
    cols = min(cols, len(paths))
    rows = (len(paths) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * tile + (cols + 1) * gap,
                              rows * tile + (rows + 1) * gap), SHEET)
    draw = ImageDraw.Draw(sheet)
    for i, path in enumerate(paths):
        tris = load_triangles(path)
        if not tris:
            raise ValueError(f"no triangles in {path}")
        r, c = divmod(i, cols)
        x, y = gap + c * (tile + gap), gap + r * (tile + gap)
        sheet.paste(render_tile(tris, size=tile, double_sided=double_sided),
                    (x, y))
        draw.rectangle([x, y + tile - 24, x + tile, y + tile], fill=SHEET)
        draw.text((x + 8, y + tile - 19),
                  os.path.splitext(os.path.basename(path))[0],
                  fill=(235, 238, 242))
    return sheet


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("out")
    ap.add_argument("models", nargs="*")
    ap.add_argument("--dir", help="take every .gltf/.glb in this directory")
    ap.add_argument("--tile", type=int, default=240)
    ap.add_argument("--cols", type=int, default=5)
    ap.add_argument("--double-sided", action="store_true")
    args = ap.parse_args(argv)
    paths = list(args.models)
    if args.dir:
        paths += sorted(os.path.join(args.dir, n) for n in os.listdir(args.dir)
                        if n.endswith((".gltf", ".glb")))
    if not paths:
        print("no models given", file=sys.stderr)
        return 1
    sheet = contact_sheet(paths, tile=args.tile, cols=args.cols,
                          double_sided=args.double_sided)
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    sheet.save(args.out)
    print(f"wrote {args.out} ({len(paths)} models, "
          f"{sheet.size[0]}x{sheet.size[1]})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
