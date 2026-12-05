---
name: pixel
description: Build and maintain Pixel, the M5Stack Dial v1.1 desk cat. Use when changing this repo's firmware, art, weather, clock, animations, the browser prototype, the phone page, or when the user mentions Pixel, the dial, the pet, or PLAN.md.
---

# Pixel

## Start

1. Read `PLAN.md` and do the next unfinished step.
2. Read `AGENTS.md` for the limits that always apply.

## Build order

Phase 1, in `prototype/` first: layered room, weather inside the window, idle breath plus a separate blink and tail, then glance, stretch, pet, eat, and play. Port approved sheets through `tools/convert_art.py` and flash only after the loop looks right.

Phase 2: `pixel.local` on the home Wi-Fi, the home pin from the phone, quiet weekday loops, one quake pose, RFID treat and toy cards.

Leave out live travel tracking, a native app, Bluetooth web control, and a USB volume knob.

## Checks

- Prototype visuals at 240×240 before flashing.
- `pio run -t upload`, then read the serial log for `[boot] Pixel is home`.
- Commit and push only when the user asks.
- Never log or commit the Wi-Fi password.
