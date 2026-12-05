#!/usr/bin/env python3
"""Build the idle breath sheet in Aseprite JSON.

The loaf is the painted cat at the dial's 156×133 size. Each frame moves the
top of the back by whole pixels and leaves the face, paws, and tail where
they are. A second row is the same breath with the eyelids one pixel thicker.

Run: uv run --with pillow --with numpy python tools/make_idle.py
"""

import json
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "art" / "anim"
FRAME_W = 156
FRAME_H = 133
# Content box of the loaf inside the 156×133 frame.
CONTENT = (44, 39, 78, 58)
SHIFTS = [0, 1, 1, 2, 2, 2, 1, 1]
DURATIONS = [220, 100, 100, 110, 280, 110, 100, 100]


def compose() -> np.ndarray:
    body = Image.open(ROOT / "art" / "layers" / "cat-body.png").convert("RGBA")
    tail = Image.open(ROOT / "art" / "layers" / "tail.png").convert("RGBA")
    cat = Image.new("RGBA", body.size)
    cat.alpha_composite(body)
    cat.alpha_composite(tail)
    return np.array(cat.resize((FRAME_W, FRAME_H), Image.Resampling.NEAREST))


def breath(src: np.ndarray, shift: int) -> np.ndarray:
    out = src.copy()
    if shift == 0:
        return out
    height, width = src.shape[:2]
    left, top, box_w, box_h = CONTENT
    for x in range(width):
        opaque = np.where(src[:, x, 3] > 0)[0]
        if len(opaque) == 0:
            continue
        along = (x - left) / box_w
        if not 0.52 <= along <= 1.0:
            continue
        weight = (along - 0.52) / 0.26
        weight = max(0.0, min(1.0, weight))
        weight = weight * weight * (3 - 2 * weight)
        if along > 0.90:
            weight *= max(0.0, 1 - (along - 0.90) / 0.12)
        local = int(round(shift * weight))
        if local == 0:
            continue
        crest = int(opaque[0])
        band_end = min(crest + 5, height)
        column = out[:, x].copy()
        for y in range(crest - local, band_end):
            source_y = y + local
            if 0 <= y < height and 0 <= source_y < height:
                column[y] = src[source_y, x]
        out[:, x] = column
    return out


def blink(src: np.ndarray) -> np.ndarray:
    """Thicken the closed eye line by one pixel. The nose stays as painted."""
    out = src.copy()
    height = src.shape[0]
    for y in range(58, 64):
        for x in range(56, 78):
            pixel = src[y, x]
            if pixel[3] == 0:
                continue
            if int(pixel[0]) + int(pixel[1]) + int(pixel[2]) >= 170:
                continue
            below = y + 1
            if below < height and out[below, x, 3] > 0:
                out[below, x] = pixel
    return out


def entry(name: str, index: int, row: int, duration: int) -> dict:
    return {
        "filename": name,
        "frame": {"x": index * FRAME_W, "y": row * FRAME_H, "w": FRAME_W, "h": FRAME_H},
        "rotated": False,
        "trimmed": False,
        "spriteSourceSize": {"x": 0, "y": 0, "w": FRAME_W, "h": FRAME_H},
        "sourceSize": {"w": FRAME_W, "h": FRAME_H},
        "duration": duration,
    }


def main() -> None:
    src = compose()
    breathed = [breath(src, shift) for shift in SHIFTS]
    blinked = [blink(frame) for frame in breathed]
    sheet = Image.new("RGBA", (FRAME_W * len(SHIFTS), FRAME_H * 2))
    frames = []
    for index, frame in enumerate(breathed):
        sheet.paste(Image.fromarray(frame), (index * FRAME_W, 0))
        frames.append(entry(f"breath-{index}", index, 0, DURATIONS[index]))
    for index, frame in enumerate(blinked):
        sheet.paste(Image.fromarray(frame), (index * FRAME_W, FRAME_H))
        frames.append(entry(f"blink-{index}", index, 1, DURATIONS[index]))

    OUT.mkdir(parents=True, exist_ok=True)
    sheet.save(OUT / "idle.png")
    data = {
        "frames": frames,
        "meta": {
            "app": "https://www.aseprite.org/",
            "version": "1.3",
            "image": "idle.png",
            "format": "RGBA8888",
            "size": {"w": sheet.width, "h": sheet.height},
            "scale": "1",
            "frameTags": [
                {"name": "breath", "from": 0, "to": len(SHIFTS) - 1, "direction": "forward"},
                {
                    "name": "blink",
                    "from": len(SHIFTS),
                    "to": len(SHIFTS) * 2 - 1,
                    "direction": "forward",
                },
            ],
        },
    }
    (OUT / "idle.json").write_text(json.dumps(data, indent=2) + "\n")
    print(f"wrote {sheet.width}×{sheet.height} {len(frames)} frames")


if __name__ == "__main__":
    main()
