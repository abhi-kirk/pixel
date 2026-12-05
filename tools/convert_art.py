#!/usr/bin/env python3
"""Convert video clips and open-porthole skies into prototype assets and firmware tables.

Run: uv run --with pillow --with numpy --with opencv-python-headless python tools/convert_art.py

- Extracts 15 FPS 240x240 baseline Q75 JPEGs from art/clips/idle.mp4 into
  art/anim/idle/ and packs them into src/gfx/idle_jpg_data.cpp.
- Fits art/skies/{clear,cloud,rain,snow,dusk,night}.jpg into the crossbar-free
  circular window cutout (convex hull of the glass hole in art/layers/shell.png)
  with a recessed inner rim shadow, emitting 240x240 RGBA overlays for the
  browser player and tight RGB565 sprites with chroma key 0xF81F for firmware.
"""

import io
import json
from pathlib import Path

import cv2
import numpy as np
from PIL import Image, ImageFilter

ROOT = Path(__file__).resolve().parents[1]
ART = ROOT / "art"
OUT = ROOT / "src" / "gfx"
KEY = 0xF81F
SKIES = ["clear", "cloud", "rain", "snow", "dusk", "night"]
IDLE_FPS = 15
JPEG_QUALITY = 75


def rgb565(r: int, g: int, b: int) -> int:
    value = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
    if value == KEY:
        value = KEY - 1
    return value


def pixels_565(image: Image.Image) -> list[int]:
    rgba = image.convert("RGBA")
    raw = rgba.tobytes()
    values = []
    for i in range(0, len(raw), 4):
        r, g, b, a = raw[i : i + 4]
        values.append(KEY if a < 128 else rgb565(r, g, b))
    return values


def write_u16(path: Path, tables: list[tuple[str, list[int]]]) -> None:
    lines = ["#include <stdint.h>", ""]
    for name, values in tables:
        lines.append(f"extern const uint16_t {name}[{len(values)}] = {{")
        row = []
        for value in values:
            row.append(f"0x{value:04X}")
            if len(row) == 16:
                lines.append("  " + ", ".join(row) + ",")
                row = []
        if row:
            lines.append("  " + ", ".join(row) + ",")
        lines.append("};")
        lines.append("")
    path.write_text("\n".join(lines))


def write_jpg_blob(path: Path, frames: list[bytes]) -> tuple[int, list[int]]:
    offsets = [0]
    blob = bytearray()
    for frame in frames:
        blob.extend(frame)
        offsets.append(len(blob))

    lines = ["#include <stdint.h>", ""]
    lines.append(f"extern const uint32_t kIdleJpgOffsets[{len(offsets)}] = {{")
    for i in range(0, len(offsets), 8):
        chunk = ", ".join(str(v) for v in offsets[i : i + 8])
        lines.append(f"  {chunk},")
    lines.append("};")
    lines.append("")
    lines.append(f"extern const uint8_t kIdleJpgData[{len(blob)}] = {{")
    for i in range(0, len(blob), 16):
        chunk = ", ".join(f"0x{b:02X}" for b in blob[i : i + 16])
        lines.append(f"  {chunk},")
    lines.append("};")
    lines.append("")
    path.write_text("\n".join(lines))
    return len(blob), offsets


def build_windows() -> tuple[list[tuple[str, list[int]]], dict[str, int]]:
    shell = Image.open(ART / "layers" / "shell.png").convert("RGBA")
    sa = np.array(shell)[:, :, 3]
    hole = (sa < 128).astype(np.uint8) * 255
    contours, _ = cv2.findContours(hole, cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_SIMPLE)
    hull = cv2.convexHull(np.vstack(contours))

    porthole_1024 = np.zeros((1024, 1024), dtype=np.uint8)
    cv2.fillConvexPoly(porthole_1024, hull, 255)
    kernel = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (9, 9))
    porthole_1024 = cv2.dilate(porthole_1024, kernel, iterations=1)

    ys, xs = np.where(porthole_1024 > 0)
    x0, y0, x1, y1 = int(xs.min()), int(ys.min()), int(xs.max()) + 1, int(ys.max()) + 1
    pw, ph = x1 - x0, y1 - y0

    mask_1024 = Image.fromarray(porthole_1024).filter(ImageFilter.GaussianBlur(2.0))
    dist = cv2.distanceTransform((porthole_1024 > 128).astype(np.uint8), cv2.DIST_L2, 5)
    yy, xx = np.mgrid[0:1024, 0:1024]
    cx, cy = (x0 + x1) / 2.0, (y0 + y1) / 2.0
    rim_shade = 0.52 + 0.48 * np.clip(dist / 26.0, 0.0, 1.0)
    tl = np.clip(((cx - xx) / (pw * 0.5) + (cy - yy) / (ph * 0.5)) * 0.5, 0.0, 1.0)
    rim_shade = np.clip(rim_shade - tl * (1.0 - np.clip(dist / 48.0, 0.0, 1.0)) * 0.25, 0.35, 1.0)

    mask_240 = np.array(mask_1024.resize((240, 240), Image.Resampling.LANCZOS))
    wy, wx = np.where(mask_240 >= 128)
    wx0, wy0 = int(wx.min()), int(wy.min())
    wx1, wy1 = int(wx.max()) + 1, int(wy.max()) + 1
    win_box = {
        "x": wx0,
        "y": wy0,
        "w": wx1 - wx0,
        "h": wy1 - wy0,
        "cx": (wx0 + wx1) // 2,
        "cy": (wy0 + wy1) // 2,
        "rx": (wx1 - wx0) // 2,
        "ry": (wy1 - wy0) // 2,
    }

    tables = []
    for name in SKIES:
        src = Image.open(ART / "skies" / f"{name}.jpg").convert("RGB")
        fitted = src.resize((pw, ph), Image.Resampling.LANCZOS)
        canvas = np.zeros((1024, 1024, 4), dtype=np.uint8)
        patch = np.array(fitted).astype(np.float32) * rim_shade[y0:y1, x0:x1, None]
        canvas[y0:y1, x0:x1, :3] = np.clip(patch, 0, 255).astype(np.uint8)
        canvas[:, :, 3] = np.array(mask_1024)
        out_240 = Image.fromarray(canvas, "RGBA").resize((240, 240), Image.Resampling.LANCZOS)
        out_240.save(ART / "layers" / f"window-{name}.png")
        crop = out_240.crop((wx0, wy0, wx1, wy1))
        tables.append((f"kWindow{name.capitalize()}", pixels_565(crop)))

    return tables, win_box


def build_idle_clip() -> list[bytes]:
    clip_path = ART / "clips" / "idle.mp4"
    cap = cv2.VideoCapture(str(clip_path))
    fps = cap.get(cv2.CAP_PROP_FPS)
    raw_frames = []
    while True:
        ok, frame = cap.read()
        if not ok:
            break
        raw_frames.append(cv2.cvtColor(frame, cv2.COLOR_BGR2RGB))
    cap.release()
    if not raw_frames:
        raise SystemExit(f"failed to read frames from {clip_path}")

    dur = len(raw_frames) / fps
    target_n = round(dur * IDLE_FPS)
    indices = [
        min(len(raw_frames) - 1, round(i * (len(raw_frames) - 1) / max(1, target_n - 1)))
        for i in range(target_n)
    ]
    if len(indices) > 2:
        indices = indices[:-1]

    out_dir = ART / "anim" / "idle"
    out_dir.mkdir(parents=True, exist_ok=True)
    for old in out_dir.glob("f*.jpg"):
        old.unlink()

    jpg_frames: list[bytes] = []
    for idx, fi in enumerate(indices):
        im = Image.fromarray(raw_frames[fi]).resize((240, 240), Image.Resampling.LANCZOS)
        buf = io.BytesIO()
        im.save(buf, format="JPEG", quality=JPEG_QUALITY, progressive=False, subsampling="4:2:0", optimize=True)
        data = buf.getvalue()
        jpg_frames.append(data)
        (out_dir / f"f{idx:03d}.jpg").write_bytes(data)

    (out_dir / "meta.json").write_text(
        json.dumps({"count": len(jpg_frames), "fps": IDLE_FPS}, indent=2) + "\n"
    )
    return jpg_frames


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    for stale in ("room_data.cpp", "cat_data.cpp", "exterior_data.cpp", "prop_data.cpp", "idle_data.cpp"):
        path = OUT / stale
        if path.exists():
            path.unlink()

    windows, win_box = build_windows()
    write_u16(OUT / "window_data.cpp", windows)

    jpg_frames = build_idle_clip()
    blob_size, offsets = write_jpg_blob(OUT / "idle_jpg_data.cpp", jpg_frames)

    win_px = win_box["w"] * win_box["h"]
    win_syms = ", ".join(name for name, _ in windows)
    header = f"""#pragma once
#include <stdint.h>

constexpr int kRoomW = 240;
constexpr int kRoomH = 240;
constexpr int kCatX = 34;
constexpr int kCatY = 89;
constexpr int kCatW = 156;
constexpr int kCatH = 133;
constexpr uint16_t kCatKey = 0x{KEY:04X};

constexpr int kWinX = {win_box['x']};
constexpr int kWinY = {win_box['y']};
constexpr int kWinW = {win_box['w']};
constexpr int kWinH = {win_box['h']};
constexpr int kWinCx = {win_box['cx']};
constexpr int kWinCy = {win_box['cy']};
constexpr int kWinRx = {win_box['rx']};
constexpr int kWinRy = {win_box['ry']};

constexpr int kSkyCount = {len(SKIES)};
constexpr int kIdleCount = {len(jpg_frames)};
constexpr int kIdleFps = {IDLE_FPS};

extern const uint16_t kWindowClear[{win_px}];
extern const uint16_t kWindowCloud[{win_px}];
extern const uint16_t kWindowRain[{win_px}];
extern const uint16_t kWindowSnow[{win_px}];
extern const uint16_t kWindowDusk[{win_px}];
extern const uint16_t kWindowNight[{win_px}];
extern const uint16_t* const kWindows[kSkyCount];

extern const uint32_t kIdleJpgOffsets[{len(offsets)}];
extern const uint8_t kIdleJpgData[{blob_size}];
"""
    (OUT / "sprites.h").write_text(header)

    tables = f"""#include "sprites.h"

const uint16_t* const kWindows[kSkyCount] = {{{win_syms}}};
"""
    (OUT / "frame_tables.cpp").write_text(tables)

    avg_kb = blob_size / len(jpg_frames) / 1024.0
    print(
        f"windows {len(windows)} ({win_box['w']}x{win_box['h']} at {win_box['x']},{win_box['y']}, "
        f"{len(windows) * win_px * 2 / 1024:.1f} KB) · "
        f"idle {len(jpg_frames)} frames @ {IDLE_FPS} fps ({blob_size / 1024:.1f} KB, avg {avg_kb:.2f} KB/f)"
    )


if __name__ == "__main__":
    main()
