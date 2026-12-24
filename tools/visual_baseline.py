#!/usr/bin/env python3
"""Survey a game at named points, then rank what actually changed.

    python3 tools/visual_baseline.py capture --manifest survey.json \
        --out baselines/before --jobs 4
    python3 tools/visual_baseline.py capture --manifest survey.json \
        --out baselines/after --jobs 4
    python3 tools/visual_baseline.py diff baselines/before baselines/after \
        --out baselines/report

The manifest is the game's: named points, a seed, and a command template
that renders one point deterministically.

    {"seed": 1337,
     "command": "./game --survey {point} --seed {seed} --frozen --shot {out}",
     "points": [{"name": "valley/ridge-north", "args": {"time": "dusk"}},
                "valley/lake"]}

Capture is resumable, because a dense survey is thousands of points and
the machine doing it has other work. Diff ranks by percent of pixels
changed and writes BEFORE | AFTER | PIXEL DIFF for the changed ones, so a
refactor that claims zero drift has to show 0.000% and a fix that moved
something shows the worst point first.

Standard library only, PNG included: the game copy needed numpy and Pillow
on whichever machine had them. 8-bit RGB/RGBA/grey, non-interlaced, which
is what screenshot encoders write; anything else is named, not guessed at.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import html
import json
import shutil
import struct
import subprocess
import sys
import time
import zlib
from dataclasses import dataclass
from pathlib import Path

# --------------------------------------------------------------------- png

@dataclass
class Image:
    width: int
    height: int
    rgba: bytes


def read_png(path: Path) -> Image:
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG")
    at, idat, header = 8, b"", None
    while at + 8 <= len(data):
        length, kind = struct.unpack(">I4s", data[at:at + 8])
        chunk = data[at + 8:at + 8 + length]
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", chunk)
        elif kind == b"IDAT":
            idat += chunk
        elif kind == b"IEND":
            break
        at += 12 + length
    if header is None:
        raise ValueError(f"{path}: no IHDR")
    width, height, depth, colour, _, _, interlace = header
    channels = {0: 1, 2: 3, 4: 2, 6: 4}.get(colour)
    if depth != 8 or channels is None or interlace:
        raise ValueError(
            f"{path}: PNG depth {depth} colour {colour} interlace {interlace} "
            "is outside the 8-bit non-interlaced subset screenshots use")
    raw = zlib.decompress(idat)
    stride = width * channels
    out = bytearray(height * stride)
    previous = bytearray(stride)
    at = 0
    for y in range(height):
        kind = raw[at]
        line = bytearray(raw[at + 1:at + 1 + stride])
        at += 1 + stride
        for i in range(stride):
            left = line[i - channels] if i >= channels else 0
            up = previous[i]
            corner = previous[i - channels] if i >= channels else 0
            if kind == 1:
                line[i] = (line[i] + left) & 0xFF
            elif kind == 2:
                line[i] = (line[i] + up) & 0xFF
            elif kind == 3:
                line[i] = (line[i] + (left + up) // 2) & 0xFF
            elif kind == 4:
                p = left + up - corner
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - corner)
                line[i] = (line[i] + (left if pa <= pb and pa <= pc
                                      else up if pb <= pc else corner)) & 0xFF
            elif kind:
                raise ValueError(f"{path}: PNG filter {kind}")
        out[y * stride:(y + 1) * stride] = line
        previous = line
    if channels == 4:
        return Image(width, height, bytes(out))
    rgba = bytearray(width * height * 4)
    for i in range(width * height):
        src = out[i * channels:(i + 1) * channels]
        if channels == 3:
            rgba[i * 4:i * 4 + 4] = src + b"\xff"
        elif channels == 1:
            rgba[i * 4:i * 4 + 4] = src * 3 + b"\xff"
        else:
            rgba[i * 4:i * 4 + 4] = src[:1] * 3 + src[1:]
    return Image(width, height, bytes(rgba))


def write_png(path: Path, image: Image) -> None:
    def chunk(kind: bytes, payload: bytes) -> bytes:
        return (struct.pack(">I", len(payload)) + kind + payload +
                struct.pack(">I", zlib.crc32(kind + payload) & 0xFFFFFFFF))

    stride = image.width * 4
    raw = b"".join(b"\0" + image.rgba[y * stride:(y + 1) * stride]
                   for y in range(image.height))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", image.width, image.height,
                                     8, 6, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw, 6))
        + chunk(b"IEND", b""))


# ------------------------------------------------------------------- diff

@dataclass
class PointDiff:
    name: str
    status: str                 # same changed missing extra size error
    changed_pixels: int = 0
    total_pixels: int = 0
    max_delta: int = 0
    reason: str = ""

    @property
    def percent(self) -> float:
        return (100.0 * self.changed_pixels / self.total_pixels
                if self.total_pixels else 0.0)


def compare(name: str, before: Image, after: Image, tolerance: int,
            diff_path: Path | None = None) -> PointDiff:
    if (before.width, before.height) != (after.width, after.height):
        return PointDiff(name, "size",
                         reason=f"{before.width}x{before.height} -> "
                                f"{after.width}x{after.height}")
    total = before.width * before.height
    if before.rgba == after.rgba:
        return PointDiff(name, "same", 0, total, 0)
    changed = max_delta = 0
    diff = bytearray(total * 4) if diff_path else None
    a, b = before.rgba, after.rgba
    for i in range(total):
        at = i * 4
        delta = max(abs(a[at + c] - b[at + c]) for c in range(4))
        max_delta = max(max_delta, delta)
        if delta > tolerance:
            changed += 1
            if diff is not None:
                diff[at:at + 4] = bytes((255, 40, 180, 255))
        elif diff is not None:
            grey = (a[at] + a[at + 1] + a[at + 2]) // 9
            diff[at:at + 4] = bytes((grey, grey, grey, 255))
    if diff_path and changed:
        write_png(diff_path, Image(before.width, before.height, bytes(diff)))
    return PointDiff(name, "changed" if changed else "same", changed, total,
                     max_delta)


def diff_dirs(before: Path, after: Path, out: Path, tolerance: int,
              jobs: int) -> list[PointDiff]:
    names = sorted(
        {str(p.relative_to(before))[:-4] for p in before.rglob("*.png")} |
        {str(p.relative_to(after))[:-4] for p in after.rglob("*.png")})

    def one(name: str) -> PointDiff:
        a, b = before / f"{name}.png", after / f"{name}.png"
        if not a.exists():
            return PointDiff(name, "extra", reason="only in after")
        if not b.exists():
            return PointDiff(name, "missing", reason="only in before")
        try:
            return compare(name, read_png(a), read_png(b), tolerance,
                           out / "assets" / name / "diff.png")
        except (OSError, ValueError, zlib.error) as error:
            return PointDiff(name, "error", reason=str(error))

    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
        results = list(pool.map(one, names))
    for result in results:
        if result.status in ("changed", "size"):
            for label, root in (("before", before), ("after", after)):
                source = root / f"{result.name}.png"
                if source.exists():
                    target = out / "assets" / result.name / f"{label}.png"
                    target.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(source, target)
    order = {"changed": 0, "size": 1, "missing": 2, "extra": 3,
             "error": 4, "same": 5}
    return sorted(results, key=lambda r: (order[r.status], -r.percent, r.name))


def render_report(results: list[PointDiff], tolerance: int) -> str:
    changed = [r for r in results if r.status == "changed"]
    total_changed = sum(r.changed_pixels for r in results)
    total_pixels = sum(r.total_pixels for r in results)
    drift = 100.0 * total_changed / total_pixels if total_pixels else 0.0
    other = [r for r in results if r.status not in ("changed", "same")]
    cards = []
    for r in changed:
        base = f"assets/{html.escape(r.name)}"
        cards.append(f"""
<section><h2>{html.escape(r.name)}
<span>{r.percent:.3f}% changed &middot; {r.changed_pixels:,} pixels
&middot; max delta {r.max_delta}</span></h2>
<div class="sheet">
<figure><img src="{base}/before.png"><figcaption>BEFORE</figcaption></figure>
<figure><img src="{base}/after.png"><figcaption>AFTER</figcaption></figure>
<figure><img src="{base}/diff.png"><figcaption>PIXEL DIFF</figcaption></figure>
</div></section>""")
    notes = "".join(
        f"<li><b>{r.status.upper()}</b> {html.escape(r.name)} "
        f"{html.escape(r.reason)}</li>" for r in other)
    verdict = ("Zero drift." if not changed and not other else
               f"{len(changed)} of {len(results)} points changed.")
    return f"""<!doctype html><meta charset="utf-8">
<title>Visual baseline diff</title><style>
body{{font:15px/1.5 system-ui,sans-serif;margin:40px;background:#14181f;color:#e8ecf3}}
h1{{font-size:28px;margin:0 0 6px}} .summary{{color:#aab4c4;margin-bottom:28px}}
.drift{{font-size:44px;font-weight:750;letter-spacing:-.02em}}
section{{margin:0 0 36px}} h2{{font-size:18px}} h2 span{{color:#8b96a8;
font-size:13px;font-weight:500;margin-left:10px}}
.sheet{{display:grid;grid-template-columns:repeat(3,1fr);gap:12px}}
figure{{margin:0}} img{{width:100%;border-radius:8px;background:#222}}
figcaption{{color:#8b96a8;font-size:11px;letter-spacing:.1em;margin-top:5px}}
li{{color:#c8d0de}}</style>
<h1>Visual baseline</h1>
<div class="drift">{drift:.3f}%</div>
<div class="summary">{verdict} {len(results)} points, channel tolerance
{tolerance}, ranked worst first.</div>
{('<ul>' + notes + '</ul>') if notes else ''}
{''.join(cards)}
"""


# ---------------------------------------------------------------- capture

def load_manifest(path: Path) -> dict:
    manifest = json.loads(path.read_text())
    points = []
    for point in manifest.get("points", []):
        if isinstance(point, str):
            point = {"name": point}
        name = point["name"]
        if ".." in Path(name).parts or Path(name).is_absolute():
            raise ValueError(f"point name escapes the baseline: {name}")
        points.append(point)
    if not points:
        raise ValueError("manifest has no points")
    manifest["points"] = points
    return manifest


def capture(args) -> int:
    manifest = load_manifest(Path(args.manifest))
    command = args.command or manifest.get("command", "")
    if not command:
        print("visual_baseline: no command in the manifest or --command",
              file=sys.stderr)
        return 2
    seed = args.seed if args.seed is not None else manifest.get("seed", 1337)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    # The manifest travels with the baseline, so an after run can be checked
    # against what before actually asked for rather than today's file.
    (out / "manifest.json").write_text(json.dumps(
        {**manifest, "seed": seed, "command": command,
         "captured": time.strftime("%Y-%m-%dT%H:%M:%S")}, indent=2) + "\n")

    def one(point: dict) -> tuple[str, str]:
        target = out / f"{point['name']}.png"
        if target.exists() and not args.force:
            return point["name"], "kept"
        target.parent.mkdir(parents=True, exist_ok=True)
        values = {"point": point["name"], "out": str(target),
                  "seed": str(seed), **{k: str(v) for k, v in
                                        point.get("args", {}).items()}}
        text = command
        for key, value in values.items():
            text = text.replace("{" + key + "}", value)
        if "{" in text:
            return point["name"], f"unfilled placeholder in: {text}"
        run = subprocess.run(text, shell=True, capture_output=True, text=True,
                             timeout=args.timeout)
        if run.returncode or not target.exists():
            tail = (run.stdout + run.stderr).splitlines()[-6:]
            return point["name"], f"exit {run.returncode}: " + " | ".join(tail)
        return point["name"], "captured"

    with concurrent.futures.ThreadPoolExecutor(
            max_workers=max(1, args.jobs)) as pool:
        results = list(pool.map(one, manifest["points"]))
    failures = [(n, r) for n, r in results if r not in ("captured", "kept")]
    kept = sum(r == "kept" for _, r in results)
    print(f"visual baseline: {len(results) - kept - len(failures)} captured, "
          f"{kept} already there, {len(failures)} failed")
    for name, reason in failures:
        print(f"  FAIL {name}: {reason}")
    return 1 if failures else 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="mode", required=True)
    cap = sub.add_parser("capture")
    cap.add_argument("--manifest", required=True)
    cap.add_argument("--out", required=True)
    cap.add_argument("--command", default="")
    cap.add_argument("--seed", type=int)
    cap.add_argument("--jobs", type=int, default=4)
    cap.add_argument("--timeout", type=float, default=300)
    cap.add_argument("--force", action="store_true",
                     help="recapture points that already exist")
    dif = sub.add_parser("diff")
    dif.add_argument("before")
    dif.add_argument("after")
    dif.add_argument("--out", required=True)
    dif.add_argument("--tolerance", type=int, default=8)
    dif.add_argument("--jobs", type=int, default=4)
    dif.add_argument("--fail-over-pct", type=float,
                     help="exit 1 when total drift is over this")
    args = parser.parse_args(argv)
    if args.mode == "capture":
        return capture(args)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    results = diff_dirs(Path(args.before), Path(args.after), out,
                        args.tolerance, args.jobs)
    (out / "index.html").write_text(render_report(results, args.tolerance))
    total = sum(r.total_pixels for r in results)
    drift = (100.0 * sum(r.changed_pixels for r in results) / total
             if total else 0.0)
    for r in results:
        if r.status != "same":
            print(f"{r.status.upper():<8} {r.name:<36} {r.percent:8.3f}%  "
                  f"{r.reason}")
    print(f"visual baseline: {len(results)} points, {drift:.3f}% drift, "
          f"report {out / 'index.html'}")
    bad = any(r.status in ("missing", "size", "error") for r in results)
    if bad:
        return 1
    if args.fail_over_pct is not None and drift > args.fail_over_pct:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
