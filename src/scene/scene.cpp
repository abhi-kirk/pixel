#include "scene/scene.h"

#include <JPEGDEC.h>
#include <M5Dial.h>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "gfx/sprites.h"

namespace {

constexpr int kOccMinX = 46;
constexpr int kOccMinY = 56;
constexpr int kOccDiffThresh = 55;

JPEGDEC jpeg;
uint16_t* jpegDest = nullptr;
uint8_t windowOccluded[kWinW * kWinH];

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
    if (sky.known && ((sky.cloudKnown && sky.cloudPct >= 65) || sky.code == 2 || sky.code == 3 || sky.code == 45 || sky.code == 48)) {
        return 1;
    }
    return 0;
}

inline int rgb565DiffL1(uint16_t a, uint16_t b) {
    int dr = std::abs(static_cast<int>((a >> 11) & 31) - static_cast<int>((b >> 11) & 31)) << 3;
    int dg = std::abs(static_cast<int>((a >> 5) & 63) - static_cast<int>((b >> 5) & 63)) << 2;
    int db = std::abs(static_cast<int>(a & 31) - static_cast<int>(b & 31)) << 3;
    return dr + dg + db;
}

void compositeWindowBehindCat(LGFX_Sprite& canvas, int disc) {
    uint16_t* fb = static_cast<uint16_t*>(canvas.getBuffer());
    const uint16_t* win = kWindows[disc];
    std::memset(windowOccluded, 0, sizeof(windowOccluded));

    // Pass 1: mark porthole pixels occluded by the cat's ears/head in the lower-right overlap zone.
    const int minWx = (kOccMinX > kWinX) ? (kOccMinX - kWinX) : 0;
    const int minWy = (kOccMinY > kWinY) ? (kOccMinY - kWinY) : 0;
    for (int wy = minWy; wy < kWinH; ++wy) {
        const int sy = kWinY + wy;
        const uint16_t* fbRow = fb + sy * kRoomW;
        const int rowOff = wy * kWinW;
        for (int wx = minWx; wx < kWinW; ++wx) {
            const int idx = rowOff + wx;
            if (win[idx] == kCatKey) continue;
            uint16_t cur = __builtin_bswap16(fbRow[kWinX + wx]);
            if (rgb565DiffL1(cur, kWindowBase[idx]) > kOccDiffThresh) {
                windowOccluded[idx] = 1;
            }
        }
    }

    // Pass 2: fill isolated 1-pixel holes inside the cat's ear outline.
    for (int wy = minWy + 1; wy < kWinH - 1; ++wy) {
        const int rowOff = wy * kWinW;
        for (int wx = minWx + 1; wx < kWinW - 1; ++wx) {
            const int idx = rowOff + wx;
            if (windowOccluded[idx] || win[idx] == kCatKey) continue;
            int nb = windowOccluded[idx - 1] + windowOccluded[idx + 1] +
                     windowOccluded[idx - kWinW] + windowOccluded[idx + kWinW];
            if (nb >= 3) windowOccluded[idx] = 2;
        }
    }

    // Pass 3: write sky porthole pixels only where the cat does not occlude the glass.
    for (int wy = 0; wy < kWinH; ++wy) {
        uint16_t* fbRow = fb + (kWinY + wy) * kRoomW + kWinX;
        const int rowOff = wy * kWinW;
        for (int wx = 0; wx < kWinW; ++wx) {
            const int idx = rowOff + wx;
            uint16_t wpx = win[idx];
            if (wpx == kCatKey || windowOccluded[idx]) continue;
            fbRow[wx] = __builtin_bswap16(wpx);
        }
    }
}

bool inExposedWindow(int x, int y) {
    if (x < kWinX || x >= kWinX + kWinW || y < kWinY || y >= kWinY + kWinH) return false;
    int dx = x - kWinCx;
    int dy = y - kWinCy;
    int rx = kWinRx - 2;
    int ry = kWinRy - 2;
    if ((dx * dx) * (ry * ry) + (dy * dy) * (rx * rx) > (rx * rx) * (ry * ry)) return false;
    int idx = (y - kWinY) * kWinW + (x - kWinX);
    return windowOccluded[idx] == 0;
}

void putWindowPixel(uint16_t* fb, int x, int y, uint16_t colorBe) {
    if (inExposedWindow(x, y)) {
        fb[y * kRoomW + x] = colorBe;
    }
}

void drawWeatherParticles(LGFX_Sprite& canvas, int disc, bool thunder, uint32_t nowMs) {
    uint16_t* fb = static_cast<uint16_t*>(canvas.getBuffer());
    float t = nowMs * 0.001f;

    if (disc == 2) {  // rain
        const uint16_t rainBe = __builtin_bswap16(0xBEDF);
        for (int i = 0; i < 16; ++i) {
            int speed = 70 + (i % 4) * 18;
            int len = 6 + (i % 3) * 3;
            int y0 = kWinY + (static_cast<int>(i * 29 + t * speed) % (kWinH + 12)) - 6;
            int x0 = kWinX + ((i * 19 + 4000 - static_cast<int>(t * speed * 0.28f)) % kWinW);
            for (int step = 0; step <= len; ++step) {
                int px = x0 - (step / 3);
                int py = y0 + step;
                putWindowPixel(fb, px, py, rainBe);
            }
        }
        if (thunder) {
            uint32_t cycle = nowMs % 4200UL;
            if (cycle < 90UL || (cycle >= 150UL && cycle < 210UL)) {
                const uint16_t flashBe = __builtin_bswap16(0xDFDF);
                for (int wy = 0; wy < kWinH; ++wy) {
                    int sy = kWinY + wy;
                    for (int wx = 0; wx < kWinW; ++wx) {
                        putWindowPixel(fb, kWinX + wx, sy, flashBe);
                    }
                }
            }
        }
    } else if (disc == 3) {  // snow
        const uint16_t snowBe = __builtin_bswap16(TFT_WHITE);
        for (int i = 0; i < 16; ++i) {
            int speed = 14 + (i % 4) * 5;
            int y = kWinY + (static_cast<int>(i * 17 + t * speed) % (kWinH + 8)) - 4;
            int sway = static_cast<int>(sinf(t * 1.4f + i * 0.9f) * 5.0f);
            int x = kWinX + ((i * 23 + sway + kWinW) % kWinW);
            putWindowPixel(fb, x, y, snowBe);
            if (i % 3 == 0) {
                putWindowPixel(fb, x + 1, y, snowBe);
                putWindowPixel(fb, x, y + 1, snowBe);
                putWindowPixel(fb, x + 1, y + 1, snowBe);
            }
        }
    } else if (disc == 5) {  // night twinkling stars
        const uint16_t starBe = __builtin_bswap16(0xFFBC);
        static const int8_t kStars[6][2] = {
            {28, 24}, {40, 18}, {70, 24}, {76, 40}, {30, 44}, {64, 48},
        };
        for (int i = 0; i < 6; ++i) {
            if (sinf(t * 2.2f + i * 1.1f) > 0.1f) {
                int x = kStars[i][0];
                int y = kStars[i][1];
                putWindowPixel(fb, x, y, starBe);
                putWindowPixel(fb, x + 1, y, starBe);
                putWindowPixel(fb, x, y + 1, starBe);
                putWindowPixel(fb, x + 1, y + 1, starBe);
            }
        }
    }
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

const char* skySummary(const Sky& sky) {
    if (skyThunder(sky)) return "Thunderstorm";
    if (skySnowing(sky)) return "Snow";
    if (skyRaining(sky)) return "Rain";
    int disc = skyDisc(sky);
    if (disc == 5) return "Night";
    if (disc == 4) return "Golden hour";
    if (disc == 1) return "Cloudy";
    return sky.known ? "Clear" : "Updating";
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

    compositeWindowBehindCat(canvas, disc);
    drawWeatherParticles(canvas, disc, skyThunder(sky), nowMs);

    if (asleep || clip == kClipSleep) {
        drawSleepZzz(canvas, nowMs);
    }
}
