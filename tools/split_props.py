#!/usr/bin/env python3
"""Lift the bowl and plant off the room shell."""

from pathlib import Path

from PIL import Image, ImageFilter

ROOT = Path(__file__).resolve().parents[1]
ART = ROOT / "art"
OUT = ART / "layers"

BOWL = (140, 640, 100, 58)


def bowl_mask(size) -> Image.Image:
    mask = Image.new("L", size, 0)
    mp = mask.load()
    bx, by, rx, ry = BOWL
    for y in range(by - ry, by + ry + 1):
        for x in range(bx - rx, bx + rx + 1):
            if 0 <= x < size[0] and 0 <= y < size[1] and ((x - bx) / rx) ** 2 + ((y - by) / ry) ** 2 <= 1:
                mp[x, y] = 255
    return mask


def plant_mask(src: Image.Image) -> Image.Image:
    px = src.load()
    w, h = src.size
    mask = Image.new("L", src.size, 0)
    mp = mask.load()
    for y in range(100, 380):
        for x in range(640, 1000):
            r, g, b = px[x, y][:3]
            if g + 8 >= r and g > 55 and g + 5 >= b:
                mp[x, y] = 255
    grown = mask.filter(ImageFilter.MaxFilter(3))
    gp = grown.load()
    for y in range(100, 380):
        for x in range(640, 1000):
            if gp[x, y]:
                mp[x, y] = 255
    for y in range(348, 522):
        for x in range(742, 860):
            r, g, b = px[x, y][:3]
            if r < 50 and g < 40:
                continue
            if r < 100 and g < 70 and b < 45 and x < 760:
                continue
            mp[x, y] = 255
    return mask


def cut_sprite(src: Image.Image, mask: Image.Image) -> Image.Image:
    sprite = Image.new("RGBA", src.size, (0, 0, 0, 0))
    sprite.paste(src.convert("RGBA"), mask=mask)
    return sprite


def fill_holes(image: Image.Image, mask: Image.Image) -> None:
    px = image.load()
    mp = mask.load()
    w, h = image.size
    holes = [(x, y) for y in range(h) for x in range(w) if mp[x, y]]
    for x, y in holes:
        found = None
        for dist in range(1, 120):
            if y > 530:
                candidates = ((x - dist, y), (x + dist, y), (x, y - dist))
            else:
                candidates = ((x - dist, y), (x + dist, y), (x, y - dist))
            for xx, yy in candidates:
                if 0 <= xx < w and 0 <= yy < h and not mp[xx, yy] and px[xx, yy][3]:
                    found = px[xx, yy]
                    break
            if found:
                break
        if found:
            px[x, y] = found


def main() -> None:
    room = Image.open(ART / "room.jpg").convert("RGBA")
    shell = Image.open(OUT / "shell.png").convert("RGBA")
    bowl = bowl_mask(room.size)
    plant = plant_mask(room)
    both = Image.new("L", room.size, 0)
    bp = both.load()
    for mask in (bowl, plant):
        mp = mask.load()
        for y in range(room.size[1]):
            for x in range(room.size[0]):
                if mp[x, y]:
                    bp[x, y] = 255
    cut_sprite(room, bowl).save(OUT / "bowl.png")
    cut_sprite(room, plant).save(OUT / "plant.png")
    fill_holes(shell, both)
    shell.save(OUT / "shell.png")
    print("wrote bowl, plant, and a shell with those spots filled")


if __name__ == "__main__":
    main()
