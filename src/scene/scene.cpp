#include "scene/scene.h"

#include <JPEGDEC.h>
#include <M5Dial.h>
#include <cmath>
#include <cstring>

#include "gfx/sprites.h"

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
    int nowMin = 12 * 60;
    if (clock.isValid() && clock.date.year >= 2024) {
        nowMin = clock.time.hours * 60 + clock.time.minutes;
    }

    int sunrise = sky.sunriseMin >= 0 ? sky.sunriseMin : (6 * 60 + 30);
    int sunset = sky.sunsetMin >= 0 ? sky.sunsetMin : (18 * 60 + 30);

    if (nowMin < sunrise - 30 || nowMin >= sunset + 45) return 5;
    if (nowMin < sunrise + 45 || nowMin >= sunset - 45) return 4;
    if (sky.known && (sky.cloudPct >= 65 || sky.code == 2 || sky.code == 3 || sky.code == 45 || sky.code == 48)) {
        return 1;
    }
    return 0;
}

bool inWindow(int x, int y) {
    int dx = x - kWinCx;
    int dy = y - kWinCy;
    int rx = kWinRx - 2;
    int ry = kWinRy - 2;
    return (dx * dx) * (ry * ry) + (dy * dy) * (rx * rx) <= (rx * rx) * (ry * ry);
}

void drawWeatherParticles(LGFX_Sprite& canvas, int disc, bool thunder, uint32_t nowMs) {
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
        if (thunder) {
            uint32_t cycle = nowMs % 4200UL;
            if (cycle < 90UL || (cycle >= 150UL && cycle < 210UL)) {
                canvas.fillEllipse(kWinCx, kWinCy, kWinRx - 3, kWinRy - 3, 0xDFDF);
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

void drawSleepZzz(LGFX_Sprite& canvas, uint32_t nowMs) {
    float t = nowMs * 0.001f;
    canvas.setFont(&fonts::Font2);
    canvas.setTextDatum(middle_center);
    for (int i = 0; i < 3; ++i) {
        float phase = fmodf(t * 0.42f + i * 0.33f, 1.0f);
        if (phase < 0.08f || phase > 0.92f) continue;
        int x = static_cast<int>(154.0f + sinf(phase * 4.5f + i) * 5.0f + phase * 10.0f);
        int y = static_cast<int>(122.0f - phase * 30.0f);
        uint16_t color = (phase > 0.65f) ? 0x9CD3 : 0xFF5A;
        canvas.setTextColor(color);
        canvas.drawString(i == 0 ? "Z" : "z", x, y);
    }
}

}  // namespace

const char* skySeasonName(int month, float lat) {
    bool south = lat < 0.0f;
    if (month == 12 || month <= 2) return south ? "summer" : "winter";
    if (month <= 5) return south ? "autumn" : "spring";
    if (month <= 8) return south ? "winter" : "summer";
    return south ? "spring" : "autumn";
}

float skyMoonPhase(int year, int month, int day) {
    // Days since known new moon 2000-01-06 18:14 UTC (JD 2451550.26).
    int a = (14 - month) / 12;
    int y = year + 4800 - a;
    int m = month + 12 * a - 3;
    int jdn = day + (153 * m + 2) / 5 + 365 * y + y / 4 - y / 100 + y / 400 - 32045;
    double days = static_cast<double>(jdn) - 2451550.26;
    double cycles = days / 29.530588853;
    double frac = cycles - floor(cycles);
    if (frac < 0.0) frac += 1.0;
    return static_cast<float>(frac);
}

void sceneDraw(LGFX_Sprite& canvas, const Sky& sky, ClipId clip, uint16_t frame, bool asleep) {
    uint32_t nowMs = millis();
    int disc = skyDisc(sky);
    if (disc < 0 || disc >= kSkyCount) disc = 0;

    if (clip >= kClipCount) clip = kClipIdle;
    const ClipMeta& meta = kClips[clip];
    if (frame >= meta.frameCount) frame = 0;

    uint32_t offset = meta.offsets[frame];
    uint32_t length = meta.offsets[frame + 1] - offset;
    jpegDest = static_cast<uint16_t*>(canvas.getBuffer());
    if (jpeg.openFLASH(const_cast<uint8_t*>(meta.data + offset), static_cast<int>(length), drawJpegMcu)) {
        jpeg.setPixelType(RGB565_BIG_ENDIAN);
        jpeg.decode(0, 0, 0);
        jpeg.close();
    }
    jpegDest = nullptr;

    canvas.setSwapBytes(true);
    canvas.pushImage(kWinX, kWinY, kWinW, kWinH, kWindows[disc], kCatKey);
    canvas.setSwapBytes(false);

    drawWeatherParticles(canvas, disc, skyThunder(sky), nowMs);

    if (asleep) {
        drawSleepZzz(canvas, nowMs);
    }
}
