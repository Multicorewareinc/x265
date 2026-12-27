#!/usr/bin/env python3
"""Small deterministic multiview smoke test with recent FFmpeg MV-HEVC decoder.

Run: python source/test/multiview-main10-smoke.py --x265 /path/to/x265 --depth 10
Use --depth 8 to exercise the existing Multiview Main path.
This test makes synthetic separate, side-by-side, and top/bottom 4:2:0 files
with unequal left/right values, including all 10-bit low-order bits.
"""
import argparse
from array import array
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


WIDTH, HEIGHT, FRAMES = 320, 192, 12


def plane_bytes(samples, depth):
    data = array("B" if depth == 8 else "H", samples)
    if depth > 8 and sys.byteorder != "little":
        data.byteswap()
    return data.tobytes()


def fixture(frame, eye, depth):
    limit_shift = 10 - depth
    planes = []
    for p, (w, h) in enumerate(
        [(WIDTH, HEIGHT), (WIDTH // 2, HEIGHT // 2), (WIDTH // 2, HEIGHT // 2)]
    ):
        values = []
        for y in range(h):
            for x in range(w):
                v = 96 + ((x * 2 + y * 3 + frame * 17 + eye * 19 + p * 37) % 820)
                if p == 0 and 20 + frame <= y < 50 + frame:
                    if 16 + eye * 128 <= x < 72 + eye * 128:
                        v = 220 + eye * 480 + frame
                values.append(v >> limit_shift)
        planes.append((w, h, plane_bytes(values, depth)))
    return planes


def prepare(directory, depth):
    files = {name: (directory / (name + ".yuv")).open("wb")
             for name in ("left", "right", "sbs", "tb")}
    try:
        for frame in range(FRAMES):
            views = [fixture(frame, eye, depth) for eye in (0, 1)]
            for eye, name in enumerate(("left", "right")):
                for _, _, data in views[eye]:
                    files[name].write(data)
            for a, b in zip(*views):
                w, h, left = a
                _, _, right = b
                row_bytes = w * (2 if depth > 8 else 1)
                for y in range(h):
                    lo = y * row_bytes
                    hi = lo + row_bytes
                    files["sbs"].write(left[lo:hi])
                    files["sbs"].write(right[lo:hi])
                files["tb"].write(left)
                files["tb"].write(right)
    finally:
        for file in files.values():
            file.close()


def run():
    cli = argparse.ArgumentParser()
    cli.add_argument("--x265", required=True)
    cli.add_argument("--ffmpeg", default="ffmpeg")
    cli.add_argument("--depth", type=int, choices=(8, 10), default=10)
    args = cli.parse_args()
    x265 = str(Path(args.x265).resolve())
    ffmpeg = shutil.which(args.ffmpeg)
    if not ffmpeg:
        raise RuntimeError("A recent FFmpeg with multiview decoding is required.")
    depth = args.depth
    profile = "main10" if depth == 10 else "main"
    pix_fmt = "yuv420p10le" if depth == 10 else "yuv420p"
    with tempfile.TemporaryDirectory() as path:
        directory = Path(path)
        prepare(directory, depth)
        references = [(directory / (n + ".yuv")).read_bytes()
                      for n in ("left", "right")]
        assert references[0] != references[1]
        for name, form, names in (
            ("separate", 0, ("left", "right")),
            ("sbs", 1, ("sbs",)),
            ("tb", 2, ("tb",)),
        ):
            config = directory / "views.cfg"
            config.write_text(
                "--num-views 2\n--format %d\n" % form
                + "".join('--input "%s.yuv"\n' % n for n in names),
                encoding="ascii",
            )
            command = [
                x265, "--multiview-config", "views.cfg",
                "--input-res", "%dx%d" % (WIDTH, HEIGHT), "--input-csp", "i420",
                "--input-depth", str(depth), "--output-depth", str(depth),
                "--profile", profile, "--fps", "90", "--frames", str(FRAMES),
                "--preset", "ultrafast", "--pools", "2", "--frame-threads", "1",
                "--bframes", "0", "--keyint", "12", "--no-open-gop", "--no-scenecut",
                "--lossless", "--output", "output.hevc",
            ]
            subprocess.run(command, cwd=directory, check=True, timeout=120)
            for eye in (0, 1):
                decoded = subprocess.check_output(
                    [ffmpeg, "-v", "error", "-threads", "2", "-i", "output.hevc",
                     "-map", "0:v:0:vidx:%d" % eye, "-pix_fmt", pix_fmt,
                     "-f", "rawvideo", "pipe:1"],
                    cwd=directory, timeout=120,
                )
                if decoded != references[eye]:
                    raise AssertionError("%s view %d mismatch" % (name, eye))
            print("%s: %d lossless paired %d-bit frames PASS" % (name, FRAMES, depth))


if __name__ == "__main__":
    run()
