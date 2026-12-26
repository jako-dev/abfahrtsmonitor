#!/usr/bin/env python3
"""Render the display designs to PNG files.

Compiles tools/preview/preview.cpp against the firmware's own drawing code
(lib/display), runs it and turns each 128x32 frame into a picture that looks
like the LED matrix: one round dot per LED.

    pip install Pillow
    python3 esp32/tools/preview/render.py [output directory]

Needs a C++17 compiler (g++ or clang++) on the PATH.

Without an output directory, the pictures the README shows are refreshed in
docs/images/display/. With one, every scene of preview.cpp is written there,
including long names, cancellations and the status text, to look at a layout
change before flashing a device.
"""

import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
ESP32 = HERE.parent.parent
REPO = ESP32.parent
LIB = ESP32 / "lib" / "display" / "src"
# What lib/display uses of lib/core: the folding of accented letters.
CORE = ESP32 / "lib" / "core" / "src"

SCALE = 8          # picture pixels per LED
DOT = 0.82         # diameter of a lit LED, as a share of the pitch
OFF = (22, 22, 22)  # an unlit LED
FRAME = (38, 38, 38)
BORDER = 10

# The scenes the README shows.
README_SCENES = {
    "led_matrix",
    "bvg_platform",
    "bvg_compact",
    "bvg_platform_white",
    "bvg_platform_amber",
    "bvg_platform_red",
    "bvg_platform_green",
    "bvg_compact_custom",
    "vrr",
    "bogestra",
    "schwebebahn",
    "kvb",
    "mvg",
    "hochbahn",
    "vgf",
    "db",
    "sbahn_berlin",
    "london",
}


def build(workdir: Path) -> Path:
    compiler = shutil.which("g++") or shutil.which("clang++") or shutil.which("c++")
    if not compiler:
        sys.exit("No C++ compiler found (g++, clang++ or c++).")
    binary = workdir / "preview"
    sources = [str(HERE / "preview.cpp"), str(CORE / "core_text.cpp")]
    sources += sorted(str(p) for p in LIB.glob("*.cpp"))
    subprocess.run(
        [compiler, "-std=gnu++17", "-Wall", "-Wextra", "-O1", "-I", str(LIB), "-I", str(CORE),
         "-o", str(binary)]
        + sources,
        check=True,
    )
    return binary


def led_picture(ppm: Path) -> Image.Image:
    src = Image.open(ppm).convert("RGB")
    w, h = src.size
    out = Image.new("RGB", (w * SCALE + 2 * BORDER, h * SCALE + 2 * BORDER), FRAME)
    draw = ImageDraw.Draw(out)
    draw.rectangle(
        [BORDER, BORDER, BORDER + w * SCALE - 1, BORDER + h * SCALE - 1], fill=(0, 0, 0)
    )
    pad = SCALE * (1 - DOT) / 2
    px = src.load()
    for y in range(h):
        for x in range(w):
            color = px[x, y]
            x0 = BORDER + x * SCALE + pad
            y0 = BORDER + y * SCALE + pad
            box = [x0, y0, x0 + SCALE * DOT, y0 + SCALE * DOT]
            draw.ellipse(box, fill=color if color != (0, 0, 0) else OFF)
    return out


def main() -> None:
    everything = len(sys.argv) > 1
    outdir = Path(sys.argv[1]) if everything else REPO / "docs" / "images" / "display"
    outdir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        tmpdir = Path(tmp)
        binary = build(tmpdir)
        frames = tmpdir / "frames"
        frames.mkdir()
        subprocess.run([str(binary), str(frames)], check=True)
        written = set()
        for ppm in sorted(frames.glob("*.ppm")):
            if not everything and ppm.stem not in README_SCENES:
                continue
            written.add(ppm.stem)
            target = outdir / (ppm.stem + ".png")
            led_picture(ppm).save(target, optimize=True)
            print(target)
        missing = README_SCENES - written
        if missing:
            sys.exit("preview.cpp no longer renders: " + ", ".join(sorted(missing)))


if __name__ == "__main__":
    main()
