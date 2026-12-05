#pragma once
#include <stdint.h>

constexpr int kRoomW = 240;
constexpr int kRoomH = 240;
constexpr int kCatW = 156;
constexpr int kCatH = 133;
constexpr int kCatX = 34;
constexpr int kCatY = 89;
constexpr uint16_t kCatKey = 0xF81F;
constexpr int kSkyCount = 6;
constexpr int kBreathCount = 8;
constexpr int kIdleCount = 16;
constexpr uint16_t kBreathMs[kBreathCount] = {220, 100, 100, 110, 280, 110, 100, 100};

extern const uint16_t kExteriorClear[57600];
extern const uint16_t kExteriorCloud[57600];
extern const uint16_t kExteriorRain[57600];
extern const uint16_t kExteriorSnow[57600];
extern const uint16_t kExteriorDusk[57600];
extern const uint16_t kExteriorNight[57600];
extern const uint16_t* const kExteriors[kSkyCount];

extern const uint16_t kShell565[57600];
extern const uint16_t kBowl565[57600];
extern const uint16_t kPlant565[57600];

extern const uint16_t* const kIdleFrames[kIdleCount];
extern const uint16_t kIdleF0[20748];
extern const uint16_t kIdleF1[20748];
extern const uint16_t kIdleF2[20748];
extern const uint16_t kIdleF3[20748];
extern const uint16_t kIdleF4[20748];
extern const uint16_t kIdleF5[20748];
extern const uint16_t kIdleF6[20748];
extern const uint16_t kIdleF7[20748];
extern const uint16_t kIdleF8[20748];
extern const uint16_t kIdleF9[20748];
extern const uint16_t kIdleF10[20748];
extern const uint16_t kIdleF11[20748];
extern const uint16_t kIdleF12[20748];
extern const uint16_t kIdleF13[20748];
extern const uint16_t kIdleF14[20748];
extern const uint16_t kIdleF15[20748];
