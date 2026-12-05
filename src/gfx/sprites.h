#pragma once
#include <stdint.h>

constexpr int kRoomW = 240;
constexpr int kRoomH = 240;
constexpr int kCatX = 34;
constexpr int kCatY = 89;
constexpr int kCatW = 156;
constexpr int kCatH = 133;
constexpr uint16_t kCatKey = 0xF81F;

constexpr int kWinX = 15;
constexpr int kWinY = 7;
constexpr int kWinW = 75;
constexpr int kWinH = 80;
constexpr int kWinCx = 52;
constexpr int kWinCy = 47;
constexpr int kWinRx = 37;
constexpr int kWinRy = 40;

constexpr int kSkyCount = 6;

enum ClipId : uint8_t {
    kClipIdle = 0,
    kClipSleep,
    kClipFocus,
    kClipPet,
    kClipEat,
    kClipPlay,
    kClipStretch,
    kClipGlance,
    kClipQuake,
    kClipCount,
};

struct ClipMeta {
    const uint8_t* data;
    const uint32_t* offsets;
    uint16_t frameCount;
    uint8_t fps;
    bool loop;
};

extern const uint16_t kWindowClear[6000];
extern const uint16_t kWindowCloud[6000];
extern const uint16_t kWindowRain[6000];
extern const uint16_t kWindowSnow[6000];
extern const uint16_t kWindowDusk[6000];
extern const uint16_t kWindowNight[6000];
extern const uint16_t kWindowBase[6000];
extern const uint16_t* const kWindows[kSkyCount];

extern const uint32_t kIdleJpgOffsets[85];
extern const uint8_t kIdleJpgData[846386];
extern const uint32_t kSleepJpgOffsets[60];
extern const uint8_t kSleepJpgData[577837];
extern const uint32_t kFocusJpgOffsets[60];
extern const uint8_t kFocusJpgData[603127];
extern const uint32_t kPetJpgOffsets[70];
extern const uint8_t kPetJpgData[700623];
extern const uint32_t kEatJpgOffsets[71];
extern const uint8_t kEatJpgData[698041];
extern const uint32_t kPlayJpgOffsets[53];
extern const uint8_t kPlayJpgData[526489];
extern const uint32_t kStretchJpgOffsets[72];
extern const uint8_t kStretchJpgData[736780];
extern const uint32_t kGlanceJpgOffsets[70];
extern const uint8_t kGlanceJpgData[711017];
extern const uint32_t kQuakeJpgOffsets[49];
extern const uint8_t kQuakeJpgData[490464];

extern const ClipMeta kClips[kClipCount];
