#!/usr/bin/env python3
"""Turn the painted room and cat into RGB565 tables for the Dial."""

from collections import deque
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
ART = ROOT / "art"
OUT = ROOT / "src" / "gfx"

CAT_W = 156


def rgb565(r: int, g: int, b: int) -> int:
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


def write_u16(path: Path, name: str, values: list[int]) -> None:
    lines = [f"#include <stdint.h>", f"extern const uint16_t {name}[{len(values)}] = {{"]
    row = []
    for i, value in enumerate(values):
        row.append(f"0x{value:04X}")
        if len(row) == 16:
            lines.append("  " + ", ".join(row) + ",")
            row = []
    if row:
        lines.append("  " + ", ".join(row) + ",")
    lines.append("};")
    lines.append("")
    path.write_text("\n".join(lines))


def cut_cat(src: Image.Image) -> tuple[Image.Image, Image.Image]:
    w, h = src.size
    px = src.load()
    bg = px[0, 0]

    def dist(color: tuple[int, int, int]) -> int:
        return abs(color[0] - bg[0]) + abs(color[1] - bg[1]) + abs(color[2] - bg[2])

    seen = bytearray(w * h)
    mask = bytearray(w * h)
    queue = deque()
    for x in range(w):
        queue.append((x, 0))
        queue.append((x, h - 1))
    for y in range(h):
        queue.append((0, y))
        queue.append((w - 1, y))
    while queue:
        x, y = queue.popleft()
        index = y * w + x
        if seen[index]:
            continue
        seen[index] = 1
        if dist(px[x, y]) > 90:
            continue
        mask[index] = 1
        if x > 0:
            queue.append((x - 1, y))
        if x + 1 < w:
            queue.append((x + 1, y))
        if y > 0:
            queue.append((x, y - 1))
        if y + 1 < h:
            queue.append((x, y + 1))

    minx, maxx, miny, maxy = w, 0, h, 0
    for y in range(h):
        row = y * w
        for x in range(w):
            if not mask[row + x]:
                minx = min(minx, x)
                maxx = max(maxx, x)
                miny = min(miny, y)
                maxy = max(maxy, y)

    crop = src.crop((minx, miny, maxx + 1, maxy + 1))
    alpha = Image.new("L", crop.size, 0)
    ap = alpha.load()
    for y in range(crop.size[1]):
        for x in range(crop.size[0]):
            if not mask[(y + miny) * w + (x + minx)]:
                ap[x, y] = 255
    nh = max(1, round(crop.size[1] * CAT_W / crop.size[0]))
    crop = crop.resize((CAT_W, nh), Image.Resampling.LANCZOS)
    alpha = alpha.resize((CAT_W, nh), Image.Resampling.LANCZOS)
    return crop, alpha


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    room = Image.open(ART / "room.jpg").convert("RGB").resize((240, 240), Image.Resampling.LANCZOS)
    cat, alpha = cut_cat(Image.open(ART / "cat.jpg").convert("RGB"))

    room_px = []
    rp = room.load()
    for y in range(240):
        for x in range(240):
            room_px.append(rgb565(*rp[x, y]))

    cat_px = []
    cp = cat.load()
    ap = alpha.load()
    for y in range(cat.size[1]):
        for x in range(cat.size[0]):
            r, g, b = cp[x, y]
            pink = r > 160 and b > 90 and g < 90 and r > g + 70
            if ap[x, y] < 200 or pink:
                cat_px.append(0xF81F)
            else:
                cat_px.append(rgb565(r, g, b))

    write_u16(OUT / "room_data.cpp", "kRoom565", room_px)
    write_u16(OUT / "cat_data.cpp", "kCat565", cat_px)

    header = f"""#pragma once
#include <stdint.h>

constexpr int kRoomW = 240;
constexpr int kRoomH = 240;
constexpr int kCatW = {cat.size[0]};
constexpr int kCatH = {cat.size[1]};
constexpr int kCatX = {(240 - cat.size[0]) // 2 - 8};
constexpr int kCatY = {240 - cat.size[1] - 18};
constexpr uint16_t kCatKey = 0xF81F;

extern const uint16_t kRoom565[{len(room_px)}];
extern const uint16_t kCat565[{len(cat_px)}];
"""
    (OUT / "sprites.h").write_text(header)
    print(f"room {len(room_px)} cat {cat.size[0]}x{cat.size[1]} at {header.splitlines()[6].strip()} {header.splitlines()[7].strip()}")


if __name__ == "__main__":
    main()
