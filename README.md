# Pixel

A desk cat for the M5Stack Dial v1.1. The build plan is in [PLAN.md](PLAN.md).

## Build

Requires [PlatformIO](https://platformio.org/). The Dial v1.1 has 8 MB of flash. `platformio.ini` overrides the board file, which still says 4 MB.

```bash
pio run -t upload
```

Serial log is 115200. The port is usually `/dev/cu.usbmodem101`.

## Layout

| Path | What it is |
| --- | --- |
| `src/main.cpp` | Current pet loop |
| `src/net/` | Wi-Fi setup, weather, clock |
| `src/gfx/` | Generated frame tables |
| `art/` | Source paintings |
| `tools/convert_art.py` | Paintings to `src/gfx` |
| `prototype/` | Browser previews. Not flashed |

Regenerate frames with `uv run --with pillow python tools/convert_art.py`.
