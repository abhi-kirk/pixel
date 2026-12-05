#pragma once

#include <stdint.h>

#include "gfx/sprites.h"

struct PetFrame {
    ClipId clip;
    uint16_t frame;
};

struct PetState {
    ClipId active;
    ClipId queued;
    uint32_t clipStartMs;
    uint32_t idleSinceMs;
    uint32_t quietPhaseStartMs;
    bool asleep;
    bool focusing;
    bool quiet;
    bool quietNapping;
};

void petInit(PetState* pet, bool asleep, uint32_t nowMs);
void petTrigger(PetState* pet, ClipId clip, uint32_t nowMs);
void petSetSleep(PetState* pet, bool asleep, uint32_t nowMs);
void petSetFocus(PetState* pet, bool focusing, uint32_t nowMs);
void petSetQuiet(PetState* pet, bool quiet, uint32_t nowMs);
PetFrame petTick(PetState* pet, uint32_t nowMs);
const char* petClipName(ClipId clip);
