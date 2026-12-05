#!/usr/bin/env python3
"""Convert video clips and open-porthole skies into prototype assets and firmware tables.

Run: uv run --with pillow --with numpy --with opencv-python-headless python tools/convert_art.py

- Extracts 240x240 baseline Q72 JPEGs from art/clips/<name>.mp4 into
  art/anim/<name>/ and packs each clip into src/gfx/clip_<name>_data.cpp.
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
JPEG_QUALITY = 72

# (name, fps, loop, start_frame, end_frame_or_None)
CLIPS = [
    ("idle", 14, True, 0, None),
    ("sleep", 10, True, 0, None),
    ("focus", 10, True, 0, None),
    ("pet", 12, False, 0, 138),
    ("eat", 12, False, 0, 140),
    ("play", 12, False, 24, 128),
    ("stretch", 12, False, 0, 142),
    ("glance", 12, False, 4, 142),
    ("quake", 12, False, 0, None),
]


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


def write_clip_cpp(path: Path, sym: str, frames: list[bytes]) -> tuple[int, int]:
    offsets = [0]
    blob = bytearray()
    for frame in frames:
        blob.extend(frame)
        offsets.append(len(blob))

    lines = ["#include <stdint.h>", ""]
    lines.append(f"extern const uint32_t k{sym}JpgOffsets[{len(offsets)}] = {{")
    for i in range(0, len(offsets), 8):
        chunk = ", ".join(str(v) for v in offsets[i : i + 8])
        lines.append(f"  {chunk},")
    lines.append("};")
    lines.append("")
    lines.append(f"extern const uint8_t k{sym}JpgData[{len(blob)}] = {{")
    for i in range(0, len(blob), 16):
        chunk = ", ".join(f"0x{b:02X}" for b in blob[i : i + 16])
        lines.append(f"  {chunk},")
    lines.append("};")
    lines.append("")
    path.write_text("\n".join(lines))
    return len(blob), len(offsets)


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

    crop_base = Image.open(ART / "base_scene.png").convert("RGB").resize((240, 240), Image.Resampling.LANCZOS)
    base_buf = io.BytesIO()
    crop_base.save(base_buf, format="JPEG", quality=JPEG_QUALITY, progressive=False, subsampling="4:2:0", optimize=True)
    base_jpg = Image.open(io.BytesIO(base_buf.getvalue())).convert("RGB").crop((wx0, wy0, wx1, wy1))
    base_raw = base_jpg.tobytes()
    base_vals = [rgb565(base_raw[i], base_raw[i + 1], base_raw[i + 2]) for i in range(0, len(base_raw), 3)]
    tables.append(("kWindowBase", base_vals))

    return tables, win_box


def build_clip(name: str, target_fps: int, loop: bool, start_f: int, end_f: int | None) -> list[bytes]:
    clip_path = ART / "clips" / f"{name}.mp4"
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

    s = max(0, min(start_f, len(raw_frames) - 2))
    e = len(raw_frames) if end_f is None else max(s + 2, min(end_f, len(raw_frames)))
    span = raw_frames[s:e]

    dur = len(span) / fps
    target_n = max(4, round(dur * target_fps))
    indices = [
        min(len(span) - 1, round(i * (len(span) - 1) / max(1, target_n - 1)))
        for i in range(target_n)
    ]
    if loop and len(indices) > 2:
        indices = indices[:-1]

    out_dir = ART / "anim" / name
    out_dir.mkdir(parents=True, exist_ok=True)
    for old in out_dir.glob("f*.jpg"):
        old.unlink()

    jpg_frames: list[bytes] = []
    for idx, fi in enumerate(indices):
        im = Image.fromarray(span[fi]).resize((240, 240), Image.Resampling.LANCZOS)
        buf = io.BytesIO()
        im.save(
            buf,
            format="JPEG",
            quality=JPEG_QUALITY,
            progressive=False,
            subsampling="4:2:0",
            optimize=True,
        )
        data = buf.getvalue()
        jpg_frames.append(data)
        (out_dir / f"f{idx:03d}.jpg").write_bytes(data)

    (out_dir / "meta.json").write_text(
        json.dumps({"count": len(jpg_frames), "fps": target_fps, "loop": loop}, indent=2) + "\n"
    )
    return jpg_frames


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    for stale in (
        "room_data.cpp",
        "cat_data.cpp",
        "exterior_data.cpp",
        "prop_data.cpp",
        "idle_data.cpp",
        "idle_jpg_data.cpp",
    ):
        path = OUT / stale
        if path.exists():
            path.unlink()

    windows, win_box = build_windows()
    write_u16(OUT / "window_data.cpp", windows)

    clip_infos = []
    total_bytes = 0
    total_frames = 0
    manifest = {}
    for name, target_fps, loop, start_f, end_f in CLIPS:
        sym = name.capitalize()
        frames = build_clip(name, target_fps, loop, start_f, end_f)
        blob_size, offset_count = write_clip_cpp(OUT / f"clip_{name}_data.cpp", sym, frames)
        total_bytes += blob_size
        total_frames += len(frames)
        clip_infos.append((name, sym, len(frames), target_fps, loop, blob_size, offset_count))
        manifest[name] = {"count": len(frames), "fps": target_fps, "loop": loop}
        print(
            f"  {name:8s}: {len(frames):3d}f @ {target_fps:2d}fps "
            f"({'loop' if loop else 'once'}) -> {blob_size / 1024:6.1f} KB "
            f"({blob_size / len(frames) / 1024:.2f} KB/f)"
        )

    (ART / "anim" / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")

    win_px = win_box["w"] * win_box["h"]
    win_syms = ", ".join(name for name, _ in windows if name != "kWindowBase")

    enum_lines = []
    for i, (name, sym, *_rest) in enumerate(clip_infos):
        suffix = " = 0" if i == 0 else ""
        enum_lines.append(f"    kClip{sym}{suffix},")

    extern_lines = []
    for _name, sym, _fc, _fps, _loop, blob_size, offset_count in clip_infos:
        extern_lines.append(f"extern const uint32_t k{sym}JpgOffsets[{offset_count}];")
        extern_lines.append(f"extern const uint8_t k{sym}JpgData[{blob_size}];")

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

enum ClipId : uint8_t {{
{chr(10).join(enum_lines)}
    kClipCount,
}};

struct ClipMeta {{
    const uint8_t* data;
    const uint32_t* offsets;
    uint16_t frameCount;
    uint8_t fps;
    bool loop;
}};

extern const uint16_t kWindowClear[{win_px}];
extern const uint16_t kWindowCloud[{win_px}];
extern const uint16_t kWindowRain[{win_px}];
extern const uint16_t kWindowSnow[{win_px}];
extern const uint16_t kWindowDusk[{win_px}];
extern const uint16_t kWindowNight[{win_px}];
extern const uint16_t kWindowBase[{win_px}];
extern const uint16_t* const kWindows[kSkyCount];

{chr(10).join(extern_lines)}

extern const ClipMeta kClips[kClipCount];
"""
    (OUT / "sprites.h").write_text(header)

    clip_rows = []
    for _name, sym, fc, fps, loop, _bs, _oc in clip_infos:
        clip_rows.append(f"    {{k{sym}JpgData, k{sym}JpgOffsets, {fc}, {fps}, {'true' if loop else 'false'}}},")

    tables = f"""#include "sprites.h"

const uint16_t* const kWindows[kSkyCount] = {{{win_syms}}};

const ClipMeta kClips[kClipCount] = {{
{chr(10).join(clip_rows)}
}};
"""
    (OUT / "frame_tables.cpp").write_text(tables)

    print(
        f"total: {len(windows)} windows ({len(windows) * win_px * 2 / 1024:.1f} KB) · "
        f"{len(clip_infos)} clips ({total_frames} frames, {total_bytes / 1024 / 1024:.2f} MB)"
    )


if __name__ == "__main__":
    main()
