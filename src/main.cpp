#include <M5Dial.h>
#include <Preferences.h>
#include <cstring>

#include "gfx/sprites.h"
#include "net/net.h"
#include "pet/pet.h"
#include "scene/scene.h"

namespace {

constexpr int kPulsesPerDetent = 4;
constexpr uint32_t kDecayMs = 60000;
constexpr uint32_t kFocusMs = 60000;
constexpr uint32_t kWheelMs = 2400;
constexpr uint32_t kTouchCooldownMs = 450;
constexpr uint32_t kRfidPollMs = 150;
constexpr uint32_t kRfidCooldownMs = 2500;

enum Action : uint8_t { kFeed = 0, kPlay, kFocus, kLamp, kActionCount };

const char* const kActionName[kActionCount] = {"Feed", "Play", "Focus", "Lamp"};

LGFX_Sprite canvas;
Preferences prefs;

uint8_t hunger = 20;
uint8_t energy = 80;
uint8_t mood = 70;
uint8_t bond = 10;
uint8_t brightness = 160;

bool asleep = false;
bool soundOn = true;
bool longPressHandled = false;
bool focusing = false;
bool phoneHome = false;

uint8_t action = kFeed;
long lastEncoder = 0;
uint32_t wheelUntil = 0;
uint32_t focusStart = 0;
uint32_t lastDecay = 0;
uint32_t lastTouch = 0;
uint32_t lastRfidPoll = 0;
uint32_t lastRfidSeenMs = 0;
int32_t lastEpoch = 0;
bool setupHoldHandled = false;

Sky sky = {};
HomeConfig homeCfg = {};
PetState pet = {};
char lastRfidUid[24] = "";

uint16_t arcColor(uint8_t index) {
    switch (index) {
        case 0: return 0xFB20;  // hunger, amber
        case 1: return 0x3D7F;  // energy, blue
        case 2: return 0xFDB8;  // mood, rose
        default: return 0x3ECA;  // bond, teal
    }
}

uint8_t clampStat(int value) {
    if (value < 0) return 0;
    if (value > 100) return 100;
    return static_cast<uint8_t>(value);
}

void beep(uint16_t freq, uint32_t ms) {
    if (soundOn && !asleep) {
        M5Dial.Speaker.tone(freq, ms);
    }
}

bool inCircle(int x, int y, int cx, int cy, int r) {
    int dx = x - cx;
    int dy = y - cy;
    return dx * dx + dy * dy <= r * r;
}

int dayOfWeek(int y, int m, int d) {
    // Sakamoto's formula: 0=Sun, 1=Mon..5=Fri, 6=Sat
    static const int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) y -= 1;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

bool isQuietHoursNow() {
    if (phoneHome) return false;
    if (homeCfg.workStart >= homeCfg.workEnd) return false;
    m5::rtc_datetime_t dt = M5Dial.Rtc.getDateTime();
    if (!dt.isValid() || dt.date.year < 2024) return false;
    int dow = dayOfWeek(dt.date.year, dt.date.month, dt.date.date);
    if (dow == 0 || dow == 6) return false;
    return dt.time.hours >= homeCfg.workStart && dt.time.hours < homeCfg.workEnd;
}

int32_t epochMinutes(const m5::rtc_datetime_t& dt) {
    return static_cast<int32_t>(dt.date.year) * 366 * 24 * 60 +
           static_cast<int32_t>(dt.date.month) * 31 * 24 * 60 +
           static_cast<int32_t>(dt.date.date) * 24 * 60 +
           static_cast<int32_t>(dt.time.hours) * 60 +
           dt.time.minutes;
}

void saveStats() {
    prefs.putUChar("hunger", hunger);
    prefs.putUChar("energy", energy);
    prefs.putUChar("mood", mood);
    prefs.putUChar("bond", bond);
    prefs.putUChar("bright", brightness);
    prefs.putBool("asleep", asleep);
    prefs.putInt("epoch", lastEpoch);
}

void applyDecay(int minutes) {
    if (minutes <= 0) return;
    if (minutes > 48 * 60) minutes = 48 * 60;
    for (int i = 0; i < minutes; ++i) {
        hunger = clampStat(hunger + 1);
        if (asleep) {
            energy = clampStat(energy + 1);
        } else {
            energy = clampStat(energy - 1);
            if (hunger > 70) mood = clampStat(mood - 1);
        }
    }
}

void adoptClock(const char* why) {
    m5::rtc_datetime_t clock = M5Dial.Rtc.getDateTime();
    if (!clock.isValid() || clock.date.year < 2024) {
        Serial.printf("[clock] %s unread\n", why);
        return;
    }
    int32_t epoch = epochMinutes(clock);
    int32_t delta = lastEpoch > 0 ? epoch - lastEpoch : 0;
    if (strcmp(why, "rtc") == 0 && delta > 0) applyDecay(delta);
    lastEpoch = epoch;
    saveStats();
    Serial.printf("[clock] %s %04d-%02d-%02d %02d:%02d:%02d %+ldm season=%s moon=%.2f\n",
                  why,
                  clock.date.year, clock.date.month, clock.date.date,
                  clock.time.hours, clock.time.minutes, clock.time.seconds,
                  static_cast<long>(delta),
                  skySeasonName(clock.date.month, sky.hasLat ? sky.lat : 37.0f),
                  skyMoonPhase(clock.date.year, clock.date.month, clock.date.date));
}

void loadStats() {
    hunger = prefs.getUChar("hunger", hunger);
    energy = prefs.getUChar("energy", energy);
    mood = prefs.getUChar("mood", mood);
    bond = prefs.getUChar("bond", bond);
    brightness = prefs.getUChar("bright", brightness);
    asleep = prefs.getBool("asleep", false);
    lastEpoch = prefs.getInt("epoch", 0);
    adoptClock("rtc");
}

void drawArcs() {
    const uint8_t shown[4] = {
        static_cast<uint8_t>(100 - hunger),
        energy,
        mood,
        bond,
    };
    for (int i = 0; i < 4; ++i) {
        float start = -180.0f + i * 90.0f + 6.0f;
        canvas.fillArc(120, 120, 116, 108, start, start + 78.0f, 0x18C3);
        float sweep = shown[i] * 0.78f;
        if (sweep > 1.0f) {
            canvas.fillArc(120, 120, 116, 108, start, start + sweep, arcColor(i));
        }
    }
}

void drawLabel(const char* text) {
    canvas.setFont(&fonts::Font2);
    canvas.setTextDatum(middle_center);
    canvas.setTextColor(TFT_WHITE);
    int16_t width = canvas.textWidth(text);
    int16_t box = width + 16;
    canvas.fillRoundRect(120 - box / 2, 8, box, 20, 8, 0x1082);
    canvas.drawString(text, 120, 18);
}

void drawScene(const PetFrame& pf) {
    uint32_t t0 = micros();
    sceneDraw(canvas, sky, pf.clip, pf.frame, asleep);
    uint32_t t1 = micros();

    if (focusing) {
        uint32_t elapsed = millis() - focusStart;
        uint32_t left = elapsed >= kFocusMs ? 0 : (kFocusMs - elapsed) / 1000;
        float sweep = (1.0f - static_cast<float>(elapsed) / kFocusMs) * 360.0f;
        if (sweep < 0) sweep = 0;
        canvas.fillArc(120, 120, 116, 108, -90.0f, -90.0f + sweep, 0x3ECA);
        drawLabel(String(left).c_str());
    } else {
        drawArcs();
        if (asleep) {
            drawLabel("Sleep");
        } else if (millis() < wheelUntil) {
            drawLabel(kActionName[action]);
        } else {
            char clockLabel[16] = "";
            m5::rtc_datetime_t shown = M5Dial.Rtc.getDateTime();
            if (shown.isValid() && shown.date.year >= 2024) {
                int hour = shown.time.hours;
                const char* suffix = hour >= 12 ? "pm" : "am";
                hour %= 12;
                if (hour == 0) hour = 12;
                snprintf(clockLabel, sizeof(clockLabel), "%d:%02d%s", hour, shown.time.minutes, suffix);
            }
            if (clockLabel[0] && sky.known) {
                char both[24];
                snprintf(both, sizeof(both), "%s  %dF", clockLabel, sky.tempF);
                drawLabel(both);
            } else if (clockLabel[0]) {
                drawLabel(clockLabel);
            } else if (sky.known) {
                char temp[8];
                snprintf(temp, sizeof(temp), "%dF", sky.tempF);
                drawLabel(temp);
            }
        }
    }
    uint32_t t2 = micros();
    canvas.pushSprite(&M5Dial.Display, 0, 0);
    uint32_t t3 = micros();

    static uint32_t perfWarmup = 0;
    static uint32_t perfCount = 0;
    static uint32_t perfStartMs = 0;
    static uint64_t perfSceneUs = 0;
    static uint64_t perfPushUs = 0;
    static bool perfLogged = false;
    if (!perfLogged && millis() > 11000) {
        if (perfWarmup < 10) {
            ++perfWarmup;
        } else {
            if (perfCount == 0) perfStartMs = millis();
            perfSceneUs += (t1 - t0);
            perfPushUs += (t3 - t2);
            ++perfCount;
            if (perfCount >= 60) {
                uint32_t elapsedMs = millis() - perfStartMs;
                float fps = elapsedMs > 0 ? (perfCount * 1000.0f / elapsedMs) : 0.0f;
                Serial.printf("[perf] fps=%.1f decode=%.1fms push=%.1fms heap=%u\n",
                              fps,
                              (perfSceneUs / static_cast<float>(perfCount)) / 1000.0f,
                              (perfPushUs / static_cast<float>(perfCount)) / 1000.0f,
                              static_cast<unsigned>(ESP.getFreeHeap()));
                perfLogged = true;
            }
        }
    }
}

void doFeed(uint32_t nowMs) {
    if (asleep) {
        asleep = false;
        M5Dial.Display.setBrightness(brightness);
        petSetSleep(&pet, false, nowMs);
    }
    hunger = clampStat(hunger - 28);
    mood = clampStat(mood + 8);
    bond = clampStat(bond + 2);
    beep(880, 40);
    petTrigger(&pet, kClipEat, nowMs);
    saveStats();
    Serial.printf("[feed] hunger=%u mood=%u\n", hunger, mood);
}

void doPlay(uint32_t nowMs) {
    if (asleep) {
        asleep = false;
        M5Dial.Display.setBrightness(brightness);
        petSetSleep(&pet, false, nowMs);
    }
    mood = clampStat(mood + 16);
    energy = clampStat(energy - 8);
    bond = clampStat(bond + 6);
    beep(1320, 30);
    petTrigger(&pet, kClipPlay, nowMs);
    saveStats();
    Serial.printf("[play] mood=%u energy=%u bond=%u\n", mood, energy, bond);
}

void doPet(uint32_t nowMs) {
    bond = clampStat(bond + 3);
    mood = clampStat(mood + 5);
    beep(1760, 20);
    petTrigger(&pet, kClipPet, nowMs);
    saveStats();
    Serial.printf("[pet] bond=%u mood=%u\n", bond, mood);
}

void doGlance(uint32_t nowMs) {
    beep(1040, 16);
    petTrigger(&pet, kClipGlance, nowMs);
    Serial.println("[window] glance");
}

void doQuake(uint32_t nowMs, float mag, const char* place) {
    if (asleep) {
        asleep = false;
        M5Dial.Display.setBrightness(brightness);
        petSetSleep(&pet, false, nowMs);
    }
    beep(520, 45);
    petTrigger(&pet, kClipQuake, nowMs);
    Serial.printf("[quake] M%.1f %s -> ears up\n", mag, place ? place : "test");
}

void setSleepMode(bool nextAsleep, uint32_t nowMs) {
    if (focusing) {
        focusing = false;
        petSetFocus(&pet, false, nowMs);
    }
    asleep = nextAsleep;
    petSetSleep(&pet, asleep, nowMs);
    M5Dial.Display.setBrightness(asleep ? 16 : brightness);
    beep(400, 40);
    saveStats();
    Serial.println(asleep ? "[sleep] on" : "[sleep] off");
}

void doAction(uint32_t nowMs) {
    switch (action) {
        case kFeed:
            doFeed(nowMs);
            break;
        case kPlay:
            doPlay(nowMs);
            break;
        case kFocus:
            focusing = true;
            focusStart = nowMs;
            petSetFocus(&pet, true, nowMs);
            beep(660, 50);
            Serial.println("[focus] start 60s");
            break;
        case kLamp:
            if (brightness < 80) brightness = 140;
            else if (brightness < 180) brightness = 220;
            else brightness = 50;
            M5Dial.Display.setBrightness(brightness);
            beep(500, 20);
            saveStats();
            Serial.printf("[lamp] brightness=%u\n", brightness);
            break;
    }
    wheelUntil = nowMs + kWheelMs;
}

void finishFocus(bool completed, uint32_t nowMs) {
    focusing = false;
    petSetFocus(&pet, false, nowMs);
    if (completed) {
        bond = clampStat(bond + 10);
        mood = clampStat(mood + 12);
        energy = clampStat(energy - 4);
        beep(990, 60);
        Serial.printf("[focus] done bond=%u mood=%u\n", bond, mood);
    } else {
        Serial.println("[focus] cancelled");
    }
    saveStats();
}

bool pollRfid(uint32_t nowMs) {
    if (nowMs - lastRfidPoll < kRfidPollMs) return false;
    lastRfidPoll = nowMs;

    if (!M5Dial.Rfid.PICC_IsNewCardPresent() || !M5Dial.Rfid.PICC_ReadCardSerial()) {
        return false;
    }

    char uid[24] = "";
    int pos = 0;
    for (byte i = 0; i < M5Dial.Rfid.uid.size && pos + 2 < static_cast<int>(sizeof(uid)); ++i) {
        pos += snprintf(uid + pos, sizeof(uid) - pos, "%02X", M5Dial.Rfid.uid.uidByte[i]);
    }
    M5Dial.Rfid.PICC_HaltA();
    M5Dial.Rfid.PCD_StopCrypto1();

    if (!uid[0]) return false;
    if (strcmp(uid, lastRfidUid) == 0 && (nowMs - lastRfidSeenMs) < kRfidCooldownMs) {
        return false;
    }
    std::strncpy(lastRfidUid, uid, sizeof(lastRfidUid) - 1);
    lastRfidUid[sizeof(lastRfidUid) - 1] = '\0';
    lastRfidSeenMs = nowMs;

    if (homeCfg.treatUid[0] && strcmp(uid, homeCfg.treatUid) == 0) {
        Serial.printf("[rfid] treat card %s -> eat\n", uid);
        doFeed(nowMs);
    } else if (homeCfg.toyUid[0] && strcmp(uid, homeCfg.toyUid) == 0) {
        Serial.printf("[rfid] toy card %s -> play\n", uid);
        doPlay(nowMs);
    } else if (!homeCfg.treatUid[0]) {
        std::strncpy(homeCfg.treatUid, uid, sizeof(homeCfg.treatUid) - 1);
        netSaveRfid(homeCfg);
        Serial.printf("[rfid] paired treat %s -> eat\n", uid);
        doFeed(nowMs);
    } else if (!homeCfg.toyUid[0]) {
        std::strncpy(homeCfg.toyUid, uid, sizeof(homeCfg.toyUid) - 1);
        netSaveRfid(homeCfg);
        Serial.printf("[rfid] paired toy %s -> play\n", uid);
        doPlay(nowMs);
    } else {
        Serial.printf("[rfid] seen card %s (reassign on http://pixel.local)\n", uid);
        doPet(nowMs);
    }
    return true;
}

}  // namespace

void setup() {
    auto cfg = M5.config();
    M5Dial.begin(cfg, true, true);
    Serial.begin(115200);
    delay(200);

    netLoad(&sky, &homeCfg);
    prefs.begin("loop", false);
    loadStats();

    bool held = false;
    uint32_t waitStart = millis();
    while (millis() - waitStart < 700) {
        M5Dial.update();
        if (M5Dial.BtnA.isPressed()) held = true;
        delay(10);
    }
    if (held || prefs.getBool("wifiSetup", false) || !netHasWifi()) {
        prefs.putBool("wifiSetup", false);
        prefs.putBool("asleep", false);
        netPortal();
    }

    canvas.setColorDepth(16);
    if (!canvas.createSprite(kRoomW, kRoomH)) {
        Serial.println("[boot] sprite alloc failed");
        return;
    }

    uint32_t nowMs = millis();
    petInit(&pet, asleep, nowMs);
    petSetQuiet(&pet, isQuietHoursNow(), nowMs);
    M5Dial.Display.setBrightness(asleep ? 16 : brightness);
    lastEncoder = M5Dial.Encoder.read();
    lastDecay = nowMs;

    netBegin(sky, homeCfg);
    drawScene(petTick(&pet, nowMs));
    Serial.printf("[boot] %s is home (rfid on)\n", homeCfg.name);
}

void loop() {
    M5Dial.update();
    bool dirty = false;
    uint32_t nowMs = millis();

    if (nowMs - lastDecay >= kDecayMs) {
        int steps = (nowMs - lastDecay) / kDecayMs;
        lastDecay += steps * kDecayMs;
        applyDecay(steps);
        m5::rtc_datetime_t clock = M5Dial.Rtc.getDateTime();
        if (clock.isValid()) lastEpoch = epochMinutes(clock);
        saveStats();
        dirty = true;
    }

    if (focusing && nowMs - focusStart >= kFocusMs) {
        finishFocus(true, nowMs);
        dirty = true;
    }

    long raw = M5Dial.Encoder.read();
    long delta = raw - lastEncoder;
    if (!asleep && !focusing && abs(delta) >= kPulsesPerDetent) {
        int steps = static_cast<int>(delta / kPulsesPerDetent);
        lastEncoder += steps * kPulsesPerDetent;
        int next = (static_cast<int>(action) + steps) % kActionCount;
        if (next < 0) next += kActionCount;
        action = static_cast<uint8_t>(next);
        wheelUntil = nowMs + kWheelMs;
        beep(steps > 0 ? 1480 : 1100, 12);
        dirty = true;
    } else if (abs(delta) >= kPulsesPerDetent) {
        lastEncoder = raw;
    }

    if (M5Dial.BtnA.pressedFor(4000) && !setupHoldHandled) {
        setupHoldHandled = true;
        longPressHandled = true;
        asleep = false;
        prefs.putBool("asleep", false);
        prefs.putBool("wifiSetup", true);
        Serial.println("[wifi] hold -> setup");
        delay(80);
        ESP.restart();
    }
    if (M5Dial.BtnA.pressedFor(700) && !longPressHandled) {
        longPressHandled = true;
        setSleepMode(!asleep, nowMs);
        dirty = true;
    }
    if (M5Dial.BtnA.wasReleased()) {
        if (!longPressHandled) {
            if (asleep) {
                setSleepMode(false, nowMs);
            } else if (focusing) {
                finishFocus(false, nowMs);
            } else {
                doAction(nowMs);
            }
            dirty = true;
        }
        longPressHandled = false;
    }

    auto touch = M5Dial.Touch.getDetail();
    if (touch.wasPressed() && !asleep && !focusing && nowMs - lastTouch > kTouchCooldownMs) {
        int x = touch.x;
        int y = touch.y;
        if (inCircle(x, y, 34, 150, 30)) {
            lastTouch = nowMs;
            doFeed(nowMs);
            dirty = true;
        } else if (inCircle(x, y, kWinCx, kWinCy, 44)) {
            lastTouch = nowMs;
            doGlance(nowMs);
            dirty = true;
        } else if (inCircle(x, y, 196, 94, 40)) {
            lastTouch = nowMs;
            doPlay(nowMs);
            dirty = true;
        } else if (inCircle(x, y, 112, 155, 56)) {
            lastTouch = nowMs;
            doPet(nowMs);
            dirty = true;
        }
    }

    if (!focusing && pollRfid(nowMs)) {
        dirty = true;
    }

    // Network, phone page, presence, weather, and earthquake polling (non-blocking).
    int prevRainProb = sky.rainProb;
    bool wasRaining = skyRaining(sky);
    PhoneSnapshot snap = {
        hunger,
        energy,
        mood,
        bond,
        asleep,
        focusing,
        pet.quiet,
        phoneHome,
        petClipName(pet.active),
        skySummary(sky),
        lastRfidUid,
    };
    NetEvents ev = netPoll(&sky, &homeCfg, snap);

    if (ev.presenceUpdated && ev.phoneHome != phoneHome) {
        phoneHome = ev.phoneHome;
        Serial.printf("[home] phone %s\n", phoneHome ? "here" : "away");
    }
    if (ev.clockSynced) {
        adoptClock("ntp");
        dirty = true;
    }
    if (ev.weatherUpdated) {
        bool rainRising = (skyRaining(sky) && !wasRaining) ||
                          (sky.rainProb >= 40 && sky.rainProb >= prevRainProb + 15);
        if (rainRising && !asleep && !focusing) {
            petTrigger(&pet, kClipGlance, nowMs);
            Serial.printf("[sky] rain chance %d%% -> glance\n", sky.rainProb);
        }
        dirty = true;
    }
    if (ev.quakeHit) {
        doQuake(nowMs, homeCfg.lastQuakeMag, homeCfg.lastQuakePlace);
        dirty = true;
    }
    if (ev.cmd != kNetNone) {
        switch (ev.cmd) {
            case kNetFeed: doFeed(nowMs); break;
            case kNetPlay: doPlay(nowMs); break;
            case kNetPet: doPet(nowMs); break;
            case kNetSleepToggle: setSleepMode(!asleep, nowMs); break;
            case kNetGlance: doGlance(nowMs); break;
            case kNetQuakeTest: doQuake(nowMs, 3.5f, "test"); break;
            case kNetBindTreat:
                if (lastRfidUid[0]) {
                    std::strncpy(homeCfg.treatUid, lastRfidUid, sizeof(homeCfg.treatUid) - 1);
                    if (strcmp(homeCfg.toyUid, lastRfidUid) == 0) homeCfg.toyUid[0] = '\0';
                    netSaveRfid(homeCfg);
                    Serial.printf("[rfid] set treat %s\n", homeCfg.treatUid);
                }
                break;
            case kNetBindToy:
                if (lastRfidUid[0]) {
                    std::strncpy(homeCfg.toyUid, lastRfidUid, sizeof(homeCfg.toyUid) - 1);
                    if (strcmp(homeCfg.treatUid, lastRfidUid) == 0) homeCfg.treatUid[0] = '\0';
                    netSaveRfid(homeCfg);
                    Serial.printf("[rfid] set toy %s\n", homeCfg.toyUid);
                }
                break;
            case kNetClearRfid:
                homeCfg.treatUid[0] = '\0';
                homeCfg.toyUid[0] = '\0';
                netSaveRfid(homeCfg);
                Serial.println("[rfid] cleared bindings");
                break;
            case kNetMarkHome:
                phoneHome = true;
                Serial.println("[home] phone marked here");
                break;
            case kNetMarkAway:
                phoneHome = false;
                Serial.println("[home] phone marked away");
                break;
            default: break;
        }
        dirty = true;
    }

    // Re-evaluate quiet work hours continuously (weekday work hours & phone away).
    petSetQuiet(&pet, isQuietHoursNow(), nowMs);

    PetFrame pf = petTick(&pet, nowMs);
    static ClipId lastClip = kClipCount;
    static uint16_t lastFrame = 65535;
    if (pf.clip != lastClip || pf.frame != lastFrame) {
        lastClip = pf.clip;
        lastFrame = pf.frame;
        dirty = true;
    }
    if (!asleep && !focusing && wheelUntil != 0 && nowMs > wheelUntil) {
        wheelUntil = 0;
        dirty = true;
    }

    m5::rtc_datetime_t face = M5Dial.Rtc.getDateTime();
    static int lastShownMinute = -1;
    if (face.isValid() && face.time.minutes != lastShownMinute) {
        lastShownMinute = face.time.minutes;
        dirty = true;
    }

    if (dirty) drawScene(pf);
    delay(1);
}
