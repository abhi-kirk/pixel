#!/usr/bin/env python3
"""Bake the idle sheet from the Rive mesh.

The body and the tail are separate paintings. Rive lifts the back and sways
the tail tip, then this script writes art/anim/idle.png for the player.
The frame is 164×141: eight pixels of room above the loaf and eight to the
right, so the rise and the sway stay inside the sheet. The loaf's bottom
stays on the same floor line as the 156×133 pose.

Run: uv run --with pillow --with numpy python tools/make_idle.py
"""

import json
import os
import shutil
import subprocess
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
RIVE_DIR = ROOT / "art" / "rive"
OUT = ROOT / "art" / "anim"
FRAME_W = 164
FRAME_H = 141
DURATIONS = [220, 100, 100, 110, 280, 110, 100, 100] * 2
RED = "FFFF0000"
BLUE = "FF0000FF"


def rive_bin() -> str:
    found = os.environ.get("RIVE") or shutil.which("rive")
    if found:
        return found
    home = Path.home() / ".rive" / "bin" / "rive"
    if home.exists():
        return str(home)
    raise SystemExit("rive is not installed")


def crops() -> None:
    body = np.array(Image.open(ROOT / "art" / "layers" / "cat-body.png").convert("RGBA"))
    tail = np.array(Image.open(ROOT / "art" / "layers" / "tail.png").convert("RGBA"))
    both = np.maximum(body[:, :, 3], tail[:, :, 3])
    ys, xs = np.where(both > 0)
    pad = 8
    x0 = max(0, int(xs.min()) - pad)
    y0 = max(0, int(ys.min()) - pad)
    x1 = min(body.shape[1], int(xs.max()) + 1 + pad)
    y1 = min(body.shape[0], int(ys.max()) + 1 + pad)
    Image.fromarray(body[y0:y1, x0:x1]).save(RIVE_DIR / "body.png")
    Image.fromarray(tail[y0:y1, x0:x1]).save(RIVE_DIR / "tail.png")


def set_color(value: str) -> None:
    scene = RIVE_DIR / "scene.rml"
    text = scene.read_text()
    start = text.index('colorValue="') + len('colorValue="')
    end = text.index('"', start)
    scene.write_text(text[:start] + value + text[end:])


def shoot(bin_path: str, color: str, dest: Path, advance_ms: int) -> None:
    set_color(color)
    dest.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(
        [
            bin_path,
            str(RIVE_DIR),
            f"--screenshot={dest}",
            f"--advance={advance_ms}ms",
            f"--viewport={FRAME_W}x{FRAME_H}",
        ],
        check=True,
        stdout=subprocess.DEVNULL,
    )


def unkey(red_path: Path, blue_path: Path) -> Image.Image:
    red = np.array(Image.open(red_path).convert("RGBA")).astype(np.float32)
    blue = np.array(Image.open(blue_path).convert("RGBA")).astype(np.float32)
    coverage = 1.0 - np.clip((red[:, :, 0] - blue[:, :, 0]) / 255.0, 0, 1)
    out = np.zeros_like(red)
    solid = coverage > 0.04
    safe = np.maximum(coverage, 1e-4)
    out[:, :, 0] = np.where(solid, np.clip(blue[:, :, 0] / safe, 0, 255), 0)
    out[:, :, 1] = np.where(solid, np.clip(red[:, :, 1] / safe, 0, 255), 0)
    out[:, :, 2] = np.where(solid, np.clip(red[:, :, 2] / safe, 0, 255), 0)
    out[:, :, 3] = np.where(solid, np.clip(coverage * 255.0, 0, 255), 0)
    return Image.fromarray(out.astype(np.uint8), "RGBA")


def entry(name: str, index: int, duration: int) -> dict:
    return {
        "filename": name,
        "frame": {"x": index * FRAME_W, "y": 0, "w": FRAME_W, "h": FRAME_H},
        "rotated": False,
        "trimmed": False,
        "spriteSourceSize": {"x": 0, "y": 0, "w": FRAME_W, "h": FRAME_H},
        "sourceSize": {"w": FRAME_W, "h": FRAME_H},
        "duration": duration,
    }


def main() -> None:
    crops()
    bin_path = rive_bin()
    work = RIVE_DIR / "build" / "frames"
    mids = []
    along = 0
    for duration in DURATIONS:
        mids.append(along + duration // 2)
        along += duration

    frames = []
    sheet = Image.new("RGBA", (FRAME_W * (len(DURATIONS) + 1), FRAME_H))
    entries = []
    for index, mid in enumerate(mids):
        shoot(bin_path, RED, work / f"r{index:02d}.png", mid)
        shoot(bin_path, BLUE, work / f"b{index:02d}.png", mid)
        frame = unkey(work / f"r{index:02d}.png", work / f"b{index:02d}.png")
        frames.append(frame)
        sheet.paste(frame, (index * FRAME_W, 0))
        entries.append(entry(f"breath-{index}", index, DURATIONS[index]))

    shoot(bin_path, RED, work / "r-sleep.png", 0)
    shoot(bin_path, BLUE, work / "b-sleep.png", 0)
    asleep = unkey(work / "r-sleep.png", work / "b-sleep.png")
    sheet.paste(asleep, (len(DURATIONS) * FRAME_W, 0))
    entries.append(entry("sleep", len(DURATIONS), 1000))

    OUT.mkdir(parents=True, exist_ok=True)
    sheet.save(OUT / "idle.png")
    breath_last = len(DURATIONS) - 1
    data = {
        "frames": entries,
        "meta": {
            "app": "rive",
            "version": "1.12",
            "image": "idle.png",
            "format": "RGBA8888",
            "size": {"w": sheet.width, "h": sheet.height},
            "scale": "1",
            "frameTags": [
                {"name": "breath", "from": 0, "to": breath_last, "direction": "forward"},
                {"name": "sleep", "from": len(DURATIONS), "to": len(DURATIONS), "direction": "forward"},
            ],
        },
    }
    (OUT / "idle.json").write_text(json.dumps(data, indent=2) + "\n")
    set_color(RED)
    print(f"wrote {sheet.width}×{sheet.height} {len(entries)} frames")


if __name__ == "__main__":
    main()
