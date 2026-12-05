#pragma once

#include <M5GFX.h>

#include "gfx/sprites.h"
#include "net/net.h"

void sceneDraw(LGFX_Sprite& canvas, const Sky& sky, ClipId clip, uint16_t frame, bool asleep);
const char* skySeasonName(int month, float lat);
float skyMoonPhase(int year, int month, int day);
const char* skySummary(const Sky& sky);
