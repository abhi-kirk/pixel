#!/usr/bin/env python3
"""Turn the room layers and the idle sheet into RGB565 tables.

Run: uv run --with pillow python tools/convert_art.py

Transparent pixels become 0xF81F, the same key the dial already uses.
The idle sheet is copied at its 156×133 frame size. Room layers scale to 240.
"""

import json
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
ART = ROOT / "art"
OUT = ROOT / "src" / "gfx"
KEY = 0xF81F
SKIES = ["clear", "cloud", "rain", "snow", "dusk", "night"]


def rgb565(r: int, g: int, b: int) -> int:
    value = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
    if value == KEY:
        value = KEY - 1
    return value


def pixels(image: Image.Image) -> list[int]:
    rgba = image.convert("RGBA")
    raw = rgba.tobytes()
    values = []
    for i in range(0, len(raw), 4):
        r, g, b, a = raw[i : i + 4]
        values.append(KEY if a < 128 else rgb565(r, g, b))
    return values


def write_u16(path: Path, names: list[tuple[str, list[int]]]) -> None:
    lines = ["#include <stdint.h>", ""]
    for name, values in names:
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


def layer(name: str) -> list[int]:
    image = Image.open(ART / "layers" / name).convert("RGBA")
    image = image.resize((240, 240), Image.Resampling.LANCZOS)
    return pixels(image)


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    for stale in ("room_data.cpp", "cat_data.cpp"):
        path = OUT / stale
        if path.exists():
            path.unlink()

    exteriors = []
    for sky in SKIES:
        values = layer(f"exterior-{sky}.png")
        symbol = f"kExterior{sky.capitalize()}"
        exteriors.append((symbol, values))
    write_u16(OUT / "exterior_data.cpp", exteriors)
    write_u16(
        OUT / "prop_data.cpp",
        [
            ("kShell565", layer("shell.png")),
            ("kBowl565", layer("bowl.png")),
            ("kPlant565", layer("plant.png")),
        ],
    )

    sheet = Image.open(ART / "anim" / "idle.png").convert("RGBA")
    meta = json.loads((ART / "anim" / "idle.json").read_text())
    breath = next(tag for tag in meta["meta"]["frameTags"] if tag["name"] == "breath")
    breath_count = breath["to"] - breath["from"] + 1
    frames = []
    durations = []
    for index, entry in enumerate(meta["frames"]):
        box = entry["frame"]
        crop = sheet.crop((box["x"], box["y"], box["x"] + box["w"], box["y"] + box["h"]))
        frames.append((f"kIdleF{index}", pixels(crop)))
        if breath["from"] <= index <= breath["to"]:
            durations.append(int(entry["duration"]))
    write_u16(OUT / "idle_data.cpp", frames)

    frame_w = meta["frames"][0]["frame"]["w"]
    frame_h = meta["frames"][0]["frame"]["h"]
    exterior_syms = ", ".join(name for name, _ in exteriors)
    idle_syms = ", ".join(name for name, _ in frames)
    duration_list = ", ".join(str(ms) for ms in durations)
    header = f"""#pragma once
#include <stdint.h>

constexpr int kRoomW = 240;
constexpr int kRoomH = 240;
constexpr int kCatW = {frame_w};
constexpr int kCatH = {frame_h};
constexpr int kCatX = 34;
constexpr int kCatY = {222 - frame_h};
constexpr uint16_t kCatKey = 0x{KEY:04X};
constexpr int kSkyCount = {len(SKIES)};
constexpr int kBreathCount = {breath_count};
constexpr int kIdleCount = {len(frames)};
constexpr uint16_t kBreathMs[kBreathCount] = {{{duration_list}}};

extern const uint16_t kExteriorClear[57600];
extern const uint16_t kExteriorCloud[57600];
extern const uint16_t kExteriorRain[57600];
extern const uint16_t kExteriorSnow[57600];
extern const uint16_t kExteriorDusk[57600];
extern const uint16_t kExteriorNight[57600];
extern const uint16_t* const kExteriors[kSkyCount];

extern const uint16_t kShell565[57600];
extern const uint16_t kBowl565[57600];
extern const uint16_t kPlant565[57600];

extern const uint16_t* const kIdleFrames[kIdleCount];
"""
    for name, values in frames:
        header += f"extern const uint16_t {name}[{len(values)}];\n"
    (OUT / "sprites.h").write_text(header)

    tables = f"""#include "sprites.h"

const uint16_t* const kExteriors[kSkyCount] = {{{exterior_syms}}};
const uint16_t* const kIdleFrames[kIdleCount] = {{{idle_syms}}};
"""
    (OUT / "frame_tables.cpp").write_text(tables)
    print(f"skies {len(exteriors)} idle {len(frames)} {frame_w}x{frame_h} durations {durations}")


if __name__ == "__main__":
    main()
