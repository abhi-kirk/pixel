#include "pet/pet.h"

namespace {

constexpr uint32_t kAutoStretchMs = 45000UL;
constexpr uint16_t kEatLockStart = 12;
constexpr uint16_t kEatLockEnd = 54;

ClipId baseClip(const PetState& pet) {
    if (pet.asleep) return kClipSleep;
    if (pet.focusing) return kClipFocus;
    return kClipIdle;
}

uint64_t elapsedFrames(ClipId clip, uint32_t clipStartMs, uint32_t nowMs) {
    const ClipMeta& meta = kClips[clip];
    if (meta.frameCount == 0 || meta.fps == 0) return 0;
    uint32_t elapsed = nowMs - clipStartMs;
    return (static_cast<uint64_t>(elapsed) * meta.fps) / 1000ULL;
}

void startClip(PetState* pet, ClipId clip, uint32_t nowMs) {
    pet->active = clip;
    pet->clipStartMs = nowMs;
    pet->idleSinceMs = nowMs;
}

}  // namespace

void petInit(PetState* pet, bool asleep, uint32_t nowMs) {
    pet->asleep = asleep;
    pet->focusing = false;
    pet->queued = kClipCount;
    startClip(pet, asleep ? kClipSleep : kClipIdle, nowMs);
}

void petTrigger(PetState* pet, ClipId clip, uint32_t nowMs) {
    if (clip >= kClipCount || pet->asleep || pet->focusing) return;

    // Let the middle of a bite finish before another one-shot cuts in.
    if (pet->active == kClipEat) {
        uint64_t f = elapsedFrames(kClipEat, pet->clipStartMs, nowMs);
        if (f >= kEatLockStart && f <= kEatLockEnd) {
            pet->queued = clip;
            return;
        }
    }

    pet->queued = kClipCount;
    startClip(pet, clip, nowMs);
}

void petSetSleep(PetState* pet, bool asleep, uint32_t nowMs) {
    if (pet->asleep == asleep) return;
    pet->asleep = asleep;
    pet->focusing = false;
    pet->queued = kClipCount;
    startClip(pet, asleep ? kClipSleep : kClipStretch, nowMs);
}

void petSetFocus(PetState* pet, bool focusing, uint32_t nowMs) {
    pet->focusing = focusing;
    pet->queued = kClipCount;
    if (focusing) {
        pet->asleep = false;
        startClip(pet, kClipFocus, nowMs);
    } else {
        startClip(pet, pet->asleep ? kClipSleep : kClipIdle, nowMs);
    }
}

PetFrame petTick(PetState* pet, uint32_t nowMs) {
    const ClipMeta& meta = kClips[pet->active];
    if (meta.frameCount == 0) {
        return {kClipIdle, 0};
    }

    uint64_t raw = elapsedFrames(pet->active, pet->clipStartMs, nowMs);
    if (meta.loop) {
        if (pet->active == kClipIdle && !pet->asleep && !pet->focusing &&
            (nowMs - pet->idleSinceMs) >= kAutoStretchMs) {
            pet->queued = kClipCount;
            startClip(pet, kClipStretch, nowMs);
            return {kClipStretch, 0};
        }
        return {pet->active, static_cast<uint16_t>(raw % meta.frameCount)};
    }

    if (raw >= meta.frameCount) {
        if (pet->queued < kClipCount) {
            ClipId next = pet->queued;
            pet->queued = kClipCount;
            startClip(pet, next, nowMs);
            return {next, 0};
        }
        ClipId base = baseClip(*pet);
        startClip(pet, base, nowMs);
        return {base, 0};
    }

    return {pet->active, static_cast<uint16_t>(raw)};
}
