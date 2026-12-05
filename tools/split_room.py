#!/usr/bin/env python3
"""Cut the painted room into a shell and window exteriors."""

from pathlib import Path

from PIL import Image, ImageEnhance, ImageFilter

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "art" / "room.jpg"
OUT = ROOT / "art" / "layers"

# Inner glass of the round window, measured on the 1024 source.
CX, CY, R = 224, 210, 156
OUTER = 186
MULLION = 12


def is_wood(r: int, g: int, b: int) -> bool:
    return r > g > b - 8 and (r - b) > 25 and b < 150


def glass_mask(src: Image.Image) -> Image.Image:
    px = src.load()
    mask = Image.new("L", src.size, 0)
    mp = mask.load()
    w, h = src.size
    for y in range(h):
        for x in range(w):
            dx = x - CX
            dy = y - CY
            dist2 = dx * dx + dy * dy
            if dist2 > OUTER * OUTER:
                continue
            r, g, b = px[x, y]
            on_bar = abs(dx) <= MULLION or abs(dy) <= MULLION
            wood = is_wood(r, g, b)
            if on_bar and wood:
                continue
            view = b > r + 12 or g > r + 8
            if dist2 > R * R and not view:
                continue
            mp[x, y] = 255
    # Pull in the daylight pixels that sit on the glass edge of each bar.
    grown = mask.filter(ImageFilter.MaxFilter(3))
    gp = grown.load()
    for y in range(h):
        for x in range(w):
            if not gp[x, y] or mp[x, y]:
                continue
            r, g, b = px[x, y]
            if is_wood(r, g, b) and (abs(x - CX) <= MULLION + 4 or abs(y - CY) <= MULLION + 4):
                continue
            if (x - CX) ** 2 + (y - CY) ** 2 > (R + 6) ** 2:
                continue
            mp[x, y] = 255
    return mask


def exterior(clear: Image.Image, kind: str) -> Image.Image:
    img = clear.copy()
    if kind == "clear":
        return img
    if kind == "cloud":
        img = ImageEnhance.Color(img).enhance(0.35)
        img = ImageEnhance.Brightness(img).enhance(1.15)
        return img
    if kind == "rain":
        img = exterior(clear, "cloud")
        px = img.load()
        w, h = img.size
        for i in range(28):
            x = CX - R + 12 + (i * 11) % (R * 2 - 20)
            y0 = CY - R + (i * 17) % (R * 2)
            for t in range(18):
                xx, yy = x - t // 3, y0 + t
                if 0 <= xx < w and 0 <= yy < h and px[xx, yy][3]:
                    px[xx, yy] = (186, 214, 232, 255)
        return img
    if kind == "snow":
        img = exterior(clear, "cloud")
        px = img.load()
        w, h = img.size
        for i in range(40):
            x = CX - R + (i * 19) % (R * 2)
            y = CY - R + (i * 29) % (R * 2)
            if 0 <= x < w and 0 <= y < h and px[x, y][3]:
                px[x, y] = (255, 255, 255, 255)
        return img
    if kind == "dusk":
        px = img.load()
        w, h = img.size
        for y in range(h):
            for x in range(w):
                r, g, b, a = px[x, y]
                if a:
                    px[x, y] = (min(255, int(r * 1.05 + 30)), int(g * 0.72), int(b * 0.55), a)
        return img
    if kind == "night":
        px = img.load()
        w, h = img.size
        for y in range(h):
            for x in range(w):
                r, g, b, a = px[x, y]
                if a:
                    px[x, y] = (int(r * 0.18), int(g * 0.22 + 8), int(b * 0.38 + 16), a)
        return img
    raise SystemExit(kind)


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    src = Image.open(SRC).convert("RGB")
    mask = glass_mask(src)
    clear = Image.new("RGBA", src.size, (0, 0, 0, 0))
    clear.paste(src, mask=mask)
    shell = src.convert("RGBA")
    sp = shell.load()
    mp = mask.load()
    w, h = src.size
    for y in range(h):
        for x in range(w):
            if mp[x, y]:
                sp[x, y] = (0, 0, 0, 0)
    for kind in ("clear", "cloud", "rain", "snow", "dusk", "night"):
        exterior(clear, kind).save(OUT / f"exterior-{kind}.png")
    shell.save(OUT / "shell.png")
    print(f"wrote layers to {OUT}")


if __name__ == "__main__":
    main()
