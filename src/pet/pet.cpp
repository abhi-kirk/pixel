#include "pet/pet.h"

namespace {

constexpr uint32_t kAutoStretchMs = 45000UL;
constexpr uint32_t kQuietLoafMs = 60000UL;
constexpr uint32_t kQuietNapMs = 90000UL;
constexpr uint16_t kEatLockStart = 12;
constexpr uint16_t kEatLockEnd = 54;

ClipId baseClip(const PetState& pet) {
    if (pet.asleep) return kClipSleep;
    if (pet.focusing) return kClipFocus;
    if (pet.quiet) return pet.quietNapping ? kClipSleep : kClipFocus;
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

const char* petClipName(ClipId clip) {
    switch (clip) {
        case kClipIdle: return "idle";
        case kClipSleep: return "sleep";
        case kClipFocus: return "focus";
        case kClipPet: return "pet";
        case kClipEat: return "eat";
        case kClipPlay: return "play";
        case kClipStretch: return "stretch";
        case kClipGlance: return "glance";
        case kClipQuake: return "quake";
        default: return "idle";
    }
}

void petInit(PetState* pet, bool asleep, uint32_t nowMs) {
    pet->asleep = asleep;
    pet->focusing = false;
    pet->quiet = false;
    pet->quietNapping = false;
    pet->queued = kClipCount;
    pet->quietPhaseStartMs = nowMs;
    startClip(pet, asleep ? kClipSleep : kClipIdle, nowMs);
}

void petTrigger(PetState* pet, ClipId clip, uint32_t nowMs) {
    if (clip >= kClipCount || pet->asleep || pet->focusing) return;

    // A quake alert interrupts quiet naps too; regular touches wake a quiet nap cleanly.
    if (pet->quiet && pet->quietNapping) {
        pet->quietNapping = false;
        pet->quietPhaseStartMs = nowMs;
    }

    // Let the middle of a bite finish before another one-shot cuts in.
    if (pet->active == kClipEat && clip != kClipQuake) {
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
    pet->quietNapping = false;
    pet->queued = kClipCount;
    startClip(pet, asleep ? kClipSleep : kClipStretch, nowMs);
}

void petSetFocus(PetState* pet, bool focusing, uint32_t nowMs) {
    pet->focusing = focusing;
    pet->queued = kClipCount;
    if (focusing) {
        pet->asleep = false;
        pet->quietNapping = false;
        startClip(pet, kClipFocus, nowMs);
    } else {
        startClip(pet, baseClip(*pet), nowMs);
    }
}

void petSetQuiet(PetState* pet, bool quiet, uint32_t nowMs) {
    if (pet->quiet == quiet) return;
    bool wasNapping = pet->quietNapping;
    pet->quiet = quiet;
    pet->quietNapping = false;
    pet->quietPhaseStartMs = nowMs;
    if (pet->asleep || pet->focusing) return;

    if (quiet) {
        if (pet->active == kClipIdle) {
            startClip(pet, kClipFocus, nowMs);
        }
    } else {
        if (wasNapping || pet->active == kClipSleep) {
            startClip(pet, kClipStretch, nowMs);
        } else if (pet->active == kClipFocus) {
            startClip(pet, kClipIdle, nowMs);
        }
    }
}

PetFrame petTick(PetState* pet, uint32_t nowMs) {
    const ClipMeta& meta = kClips[pet->active];
    if (meta.frameCount == 0) {
        return {kClipIdle, 0};
    }

    uint64_t raw = elapsedFrames(pet->active, pet->clipStartMs, nowMs);
    if (meta.loop) {
        if (!pet->asleep && !pet->focusing) {
            if (pet->quiet) {
                uint32_t phaseElapsed = nowMs - pet->quietPhaseStartMs;
                if (!pet->quietNapping && phaseElapsed >= kQuietLoafMs) {
                    // Glance at the home window, then curl up for a longer quiet nap.
                    pet->quietNapping = true;
                    pet->quietPhaseStartMs = nowMs;
                    pet->queued = kClipCount;
                    startClip(pet, kClipGlance, nowMs);
                    return {kClipGlance, 0};
                }
                if (pet->quietNapping && phaseElapsed >= kQuietNapMs) {
                    pet->quietNapping = false;
                    pet->quietPhaseStartMs = nowMs;
                    startClip(pet, kClipFocus, nowMs);
                    return {kClipFocus, 0};
                }
            } else if (pet->active == kClipIdle && (nowMs - pet->idleSinceMs) >= kAutoStretchMs) {
                pet->queued = kClipCount;
                startClip(pet, kClipStretch, nowMs);
                return {kClipStretch, 0};
            }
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
