#!/usr/bin/env python3
"""Separate the tail curl with OpenCV GrabCut.

Run: uv run --with opencv-python-headless python tools/split_tail.py
"""

from pathlib import Path

import cv2
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "art" / "cat.jpg"
OUT = ROOT / "art" / "layers"

# The curl, in the 1024 painting. GrabCut treats this rectangle as the search area.
TAIL_RECT = (530, 630, 280, 120)


def main() -> None:
    bgr = cv2.imread(str(SRC))
    if bgr is None:
        raise SystemExit(f"could not read {SRC}")
    mask = np.zeros(bgr.shape[:2], np.uint8)
    bgd = np.zeros((1, 65), np.float64)
    fgd = np.zeros((1, 65), np.float64)
    cv2.grabCut(bgr, mask, TAIL_RECT, bgd, fgd, 5, cv2.GC_INIT_WITH_RECT)
    tail = (mask == cv2.GC_FGD) | (mask == cv2.GC_PR_FGD)

    src = Image.open(SRC).convert("RGBA")
    arr = np.array(src)
    bg = arr[0, 0, :3].astype(int)
    dist = (
        np.abs(arr[:, :, 0].astype(int) - bg[0])
        + np.abs(arr[:, :, 1].astype(int) - bg[1])
        + np.abs(arr[:, :, 2].astype(int) - bg[2])
    )
    cat = dist > 90
    tail &= cat
    body = cat & ~tail

    OUT.mkdir(parents=True, exist_ok=True)
    for name, keep in (("tail", tail), ("cat-body", body)):
        layer = arr.copy()
        layer[:, :, 3] = np.where(keep, 255, 0)
        Image.fromarray(layer).save(OUT / f"{name}.png")
        print(f"{name} {int(keep.sum())} px")


if __name__ == "__main__":
    main()
