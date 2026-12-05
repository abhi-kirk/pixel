#include "pet/idle.h"

#include "gfx/sprites.h"

int idleFrame(uint32_t nowMs, bool asleep) {
    if (asleep || kIdleCount <= 0 || kIdleFps <= 0) return 0;
    return static_cast<int>((static_cast<uint64_t>(nowMs) * kIdleFps / 1000ULL) % kIdleCount);
}
