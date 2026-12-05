#!/usr/bin/env python3
"""Build the idle breath sheet in Aseprite JSON.

The loaf is cropped out of the painting and scaled to 156 pixels wide, which
is the size the dial showed before the padded sheet. Each frame moves the top
of the back by whole pixels and leaves the face, paws, and tail where they
are. A second row is the same breath with the eyelids one pixel thicker.

Run: uv run --with pillow --with numpy python tools/make_idle.py
"""

import json
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "art" / "anim"
FRAME_W = 156
SHIFTS = [0, 2, 2, 4, 4, 4, 2, 2]
DURATIONS = [220, 100, 100, 110, 280, 110, 100, 100]


def compose() -> np.ndarray:
    body = Image.open(ROOT / "art" / "layers" / "cat-body.png").convert("RGBA")
    tail = Image.open(ROOT / "art" / "layers" / "tail.png").convert("RGBA")
    cat = Image.new("RGBA", body.size)
    cat.alpha_composite(body)
    cat.alpha_composite(tail)
    arr = np.array(cat)
    ys, xs = np.where(arr[:, :, 3] > 0)
    pad = 8
    crop = cat.crop(
        (
            max(0, int(xs.min()) - pad),
            max(0, int(ys.min()) - pad),
            min(cat.width, int(xs.max()) + 1 + pad),
            min(cat.height, int(ys.max()) + 1 + pad),
        )
    )
    height = round(crop.size[1] * FRAME_W / crop.size[0])
    return np.array(crop.resize((FRAME_W, height), Image.Resampling.NEAREST))


def breath(src: np.ndarray, shift: int) -> np.ndarray:
    out = src.copy()
    if shift == 0:
        return out
    height, width = src.shape[:2]
    for x in range(width):
        opaque = np.where(src[:, x, 3] > 0)[0]
        if len(opaque) == 0:
            continue
        along = x / width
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
        band_end = min(crest + 10, height)
        column = out[:, x].copy()
        for y in range(crest - local, band_end):
            source_y = y + local
            if 0 <= y < height and 0 <= source_y < height:
                column[y] = src[source_y, x]
        out[:, x] = column
    return out


def sleep(src: np.ndarray) -> np.ndarray:
    """Hold the rest pose with the eye line two pixels thicker."""
    out = src.copy()
    height, width = src.shape[:2]
    x0, x1 = int(width * 0.28), int(width * 0.55)
    y0, y1 = int(height * 0.34), int(height * 0.50)
    for y in range(y0, y1):
        for x in range(x0, x1):
            pixel = src[y, x]
            if pixel[3] == 0:
                continue
            if int(pixel[0]) + int(pixel[1]) + int(pixel[2]) >= 140:
                continue
            for step in (1, 2):
                below = y + step
                if below < height and out[below, x, 3] > 0:
                    out[below, x] = pixel
    return out


def blink(src: np.ndarray) -> np.ndarray:
    """Thicken the closed eye line by one pixel. The nose stays as painted."""
    out = src.copy()
    height, width = src.shape[:2]
    x0, x1 = int(width * 0.28), int(width * 0.55)
    y0, y1 = int(height * 0.36), int(height * 0.48)
    for y in range(y0, y1):
        for x in range(x0, x1):
            pixel = src[y, x]
            if pixel[3] == 0:
                continue
            if int(pixel[0]) + int(pixel[1]) + int(pixel[2]) >= 150:
                continue
            below = y + 1
            if below < height and out[below, x, 3] > 0:
                out[below, x] = pixel
    return out


def entry(name: str, index: int, row: int, duration: int, frame_h: int) -> dict:
    return {
        "filename": name,
        "frame": {"x": index * FRAME_W, "y": row * frame_h, "w": FRAME_W, "h": frame_h},
        "rotated": False,
        "trimmed": False,
        "spriteSourceSize": {"x": 0, "y": 0, "w": FRAME_W, "h": frame_h},
        "sourceSize": {"w": FRAME_W, "h": frame_h},
        "duration": duration,
    }


def main() -> None:
    src = compose()
    frame_h = src.shape[0]
    breathed = [breath(src, shift) for shift in SHIFTS]
    blinked = [blink(frame) for frame in breathed]
    asleep = sleep(src)
    sheet = Image.new("RGBA", (FRAME_W * len(SHIFTS), frame_h * 3))
    frames = []
    for index, frame in enumerate(breathed):
        sheet.paste(Image.fromarray(frame), (index * FRAME_W, 0))
        frames.append(entry(f"breath-{index}", index, 0, DURATIONS[index], frame_h))
    for index, frame in enumerate(blinked):
        sheet.paste(Image.fromarray(frame), (index * FRAME_W, frame_h))
        frames.append(entry(f"blink-{index}", index, 1, DURATIONS[index], frame_h))
    sheet.paste(Image.fromarray(asleep), (0, frame_h * 2))
    frames.append(entry("sleep", 0, 2, 1000, frame_h))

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
                {"name": "sleep", "from": len(SHIFTS) * 2, "to": len(SHIFTS) * 2, "direction": "forward"},
            ],
        },
    }
    (OUT / "idle.json").write_text(json.dumps(data, indent=2) + "\n")
    print(f"wrote {sheet.width}×{sheet.height} {len(frames)} frames")


if __name__ == "__main__":
    main()
