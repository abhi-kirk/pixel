#include "pet/idle.h"

#include "gfx/sprites.h"

int idleFrame(uint32_t nowMs, bool asleep) {
    if (asleep) return 0;
    uint32_t cycle = 0;
    for (int i = 0; i < kBreathCount; ++i) cycle += kBreathMs[i];
    uint32_t along = cycle == 0 ? 0 : nowMs % cycle;
    int frame = kBreathCount - 1;
    for (int i = 0; i < kBreathCount; ++i) {
        if (along < kBreathMs[i]) {
            frame = i;
            break;
        }
        along -= kBreathMs[i];
    }
    // A blink row sits after the breath. A sheet with only a sleep frame does not.
    if (kIdleCount >= kBreathCount * 2 && (nowMs % 4200) < 140) frame += kBreathCount;
    return frame;
}
