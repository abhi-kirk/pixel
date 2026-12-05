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
constexpr int kIdleCount = 90;
constexpr int kIdleFps = 15;

extern const uint16_t kWindowClear[6000];
extern const uint16_t kWindowCloud[6000];
extern const uint16_t kWindowRain[6000];
extern const uint16_t kWindowSnow[6000];
extern const uint16_t kWindowDusk[6000];
extern const uint16_t kWindowNight[6000];
extern const uint16_t* const kWindows[kSkyCount];

extern const uint32_t kIdleJpgOffsets[91];
extern const uint8_t kIdleJpgData[961455];
