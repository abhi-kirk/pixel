#pragma once

#include <stdint.h>

struct Sky {
    bool known;
    int code;
    int tempF;
    int windKmh;
    int cloudPct;
    bool cloudKnown;
    int rainProb;
    bool rainKnown;
    int sunriseMin;
    int sunsetMin;
    float lat;
    float lon;
    bool hasLat;
    char place[32];
};

struct HomeConfig {
    char name[24];
    uint8_t workStart;
    uint8_t workEnd;
    bool pinSet;
    float pinLat;
    float pinLon;
    bool quakeOn;
    char treatUid[24];
    char toyUid[24];
    char phoneIp[20];
    char lastQuakeId[32];
    float lastQuakeMag;
    char lastQuakePlace[64];
};

struct PhoneSnapshot {
    uint8_t hunger;
    uint8_t energy;
    uint8_t mood;
    uint8_t bond;
    bool asleep;
    bool focusing;
    bool quiet;
    bool phoneHome;
    const char* clipName;
    const char* skyText;
    const char* lastRfidUid;
};

enum NetCommand : uint8_t {
    kNetNone = 0,
    kNetFeed,
    kNetPlay,
    kNetPet,
    kNetSleepToggle,
    kNetGlance,
    kNetQuakeTest,
    kNetBindTreat,
    kNetBindToy,
    kNetClearRfid,
    kNetMarkHome,
    kNetMarkAway,
};

struct NetEvents {
    bool weatherUpdated;
    bool clockSynced;
    bool quakeHit;
    bool presenceUpdated;
    bool phoneHome;
    bool configChanged;
    NetCommand cmd;
};

bool netHasWifi();
void netLoad(Sky* sky, HomeConfig* cfg);
void netSaveRfid(const HomeConfig& cfg);
void netPortal();
void netBegin(const Sky& sky, const HomeConfig& cfg);
NetEvents netPoll(Sky* sky, HomeConfig* cfg, const PhoneSnapshot& snap);

bool skyRaining(const Sky& sky);
bool skySnowing(const Sky& sky);
bool skyThunder(const Sky& sky);
