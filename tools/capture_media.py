#!/usr/bin/env python3
"""Capture grids and marketing clip cuts, without a game's own copy.

    capture_media.py grid --out sheet.png [--cols 3] [--cell 480x270] shot*.png
    capture_media.py clip --out clip.mp4 --start 12.5 --seconds 8 [--vertical] in.mov

Both shell out to ffmpeg and refuse to guess when it isn't installed, since
a silently empty output file is worse than a clear error at release time.
Steam upload deliberately isn't here. Cartographer's packaging, the donor
the gaps file names, ad-hoc signs a .app and carries no app or depot ids
at all, so there's nothing tested to extract; writing SteamPipe manifests
that no steamcmd has ever read would be inventing a release step.
"""

import argparse
import math
import shutil
import subprocess
import sys
from pathlib import Path


def ffmpeg():
    exe = shutil.which("ffmpeg")
    if not exe:
        raise SystemExit("capture_media: ffmpeg isn't on PATH")
    return exe


def run(args):
    result = subprocess.run(args, capture_output=True, text=True)
    if result.returncode:
        sys.stderr.write(result.stderr[-2000:])
        raise SystemExit(f"capture_media: ffmpeg failed ({result.returncode})")


def grid(args):
    shots = [Path(p) for p in args.inputs]
    missing = [str(p) for p in shots if not p.is_file()]
    if missing:
        raise SystemExit("capture_media: no such capture: " + ", ".join(missing))
    try:
        cell_w, cell_h = (int(v) for v in args.cell.lower().split("x"))
    except ValueError:
        raise SystemExit(f"capture_media: --cell wants WxH, got {args.cell!r}")
    if cell_w <= 0 or cell_h <= 0 or args.cols <= 0:
        raise SystemExit("capture_media: --cell and --cols have to be positive")
    cols = min(args.cols, len(shots))
    rows = math.ceil(len(shots) / cols)
    # Each capture fits its cell without cropping: a grid is for comparing
    # captures, so cutting the edges off one to fill a cell hides the thing
    # somebody opened the sheet to look at.
    parts = []
    for i in range(len(shots)):
        parts.append(
            f"[{i}:v]scale={cell_w}:{cell_h}:force_original_aspect_ratio=decrease,"
            f"pad={cell_w}:{cell_h}:(ow-iw)/2:(oh-ih)/2:color={args.background},"
            f"setsar=1[c{i}]")
    layout = "|".join(
        f"{(i % cols) * cell_w}_{(i // cols) * cell_h}" for i in range(len(shots)))
    labels = "".join(f"[c{i}]" for i in range(len(shots)))
    if len(shots) == 1:
        filt = parts[0].replace("[c0]", "[out]")
    else:
        filt = ";".join(parts + [
            f"{labels}xstack=inputs={len(shots)}:layout={layout}:"
            f"fill={args.background}[out]"])
    cmd = [ffmpeg(), "-y", "-loglevel", "error"]
    for shot in shots:
        cmd += ["-i", str(shot)]
    cmd += ["-filter_complex", filt, "-map", "[out]", "-frames:v", "1",
            str(args.out)]
    Path(args.out).parent.mkdir(parents=True, exist_ok=True)
    run(cmd)
    print(f"{args.out}: {cols}x{rows} grid of {len(shots)} capture(s)")


def clip(args):
    source = Path(args.input)
    if not source.is_file():
        raise SystemExit(f"capture_media: no such video: {source}")
    if args.seconds <= 0 or args.start < 0:
        raise SystemExit("capture_media: --seconds has to be positive")
    # Seek before the input for speed, then cut exactly: -ss alone lands on
    # a keyframe, which is how a clip ends up starting a beat early.
    cmd = [ffmpeg(), "-y", "-loglevel", "error", "-ss", str(args.start),
           "-i", str(source), "-t", str(args.seconds)]
    filters = []
    if args.vertical:
        # Centre crop to 9:16, the shape every short-form feed wants. Width
        # comes from the height so an already-vertical source passes through
        # uncropped rather than getting narrower.
        filters.append("crop='min(iw,ih*9/16)':ih")
    if args.width:
        filters.append(f"scale={args.width}:-2")
    if filters:
        cmd += ["-vf", ",".join(filters)]
    if args.mute:
        cmd.append("-an")
    # H.264 in mp4 plays everywhere a marketing clip gets posted; the
    # default encoder for the container doesn't always.
    cmd += ["-c:v", "libx264", "-pix_fmt", "yuv420p", "-movflags", "+faststart"]
    if not args.mute:
        cmd += ["-c:a", "aac"]
    Path(args.out).parent.mkdir(parents=True, exist_ok=True)
    cmd.append(str(args.out))
    run(cmd)
    print(f"{args.out}: {args.seconds}s from {args.start}s"
          f"{' vertical' if args.vertical else ''}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    g = sub.add_parser("grid", help="tile captures into one contact sheet")
    g.add_argument("--out", required=True)
    g.add_argument("--cols", type=int, default=3)
    g.add_argument("--cell", default="480x270")
    g.add_argument("--background", default="0x10131a")
    g.add_argument("inputs", nargs="+")
    g.set_defaults(fn=grid)
    c = sub.add_parser("clip", help="cut one clip out of a longer capture")
    c.add_argument("--out", required=True)
    c.add_argument("--start", type=float, default=0.0)
    c.add_argument("--seconds", type=float, required=True)
    c.add_argument("--vertical", action="store_true", help="centre crop to 9:16")
    c.add_argument("--width", type=int, default=0)
    c.add_argument("--mute", action="store_true")
    c.add_argument("input")
    c.set_defaults(fn=clip)
    args = parser.parse_args()
    args.fn(args)


if __name__ == "__main__":
    main()
