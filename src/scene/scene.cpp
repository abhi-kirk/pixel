#include "scene/scene.h"

#include <M5Dial.h>

#include "gfx/sprites.h"
#include "pet/idle.h"

namespace {

int skyDisc(const Sky& sky) {
    if (skySnowing(sky)) return 3;
    if (skyRaining(sky)) return 2;
    m5::rtc_datetime_t clock = M5Dial.Rtc.getDateTime();
    int hour = 12;
    if (clock.isValid() && clock.date.year >= 2024) hour = clock.time.hours;
    if (hour >= 21 || hour < 5) return 5;
    if (hour < 7 || hour >= 18) return 4;
    if (sky.known && (sky.code == 2 || sky.code == 3 || sky.code == 45 || sky.code == 48)) return 1;
    return 0;
}

}  // namespace

void sceneDraw(LGFX_Sprite& canvas, const Sky& sky, bool asleep) {
    int disc = skyDisc(sky);
    if (disc < 0 || disc >= kSkyCount) disc = 0;
    int frame = idleFrame(millis(), asleep);
    if (frame < 0 || frame >= kIdleCount) frame = 0;

    canvas.fillSprite(0x18A1);
    canvas.setSwapBytes(true);
    canvas.pushImage(0, 0, kRoomW, kRoomH, kExteriors[disc], kCatKey);
    canvas.pushImage(0, 0, kRoomW, kRoomH, kShell565, kCatKey);
    canvas.pushImage(0, 0, kRoomW, kRoomH, kBowl565, kCatKey);
    canvas.pushImage(kCatX, kCatY, kCatW, kCatH, kIdleFrames[frame], kCatKey);
    canvas.pushImage(0, 0, kRoomW, kRoomH, kPlant565, kCatKey);
    canvas.setSwapBytes(false);
}
