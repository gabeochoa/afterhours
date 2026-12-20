#!/usr/bin/env python3
"""Procedural low-poly models: polygon primitives, one shared palette
texture, and a hand-written glTF 2.0 writer. Pure Python plus Pillow.

The game supplies the palette, the models, and the units; this module
supplies the mechanism. A model is one mesh whose colour comes from
palette UVs, plus optional decal and alpha-cutout card primitives.

    palette = Palette("palette", [("wood", (150, 102, 62)), ...])
    m = Model("crate", palette)
    m.add(cbox(0, 0, 0, 1, 1, 1), "wood")
    write_model(m, "resources/models/generated")

Conventions the donors shared: y up, base at y=0 after ground(),
centred on x/z, front facing +z. Model.add orients faces outward from
the part centroid unless fix=False, which bent tubes and open lathes
need because their winding is already outward.
"""

import json
import math
import os
import random
import struct

from PIL import Image

GENERATOR = "afterhours tools/model_kit.py"


class Palette:
    """Named swatches in a grid; U picks the colour and V runs light
    at the top of a part to dark at the bottom. gradient=False writes
    flat swatches instead."""

    def __init__(self, name, colors, cols=8, rows=8, cell=32,
                 gradient=True):
        self.name = name
        self.colors = (list(colors.items()) if isinstance(colors, dict)
                       else [(n, tuple(rgb)) for n, rgb in colors])
        self.cols = cols
        self.rows = rows
        self.cell = cell
        self.gradient = gradient
        if not name or cols <= 0 or rows <= 0 or cell <= 0:
            raise ValueError("palette needs a name and positive grid")
        if not self.colors or len(self.colors) > cols * rows:
            raise ValueError(
                f"{len(self.colors)} colours do not fit a {cols}x{rows} palette")
        names = [n for n, _ in self.colors]
        if len(set(names)) != len(names):
            raise ValueError("duplicate palette colour")
        for n, rgb in self.colors:
            if len(rgb) != 3 or any(not 0 <= c <= 255 for c in rgb):
                raise ValueError(f"palette colour {n} is not an RGB triple")
        self.index = {n: i for i, (n, _) in enumerate(self.colors)}

    @property
    def image(self):
        return self.name + ".png"

    def uv(self, color, t=0.5):
        i = self.index[color]
        u = ((i % self.cols) + 0.5) / self.cols
        if not self.gradient:
            return u, ((i // self.cols) + 0.5) / self.rows
        return u, ((i // self.cols) + 0.1 + 0.8 * (1.0 - t)) / self.rows

    def cell_of_uv(self, uv):
        return (min(self.cols - 1, max(0, int(uv[0] * self.cols))),
                min(self.rows - 1, max(0, int(uv[1] * self.rows))))

    def write(self, path):
        img = Image.new("RGBA", (self.cols * self.cell,
                                 self.rows * self.cell), (255, 0, 255, 255))
        px = img.load()
        for i, (_, rgb) in enumerate(self.colors):
            cx = (i % self.cols) * self.cell
            cy = (i // self.cols) * self.cell
            for y in range(self.cell):
                k = 1.14 - 0.42 * y / max(1, self.cell - 1)
                c = (tuple(max(0, min(255, int(ch * k))) for ch in rgb)
                     if self.gradient else tuple(rgb))
                for x in range(self.cell):
                    px[cx + x, cy + y] = c + (255,)
        os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
        img.save(path)


def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def mul(a, s):
    return (a[0] * s, a[1] * s, a[2] * s)


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0])


def norm(a):
    length = math.sqrt(dot(a, a))
    if length < 1e-12:
        return (0.0, 1.0, 0.0)
    return (a[0] / length, a[1] / length, a[2] / length)


def poly_normal(pts):
    n = (0.0, 0.0, 0.0)
    for i in range(len(pts)):
        a = pts[i]
        b = pts[(i + 1) % len(pts)]
        n = add(n, ((a[1] - b[1]) * (a[2] + b[2]),
                    (a[2] - b[2]) * (a[0] + b[0]),
                    (a[0] - b[0]) * (a[1] + b[1])))
    return n


def centroid(pts):
    s = (0.0, 0.0, 0.0)
    for p in pts:
        s = add(s, p)
    return mul(s, 1.0 / len(pts))


def xform(polys, fn):
    return [[fn(p) for p in poly] for poly in polys]


def rot_y(polys, deg, about=(0.0, 0.0, 0.0)):
    a = math.radians(deg)
    c, s = math.cos(a), math.sin(a)

    def f(p):
        x, z = p[0] - about[0], p[2] - about[2]
        return (about[0] + x * c + z * s, p[1], about[2] - x * s + z * c)
    return xform(polys, f)


def rot_x(polys, deg, about=(0.0, 0.0, 0.0)):
    a = math.radians(deg)
    c, s = math.cos(a), math.sin(a)

    def f(p):
        y, z = p[1] - about[1], p[2] - about[2]
        return (p[0], about[1] + y * c - z * s, about[2] + y * s + z * c)
    return xform(polys, f)


def rot_z(polys, deg, about=(0.0, 0.0, 0.0)):
    a = math.radians(deg)
    c, s = math.cos(a), math.sin(a)

    def f(p):
        x, y = p[0] - about[0], p[1] - about[1]
        return (about[0] + x * c - y * s, about[1] + x * s + y * c, p[2])
    return xform(polys, f)


def move(polys, d):
    return xform(polys, lambda p: add(p, d))


def scale(polys, s):
    return xform(polys, lambda p: (p[0] * s[0], p[1] * s[1], p[2] * s[2]))


def box(x0, y0, z0, x1, y1, z1, bottom=True):
    faces = [
        [(x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)],
        [(x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0)],
        [(x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1)],
        [(x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0)],
        [(x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0)],
    ]
    if bottom:
        faces.append([(x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)])
    return faces


def chbox(cx, y0, cz, sx, sy, sz, c):
    """Box with its four long edges (along z) chamfered by c."""
    c = min(c, sx * 0.45, sy * 0.45)
    hx = sx / 2
    prof = [(-hx + c, 0), (hx - c, 0), (hx, c), (hx, sy - c), (hx - c, sy),
            (-hx + c, sy), (-hx, sy - c), (-hx, c)]
    faces = extrude_z(prof, cz - sz / 2, cz + sz / 2)
    return move(faces, (cx, y0, 0))


def cbox(cx, y0, cz, sx, sy, sz, bottom=True):
    return box(cx - sx / 2, y0, cz - sz / 2, cx + sx / 2, y0 + sy, cz + sz / 2,
               bottom)


def basis(d):
    d = norm(d)
    ref = (0.0, 1.0, 0.0) if abs(d[1]) < 0.9 else (1.0, 0.0, 0.0)
    u = norm(cross(ref, d))
    v = cross(d, u)
    return u, d, v


def orient(polys, p0, p1):
    """Map local polys built along +y from 0 to length onto segment p0-p1."""
    u, d, v = basis(sub(p1, p0))
    return xform(polys, lambda p: add(p0, add(mul(u, p[0]),
                                              add(mul(d, p[1]), mul(v, p[2])))))


def beam(p0, p1, w, h=None):
    h = w if h is None else h
    length = math.sqrt(dot(sub(p1, p0), sub(p1, p0)))
    return orient(box(-w / 2, 0, -h / 2, w / 2, length, h / 2), p0, p1)


def ring(r, n, y, phase=0.0, rx=None, rz=None):
    rx = r if rx is None else rx
    rz = r if rz is None else rz
    return [(math.cos(phase + 2 * math.pi * i / n) * rx, y,
             math.sin(phase + 2 * math.pi * i / n) * rz) for i in range(n)]


def frustum(y0, y1, r0, r1, n, phase=0.0, bottom=True, top=True):
    a = ring(r0, n, y0, phase)
    faces = []
    if r1 <= 1e-6:
        tip = (0.0, y1, 0.0)
        for i in range(n):
            faces.append([a[i], a[(i + 1) % n], tip])
    else:
        b = ring(r1, n, y1, phase)
        for i in range(n):
            j = (i + 1) % n
            faces.append([a[i], a[j], b[j], b[i]])
        if top:
            faces.append(list(b))
    if bottom:
        faces.append(list(reversed(a)))
    return faces


def tube(points, radii, n, phase=0.0, caps=True):
    """One continuous tube through points, one radius per point.

    Unlike a cyl per segment there is a single ring shared by both
    segments at each joint, in the plane perpendicular to the bisector
    of the two directions, and the ring frame is parallel-transported
    along the path so it never twists or flips axis. Winding is already
    outward, so callers add it with fix=False (the centroid fix in
    Model.add is unsafe for a bent tube)."""
    if isinstance(radii, (int, float)):
        radii = [radii] * len(points)
    if len(points) < 2 or len(radii) != len(points):
        raise ValueError("tube needs 2+ points and one radius per point")
    dirs = [norm(sub(b, a)) for a, b in zip(points, points[1:])]
    tangents = []
    for i in range(len(points)):
        if i == 0:
            tangents.append(dirs[0])
        elif i == len(points) - 1:
            tangents.append(dirs[-1])
        else:
            s = add(dirs[i - 1], dirs[i])
            tangents.append(norm(s) if dot(s, s) > 1e-12 else dirs[i])
    u = basis(tangents[0])[0]
    rings = []
    for i, (p, r, t) in enumerate(zip(points, radii, tangents)):
        if i:
            axis = cross(tangents[i - 1], t)
            s = math.sqrt(dot(axis, axis))
            c = dot(tangents[i - 1], t)
            if s > 1e-9:  # rotate u by the turn from the last tangent
                k = mul(axis, 1.0 / s)
                u = add(add(mul(u, c), mul(cross(k, u), s)),
                        mul(k, dot(k, u) * (1.0 - c)))
            elif c < 0:  # the path reverses; no frame to carry over
                u = basis(t)[0]
            u = norm(sub(u, mul(t, dot(u, t))))
        v = cross(t, u)
        rings.append([add(p, add(mul(u, math.cos(a) * r), mul(v, math.sin(a) * r)))
                      for a in (phase + 2 * math.pi * j / n for j in range(n))])
    faces = []
    for a, b in zip(rings, rings[1:]):
        for i in range(n):
            j = (i + 1) % n
            faces.append([a[i], a[j], b[j], b[i]])
    if caps:
        faces.append(list(reversed(rings[0])))
        faces.append(list(rings[-1]))
    return faces


def extrude_z(profile, z0, z1):
    front = [(x, y, z1) for x, y in profile]
    back = [(x, y, z0) for x, y in reversed(profile)]
    faces = [front, back]
    n = len(profile)
    for i in range(n):
        j = (i + 1) % n
        x0, y0 = profile[i]
        x1, y1 = profile[j]
        faces.append([(x0, y0, z0), (x1, y1, z0), (x1, y1, z1), (x0, y0, z1)])
    return faces


def extrude_x(profile, x0, x1):
    """profile is (z, y) pairs, extruded along x."""
    faces = extrude_z(profile, x0, x1)
    return xform(faces, lambda p: (p[2], p[1], p[0]))


def icosphere(subdiv):
    t = (1 + math.sqrt(5)) / 2
    verts = [norm(v) for v in [
        (-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0), (0, -1, t), (0, 1, t),
        (0, -1, -t), (0, 1, -t), (t, 0, -1), (t, 0, 1), (-t, 0, -1),
        (-t, 0, 1)]]
    faces = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11),
             (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6), (7, 1, 8),
             (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5),
             (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1)]
    for _ in range(subdiv):
        cache = {}

        def mid(a, b):
            key = (min(a, b), max(a, b))
            if key not in cache:
                verts.append(norm(mul(add(verts[a], verts[b]), 0.5)))
                cache[key] = len(verts) - 1
            return cache[key]
        nf = []
        for a, b, c in faces:
            ab, bc, ca = mid(a, b), mid(b, c), mid(c, a)
            nf += [(a, ab, ca), (b, bc, ab), (c, ca, bc), (ab, bc, ca)]
        faces = nf
    return verts, faces


def pyramid(cx, y0, cz, sx, sz, h):
    a = [(cx - sx / 2, y0, cz + sz / 2), (cx + sx / 2, y0, cz + sz / 2),
         (cx + sx / 2, y0, cz - sz / 2), (cx - sx / 2, y0, cz - sz / 2)]
    tip = (cx, y0 + h, cz)
    faces = [[a[i], a[(i + 1) % 4], tip] for i in range(4)]
    faces.append(list(reversed(a)))
    return faces


def u32_hash(seed, idx, slot=0):
    h = (int(seed) * 1000003 + int(idx) * 101 + int(slot)) & 0xFFFFFFFF
    for c in (0x85EBCA6B, 0xC2B2AE35, 0x27D4EB2D):
        h = ((h ^ (h >> 15)) * c) & 0xFFFFFFFF
    return (h ^ (h >> 16)) / 4294967296.0


def bevel_box(x0, y0, z0, x1, y1, z1, bevel=0.04):
    b = min(bevel, (x1 - x0) * 0.25, (y1 - y0) * 0.25, (z1 - z0) * 0.25)
    if b <= 1e-4:
        return box(x0, y0, z0, x1, y1, z1)
    polys = []
    polys += box(x0 + b, y0, z0 + b, x1 - b, y1, z1 - b)
    polys += box(x0, y0 + b, z0 + b, x1, y1 - b, z1 - b)
    polys += box(x0 + b, y0 + b, z0, x1 - b, y1 - b, z1)
    polys += [
        [(x0 + b, y1, z1 - b), (x1 - b, y1, z1 - b), (x1 - b, y1 - b, z1), (x0 + b, y1 - b, z1)],
        [(x1 - b, y1, z0 + b), (x0 + b, y1, z0 + b), (x0 + b, y1 - b, z0), (x1 - b, y1 - b, z0)],
        [(x1 - b, y1, z1 - b), (x1 - b, y1, z0 + b), (x1, y1 - b, z0 + b), (x1, y1 - b, z1 - b)],
        [(x0 + b, y1, z0 + b), (x0 + b, y1, z1 - b), (x0, y1 - b, z1 - b), (x0, y1 - b, z0 + b)],
    ]
    polys += [
        [(x1 - b, y0 + b, z1), (x1, y0 + b, z1 - b), (x1, y1 - b, z1 - b), (x1 - b, y1 - b, z1)],
        [(x0, y0 + b, z1 - b), (x0 + b, y0 + b, z1), (x0 + b, y1 - b, z1), (x0, y1 - b, z1 - b)],
        [(x1, y0 + b, z0 + b), (x1 - b, y0 + b, z0), (x1 - b, y1 - b, z0), (x1, y1 - b, z0 + b)],
        [(x0 + b, y0 + b, z0), (x0, y0 + b, z0 + b), (x0, y1 - b, z0 + b), (x0 + b, y1 - b, z0)],
    ]
    return polys


def lathe(profile, segs=12, center=(0.0, 0.0, 0.0)):
    """Surface of revolution from [(r, y), ...]. Outward normals assume profile
    walks from bottom to top on the outside (or top to bottom on an inside wall)."""
    cx, cy, cz = center
    rings = []
    for r, y in profile:
        ring = []
        for k in range(segs):
            a = 2.0 * math.pi * k / segs
            ring.append((cx + r * math.cos(a), cy + y, cz + r * math.sin(a)))
        rings.append(ring)
    polys = []
    for i in range(len(rings) - 1):
        r0, r1 = rings[i], rings[i + 1]
        for k in range(segs):
            kn = (k + 1) % segs
            polys.append([r0[k], r0[kn], r1[kn], r1[k]])
    return polys


def cyl(p0, p1, r0, r1=None, n=8, phase=0.0, caps=True):
    if n < 3:
        raise ValueError("cyl needs at least 3 radial segments")
    length = math.sqrt(dot(sub(p1, p0), sub(p1, p0)))
    return orient(frustum(0, length, r0, r0 if r1 is None else r1, n, phase,
                          caps, caps), p0, p1)


def blob(center, radii, rng=None, subdiv=1, jitter=0.18, flat_bottom=0.0,
         seed=7):
    """A lumpy icosphere. Pass rng to share a stream, or seed for a
    blob that rebuilds the same way on its own."""
    rng = random.Random(seed) if rng is None else rng
    verts, faces = icosphere(subdiv)
    out = []
    for v in verts:
        k = 1.0 + rng.uniform(-jitter, jitter)
        y = v[1]
        if flat_bottom > 0 and y < -flat_bottom:
            y = -flat_bottom + (y + flat_bottom) * 0.25
        out.append((center[0] + v[0] * radii[0] * k,
                    center[1] + y * radii[1] * k,
                    center[2] + v[2] * radii[2] * k))
    return [[out[a], out[b], out[c]] for a, b, c in faces]


def arc_profile(cx, cy, r, a0, a1, steps):
    """Points along an arc in the (x, y) plane, for extrude profiles."""
    return [(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / steps)),
             cy + r * math.sin(math.radians(a0 + (a1 - a0) * i / steps)))
            for i in range(steps + 1)]


_MODEL_DEFAULT = object()


class Model:
    """Polygons in, one glTF mesh out.

    smooth_deg picks the normal convention per model: None keeps flat
    shading, a number averages face normals that meet within that
    angle, so curved surfaces smooth while box edges stay crisp.
    flag_b and add(sway=...) travel in COLOR_0 when either is used:
    green = 255 - 64 * sway weight, blue = the flag_b snapshot, red
    and alpha 255. A shader that ignores COLOR_0 loses nothing.
    """

    def __init__(self, name, palette, group=None, smooth_deg=None,
                 generator=GENERATOR, roughness=0.6):
        if not name:
            raise ValueError("model needs a name")
        self.name = name
        self.palette = palette
        self.group = group
        self.smooth_deg = smooth_deg
        self.generator = generator
        self.roughness = roughness
        self.P, self.N, self.UV, self.W, self.B, self.I = [], [], [], [], [], []
        self.solids = []
        self.collider_extra = {}
        self.footprint = None
        self.flag_b = 255
        self.base_ext = None
        self.dropped_degenerate = 0
        self.decal_image = self.decal_writer = None
        self.DP, self.DN, self.DUV, self.DI = [], [], [], []
        self.card_image = self.card_writer = None
        self.CP, self.CN, self.CUV, self.CW, self.CB, self.CI = \
            [], [], [], [], [], []

    def _textured(self, poly, uvs, image, which):
        if len(poly) < 3 or len(poly) != len(uvs):
            raise ValueError(f"{which} needs one UV per polygon point")
        current = getattr(self, which + "_image")
        if current is not None and current != image:
            raise ValueError(
                f"{which} already uses {current}; {image} needs its own model")

    def decal(self, poly, uvs, image, writer):
        self._textured(poly, uvs, image, "decal")
        self.decal_image, self.decal_writer = image, writer
        n = norm(poly_normal(poly))
        base = len(self.DP)
        for p, t in zip(poly, uvs):
            self.DP.append(p)
            self.DN.append(n)
            self.DUV.append(t)
        for k in range(1, len(poly) - 1):
            self.DI += [base, base + k, base + k + 1]

    def add_card(self, poly, uvs, image, writer, sway=None,
                 double_sided=True, soft=None):
        """Alpha-cutout (MASK) textured geometry, with optional sway,
        smooth outward normals from soft=center, and back faces."""
        self._textured(poly, uvs, image, "card")
        self.card_image, self.card_writer = image, writer
        self.track(poly)
        flat_n = norm(poly_normal(poly))
        sides = [(poly, uvs, 1.0)]
        if double_sided:
            sides.append((list(reversed(poly)), list(reversed(uvs)), -1.0))
        for sp, su, sgn in sides:
            base = len(self.CP)
            for p, t in zip(sp, su):
                vn = norm(sub(p, soft)) if soft is not None else flat_n
                w = sway(p) if callable(sway) else (sway or 0.0)
                self.CP.append(p)
                self.CN.append(tuple(c * sgn for c in vn))
                self.CUV.append(t)
                self.CW.append(max(0.0, min(1.0, float(w))))
                self.CB.append(int(self.flag_b))
            for k in range(1, len(sp) - 1):
                self.CI += [base, base + k, base + k + 1]

    def track(self, points):
        box_ = [min(p[k] for p in points) if j == 0
                else max(p[k] for p in points)
                for k in range(3) for j in range(2)]
        if self.base_ext is None:
            self.base_ext = box_
            return
        e = self.base_ext
        self.base_ext = [min(e[i], box_[i]) if i % 2 == 0
                         else max(e[i], box_[i]) for i in range(6)]

    def extents(self):
        if self.base_ext is not None:
            return list(self.base_ext)
        if not self.P:
            raise ValueError(f"model {self.name} has no geometry")
        return [min(p[k] for p in self.P) if j == 0
                else max(p[k] for p in self.P)
                for k in range(3) for j in range(2)]

    def mark_footprint(self):
        e = self.extents()
        self.footprint = (e[0], e[1], e[4], e[5])

    def solid(self, x0, y0, z0, x1, y1, z1):
        self.solids.append([min(x0, x1), min(y0, y1), min(z0, z1),
                            max(x0, x1), max(y0, y1), max(z0, z1)])

    def add(self, polys, color, grad=None, soft=None, fix=True,
            soft_mix=0.55, center=None, sway=None,
            smooth_deg=_MODEL_DEFAULT):
        self.palette.uv(color)
        kept = []
        for poly in polys:
            poly = self._dedupe(poly)
            if len(poly) < 3:
                self.dropped_degenerate += 1
            else:
                kept.append(poly)
        if not kept:
            return
        allp = [p for poly in kept for p in poly]
        self.track(allp)
        c = centroid(allp) if center is None else center
        if grad is None:
            ys = [p[1] for p in allp]
            grad = (min(ys), max(ys))
        g0, g1 = grad
        span = max(1e-6, g1 - g0)
        smooth = self.smooth_deg if smooth_deg is _MODEL_DEFAULT else smooth_deg

        oriented = []
        vert_normals = {}
        for poly in kept:
            n = poly_normal(poly)
            if dot(n, n) < 1e-16:
                self.dropped_degenerate += 1
                continue
            if fix and dot(n, sub(centroid(poly), c)) < 0:
                poly, n = list(reversed(poly)), mul(n, -1)
            fn = norm(n)
            oriented.append((poly, fn))
            if smooth is not None and soft is None:
                for p in poly:
                    key = tuple(round(v, 4) for v in p)
                    vert_normals.setdefault(key, []).append(fn)

        cos_thresh = (math.cos(math.radians(smooth))
                      if smooth is not None else None)
        for poly, fn in oriented:
            base = len(self.P)
            for p in poly:
                if soft is not None:
                    vn = norm(add(mul(fn, 1 - soft_mix),
                                  mul(norm(sub(p, soft)), soft_mix)))
                elif cos_thresh is not None:
                    near = [o for o in vert_normals[tuple(round(v, 4)
                                                          for v in p)]
                            if dot(fn, o) >= cos_thresh]
                    vn = norm(tuple(sum(o[k] for o in near) for k in range(3)))
                else:
                    vn = fn
                t = max(0.0, min(1.0, (p[1] - g0) / span))
                weight = sway(p) if callable(sway) else (sway or 0.0)
                self.P.append(p)
                self.N.append(vn)
                self.UV.append(self.palette.uv(color, t))
                self.W.append(max(0.0, min(1.0, weight)))
                self.B.append(int(self.flag_b))
            for k in range(1, len(poly) - 1):
                self.I += [base, base + k, base + k + 1]

    @staticmethod
    def _dedupe(poly):
        out = []
        for p in poly:
            if not out or dot(sub(p, out[-1]), sub(p, out[-1])) > 1e-14:
                out.append(p)
        while len(out) > 1 and dot(sub(out[0], out[-1]),
                                   sub(out[0], out[-1])) < 1e-14:
            out.pop()
        return out

    def tris(self):
        return (len(self.I) + len(self.DI) + len(self.CI)) // 3

    def ground(self):
        """Shift so min y is 0 and the x/z footprint is centred."""
        e = self.extents()
        fp = self.footprint or (e[0], e[1], e[4], e[5])
        d = (-(fp[0] + fp[1]) / 2, -e[2], -(fp[2] + fp[3]) / 2)
        self.base_ext = [e[i] + d[i // 2] for i in range(6)]
        for attr in ("P", "DP", "CP"):
            setattr(self, attr, [add(p, d) for p in getattr(self, attr)])
        self.solids = [[b[i] + d[i % 3] for i in range(6)] for b in self.solids]
        if self.footprint is not None:
            f = self.footprint
            self.footprint = (f[0] + d[0], f[1] + d[0], f[2] + d[2], f[3] + d[2])

    def write(self, out_dir, image_uri=None, nearest=False, unindexed=False):
        problems = _structural_problems(self)
        if problems:
            raise ValueError(f"model {self.name}: " + "; ".join(problems))
        os.makedirs(out_dir, exist_ok=True)
        if unindexed:
            P, N = [self.P[i] for i in self.I], [self.N[i] for i in self.I]
            UV, W = [self.UV[i] for i in self.I], [self.W[i] for i in self.I]
            B, I = [self.B[i] for i in self.I], list(range(len(P)))
        else:
            P, N, UV, W, B, I = self.P, self.N, self.UV, self.W, self.B, self.I
        has_cloth = any(w > 0.0 for w in W) or any(b != 255 for b in B)
        parts = [{
            "P": P, "N": N, "UV": UV, "I": I,
            "col": (W, B) if has_cloth else None,
            "image": image_uri or self.palette.image,
            "material": {"name": self.palette.name,
                         "pbrMetallicRoughness": {
                             "metallicFactor": 0,
                             "roughnessFactor": self.roughness}},
            "sampler": ({"magFilter": 9728, "minFilter": 9728} if nearest
                        else {"magFilter": 9729, "minFilter": 9987}),
            "short_indices": True,
        }]
        if self.DP:
            parts.append({
                "P": self.DP, "N": self.DN, "UV": self.DUV, "I": self.DI,
                "col": None, "image": self.decal_image,
                "material": {"name": "decal", "pbrMetallicRoughness": {
                    "metallicFactor": 0, "roughnessFactor": 0.6}},
                "sampler": {"magFilter": 9729, "minFilter": 9987},
                "short_indices": False})
        if self.CP:
            parts.append({
                "P": self.CP, "N": self.CN, "UV": self.CUV, "I": self.CI,
                "col": (self.CW, self.CB), "image": self.card_image,
                "material": {"name": "cutout", "alphaMode": "MASK",
                             "alphaCutoff": 0.5, "doubleSided": True,
                             "pbrMetallicRoughness": {
                                 "metallicFactor": 0,
                                 "roughnessFactor": 0.75}},
                "sampler": {"magFilter": 9729, "minFilter": 9987},
                "short_indices": False})

        blobs, views, accessors, primitives = [], [], [], []
        materials, textures, images, samplers = [], [], [], []
        offset = 0
        for part in parts:
            idx, P = part["I"], part["P"]
            big = not part["short_indices"] or len(P) > 65535
            items = [
                (b"".join(struct.pack("<3f", *p) for p in P), 34962),
                (b"".join(struct.pack("<2f", *t) for t in part["UV"]), 34962),
                (b"".join(struct.pack("<3f", *n) for n in part["N"]), 34962),
                (_padded(struct.pack("<%d%s" % (len(idx), "I" if big else "H"),
                                     *idx)), 34963),
            ]
            if part["col"] is not None:
                W, B = part["col"]
                items.append((b"".join(
                    struct.pack("<4B", 255, 255 - int(round(w * 64)), b, 255)
                    for w, b in zip(W, B)), 34962))
            view_base, accessor_base = len(views), len(accessors)
            for blob, target in items:
                views.append({"buffer": 0, "byteOffset": offset,
                              "byteLength": len(blob), "target": target})
                offset += len(blob)
                blobs.append(blob)
            accessors += [
                {"bufferView": view_base, "componentType": 5126,
                 "count": len(P), "type": "VEC3",
                 "min": [min(p[k] for p in P) for k in range(3)],
                 "max": [max(p[k] for p in P) for k in range(3)]},
                {"bufferView": view_base + 1, "componentType": 5126,
                 "count": len(P), "type": "VEC2"},
                {"bufferView": view_base + 2, "componentType": 5126,
                 "count": len(P), "type": "VEC3"},
                {"bufferView": view_base + 3,
                 "componentType": 5125 if big else 5123,
                 "count": len(idx), "type": "SCALAR"},
            ]
            attrs = {"POSITION": accessor_base, "TEXCOORD_0": accessor_base + 1,
                     "NORMAL": accessor_base + 2}
            if part["col"] is not None:
                attrs["COLOR_0"] = len(accessors)
                accessors.append(
                    {"bufferView": view_base + 4, "componentType": 5121,
                     "normalized": True, "count": len(P), "type": "VEC4"})
            material = part["material"]
            material["pbrMetallicRoughness"]["baseColorTexture"] = \
                {"index": len(textures)}
            primitives.append({"attributes": attrs,
                               "indices": accessor_base + 3,
                               "material": len(materials)})
            materials.append(material)
            textures.append({"sampler": len(samplers), "source": len(images)})
            images.append({"mimeType": "image/png",
                           "name": os.path.splitext(part["image"])[0],
                           "uri": part["image"]})
            samplers.append(part["sampler"])

        gltf = {
            "asset": {"generator": self.generator, "version": "2.0"},
            "scene": 0,
            "scenes": [{"name": "Scene", "nodes": [0]}],
            "nodes": [{"mesh": 0, "name": self.name}],
            "materials": materials,
            "meshes": [{"name": self.name, "primitives": primitives}],
            "textures": textures, "images": images, "samplers": samplers,
            "accessors": accessors, "bufferViews": views,
            "buffers": [{"byteLength": offset, "uri": self.name + ".bin"}],
        }
        with open(os.path.join(out_dir, self.name + ".bin"), "wb") as f:
            f.write(b"".join(blobs))
        if self.solids:
            collider = {"boxes": [[round(v, 3) for v in b]
                                  for b in self.solids]}
            collider.update(self.collider_extra)
            with open(os.path.join(out_dir, self.name + ".collider.json"),
                      "w") as f:
                json.dump(collider, f)
                f.write("\n")
        with open(os.path.join(out_dir, self.name + ".gltf"), "w") as f:
            json.dump(gltf, f, indent=2)
            f.write("\n")


def _padded(blob):
    return blob + b"\0" * (-len(blob) % 4)


def _structural_problems(m):
    problems = []
    if not m.P or not m.I:
        return ["no geometry"]
    for label, points, indices in (("mesh", m.P, m.I), ("decal", m.DP, m.DI),
                                   ("card", m.CP, m.CI)):
        if not points:
            continue
        if any(not math.isfinite(c) for p in points for c in p):
            problems.append(f"{label} has a non-finite position")
        if len(indices) % 3 or any(i < 0 or i >= len(points) for i in indices):
            problems.append(f"{label} indices do not name its vertices")
    return problems


def check_coplanar_zfight(m, eps=1e-3):
    """Count axis-aligned coplanar triangle pairs from different
    palette cells whose bounds overlap. Same-cell neighbours are the
    ordinary halves of a quad, so they don't count."""
    planes = {}
    for k in range(0, len(m.I), 3):
        idx = m.I[k:k + 3]
        p = [m.P[i] for i in idx]
        n = cross(sub(p[1], p[0]), sub(p[2], p[0]))
        if dot(n, n) < 1e-20:
            continue
        n = norm(n)
        ax = next((a for a in range(3) if abs(n[a]) > 0.999), -1)
        if ax < 0:
            continue
        o1, o2 = (ax + 1) % 3, (ax + 2) % 3
        rect = (min(q[o1] for q in p), max(q[o1] for q in p),
                min(q[o2] for q in p), max(q[o2] for q in p),
                m.palette.cell_of_uv(m.UV[idx[0]]))
        key = (ax, 1 if n[ax] > 0 else -1, round(p[0][ax] / eps))
        planes.setdefault(key, []).append(rect)
    hits = 0
    for rects in planes.values():
        for a in range(len(rects)):
            for b in range(a + 1, len(rects)):
                x, y = rects[a], rects[b]
                if x[4] != y[4] and min(x[1], y[1]) - max(x[0], y[0]) > 0.01 \
                        and min(x[3], y[3]) - max(x[2], y[2]) > 0.01:
                    hits += 1
    return hits


def validate_model(m):
    """Problems worth failing a build over; [] means clean. Degenerate
    polygons add() dropped count here rather than vanishing."""
    problems = _structural_problems(m)
    if problems:
        return problems
    if m.dropped_degenerate:
        problems.append(
            f"{m.dropped_degenerate} degenerate polygon(s) dropped")
    degenerate = 0
    for points, indices in ((m.P, m.I), (m.DP, m.DI), (m.CP, m.CI)):
        for k in range(0, len(indices), 3):
            p = [points[i] for i in indices[k:k + 3]]
            n = cross(sub(p[1], p[0]), sub(p[2], p[0]))
            if dot(n, n) < 1e-20:
                degenerate += 1
    if degenerate:
        problems.append(f"{degenerate} degenerate triangle(s) in the mesh")
    for label, values in (("normal", m.N), ("UV", m.UV)):
        if any(not math.isfinite(c) for v in values for c in v):
            problems.append(f"non-finite {label}")
    if any(abs(math.sqrt(dot(n, n)) - 1.0) > 1e-4 for n in m.N):
        problems.append("normal that is not unit length")
    hits = check_coplanar_zfight(m)
    if hits:
        problems.append(f"{hits} coplanar different-colour overlap(s)")
    for b in m.solids:
        if any(b[i + 3] <= b[i] for i in range(3)):
            problems.append("collider box with no volume")
            break
    return problems


def write_model(m, out_dir, ground=False, nearest=False, unindexed=False,
                strict=False):
    """Write the model, its palette, and any decal/card textures into
    out_dir[/group], and return a report dict. strict=True turns
    validate_model problems into an error instead of warnings."""
    if ground:
        m.ground()
    warnings = validate_model(m)
    if strict and warnings:
        raise ValueError(f"model {m.name}: " + "; ".join(warnings))
    out = os.path.join(out_dir, m.group) if m.group else out_dir
    os.makedirs(out, exist_ok=True)
    m.palette.write(os.path.join(out, m.palette.image))
    if m.decal_writer is not None:
        m.decal_writer(os.path.join(out, m.decal_image))
    if m.card_writer is not None:
        m.card_writer(os.path.join(out, m.card_image))
    for w in warnings:
        print(f"  [warning] {m.name}: {w}")
    m.write(out, nearest=nearest, unindexed=unindexed)
    e = m.extents()
    return {"name": m.name, "group": m.group, "tris": m.tris(),
            "size": (e[1] - e[0], e[3] - e[2], e[5] - e[4]),
            "warnings": warnings, "path": os.path.join(out, m.name + ".gltf")}


def print_report(report):
    for r in report:
        print("%-24s %5d tris  %5.2f x %5.2f x %5.2f" %
              (r["name"], r["tris"], *r["size"]))
    print("wrote %d models" % len(report))


def run(build):
    print_report(build())
