#include "sprites.h"

const uint16_t* const kWindows[kSkyCount] = {kWindowClear, kWindowCloud, kWindowRain, kWindowSnow, kWindowDusk, kWindowNight};

const ClipMeta kClips[kClipCount] = {
    {kIdleJpgData, kIdleJpgOffsets, 84, 14, true},
    {kSleepJpgData, kSleepJpgOffsets, 59, 10, true},
    {kFocusJpgData, kFocusJpgOffsets, 59, 10, true},
    {kPetJpgData, kPetJpgOffsets, 69, 12, false},
    {kEatJpgData, kEatJpgOffsets, 70, 12, false},
    {kPlayJpgData, kPlayJpgOffsets, 52, 12, false},
    {kStretchJpgData, kStretchJpgOffsets, 71, 12, false},
    {kGlanceJpgData, kGlanceJpgOffsets, 69, 12, false},
    {kQuakeJpgData, kQuakeJpgOffsets, 48, 12, false},
};
