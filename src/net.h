#pragma once

#include <stdint.h>

struct Sky {
    bool known;
    int code;
    int tempF;
    int windKmh;
};

bool netHasWifi();
void netLoad(Sky* sky);
void netPortal();
bool netFetch(Sky* sky, bool* clockSynced);
bool skyRaining(const Sky& sky);
bool skySnowing(const Sky& sky);
