#include "scene/scene.h"

#include <JPEGDEC.h>
#include <M5Dial.h>
#include <cmath>
#include <cstring>

#include "gfx/sprites.h"
#include "pet/idle.h"

namespace {

JPEGDEC jpeg;
uint16_t* jpegDest = nullptr;

int drawJpegMcu(JPEGDRAW* draw) {
    if (!jpegDest) return 0;
    const int x = draw->x;
    const int y = draw->y;
    const int w = draw->iWidth;
    const int h = draw->iHeight;
    const int copyW = (x + w > kRoomW) ? (kRoomW - x) : w;
    if (copyW <= 0) return 1;
    for (int row = 0; row < h; ++row) {
        int dy = y + row;
        if (dy >= kRoomH) break;
        std::memcpy(jpegDest + dy * kRoomW + x, draw->pPixels + row * w, copyW * sizeof(uint16_t));
    }
    return 1;
}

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

bool inWindow(int x, int y) {
    int dx = x - kWinCx;
    int dy = y - kWinCy;
    int rx = kWinRx - 2;
    int ry = kWinRy - 2;
    return (dx * dx) * (ry * ry) + (dy * dy) * (rx * rx) <= (rx * rx) * (ry * ry);
}

void drawWeatherParticles(LGFX_Sprite& canvas, int disc, uint32_t nowMs) {
    canvas.setClipRect(kWinX, kWinY, kWinW, kWinH);
    float t = nowMs * 0.001f;

    if (disc == 2) {  // rain
        for (int i = 0; i < 16; ++i) {
            int speed = 70 + (i % 4) * 18;
            int len = 6 + (i % 3) * 3;
            int y = kWinY + (static_cast<int>(i * 29 + t * speed) % (kWinH + 12)) - 6;
            int x = kWinX + ((i * 19 + 4000 - static_cast<int>(t * speed * 0.28f)) % kWinW);
            int x2 = x - len / 3;
            int y2 = y + len;
            if (inWindow(x, y) && inWindow(x2, y2)) {
                canvas.drawLine(x, y, x2, y2, 0xBEDF);
            }
        }
    } else if (disc == 3) {  // snow
        for (int i = 0; i < 16; ++i) {
            int speed = 14 + (i % 4) * 5;
            int y = kWinY + (static_cast<int>(i * 17 + t * speed) % (kWinH + 8)) - 4;
            int sway = static_cast<int>(sinf(t * 1.4f + i * 0.9f) * 5.0f);
            int x = kWinX + ((i * 23 + sway + kWinW) % kWinW);
            if (inWindow(x, y)) {
                if (i % 3 == 0) {
                    canvas.fillCircle(x, y, 1, TFT_WHITE);
                } else {
                    canvas.drawPixel(x, y, TFT_WHITE);
                }
            }
        }
    } else if (disc == 5) {  // night twinkling stars
        static const int8_t kStars[6][2] = {
            {28, 24}, {40, 18}, {70, 24}, {76, 40}, {30, 44}, {64, 48},
        };
        for (int i = 0; i < 6; ++i) {
            if (sinf(t * 2.2f + i * 1.1f) > 0.1f) {
                int x = kStars[i][0];
                int y = kStars[i][1];
                if (inWindow(x, y)) {
                    canvas.fillRect(x, y, 2, 2, 0xFFBC);
                }
            }
        }
    }

    canvas.clearClipRect();
}

}  // namespace

void sceneDraw(LGFX_Sprite& canvas, const Sky& sky, bool asleep) {
    uint32_t nowMs = millis();
    int disc = skyDisc(sky);
    if (disc < 0 || disc >= kSkyCount) disc = 0;
    int frame = idleFrame(nowMs, asleep);
    if (frame < 0 || frame >= kIdleCount) frame = 0;

    uint32_t offset = kIdleJpgOffsets[frame];
    uint32_t length = kIdleJpgOffsets[frame + 1] - offset;
    jpegDest = static_cast<uint16_t*>(canvas.getBuffer());
    if (jpeg.openFLASH(const_cast<uint8_t*>(kIdleJpgData + offset), static_cast<int>(length), drawJpegMcu)) {
        jpeg.setPixelType(RGB565_BIG_ENDIAN);
        jpeg.decode(0, 0, 0);
        jpeg.close();
    }
    jpegDest = nullptr;

    canvas.setSwapBytes(true);
    canvas.pushImage(kWinX, kWinY, kWinW, kWinH, kWindows[disc], kCatKey);
    canvas.setSwapBytes(false);

    drawWeatherParticles(canvas, disc, nowMs);
}
