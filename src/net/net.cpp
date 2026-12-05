#include "net/net.h"

#include <DNSServer.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <M5Dial.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <cstring>
#include <cmath>
#include <errno.h>
#include <esp_sntp.h>
#include <fcntl.h>
#include <lwip/etharp.h>
#include <lwip/ip4_addr.h>
#include <lwip/netif.h>
#include <lwip/sockets.h>
#include <time.h>

namespace {

constexpr char kApName[] = "Pixel-Setup";
constexpr char kNs[] = "loopnet";
constexpr uint32_t kWeatherIntervalMs = 20UL * 60UL * 1000UL;
constexpr uint32_t kWeatherRetryMs = 90UL * 1000UL;
constexpr uint32_t kQuakeIntervalMs = 15UL * 60UL * 1000UL;
constexpr uint32_t kProbeIntervalMs = 2UL * 60UL * 1000UL;
constexpr uint32_t kPhoneFreshMs = 20UL * 60UL * 1000UL;

portMUX_TYPE gMux = portMUX_INITIALIZER_UNLOCKED;

struct WorkerConfig {
    char ssid[64];
    char pass[64];
    char zone[48];
    bool namedZone;
    bool tzPhone;
    int tzOffset;
    bool ntpOk;
    bool pinSet;
    float pinLat;
    float pinLon;
    bool hasPlace;
    float lat;
    float lon;
    bool quakeOn;
    char lastQuakeId[32];
    char phoneIp[20];
    bool forceRefresh;
};

struct WorkerInbox {
    bool hasPlace;
    float lat;
    float lon;
    int tzOffset;
    bool updateTz;

    bool hasSky;
    Sky sky;

    bool hasNtp;
    time_t ntpUtc;
    int ntpTz;

    bool hasQuake;
    char quakeId[32];
    float quakeMag;
    char quakePlace[64];

    bool hasProbe;
    bool probeSeen;
};

WorkerConfig gWork = {};
WorkerInbox gInbox = {};
WebServer gServer(80);
bool gServerStarted = false;
bool gMdnsStarted = false;
bool gWorkerStarted = false;

PhoneSnapshot gSnap = {};
Sky gSnapSky = {};
HomeConfig gSnapCfg = {};
NetCommand gPendingCmd = kNetNone;
bool gSettingsDirty = false;
uint32_t gLastPhoneHttpMs = 0;
uint8_t gMissedProbes = 0;
bool gPhoneIpDirty = false;
bool gPhoneSeenNow = false;
char gLatestPhoneIp[20] = "";

void copyStr(char* dst, size_t dstSize, const String& src) {
    if (dstSize == 0) return;
    size_t n = src.length();
    if (n >= dstSize) n = dstSize - 1;
    std::memcpy(dst, src.c_str(), n);
    dst[n] = '\0';
}

String htmlEscape(const String& in) {
    String out;
    out.reserve(in.length() + 8);
    for (unsigned i = 0; i < in.length(); ++i) {
        char c = in[i];
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else out += c;
    }
    return out;
}

String jsonEscape(const char* in) {
    if (!in) return "";
    String out;
    for (const char* p = in; *p; ++p) {
        char c = *p;
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (static_cast<unsigned char>(c) >= 0x20) out += c;
    }
    return out;
}

bool readNumber(const String& body, const char* key, float* out, int from = 0) {
    int at = body.indexOf(key, from);
    if (at < 0) return false;
    at = body.indexOf(':', at);
    if (at < 0) return false;
    ++at;
    while (at < body.length() && (body[at] == ' ' || body[at] == '\n' || body[at] == '\r' || body[at] == '\t')) {
        ++at;
    }
    if (at >= body.length() || body[at] == '"') return false;
    *out = body.substring(at).toFloat();
    return true;
}

bool readArrayNumber(const String& body, const char* key, float* out, int from = 0) {
    int at = body.indexOf(key, from);
    if (at < 0) return false;
    at = body.indexOf('[', at);
    if (at < 0) return false;
    ++at;
    while (at < body.length() && (body[at] == ' ' || body[at] == '\n' || body[at] == '\r' || body[at] == '\t')) {
        ++at;
    }
    if (at >= body.length() || body[at] == ']' || body[at] == 'n' || body[at] == '"') return false;
    *out = body.substring(at).toFloat();
    return true;
}

bool readJsonString(const String& body, const char* key, String* out, int from = 0) {
    int at = body.indexOf(key, from);
    if (at < 0) return false;
    at = body.indexOf(':', at);
    if (at < 0) return false;
    at = body.indexOf('"', at + 1);
    if (at < 0) return false;
    ++at;
    int end = at;
    while (end < body.length() && body[end] != '"') {
        if (body[end] == '\\' && end + 1 < body.length()) end += 2;
        else ++end;
    }
    if (end >= body.length()) return false;
    *out = body.substring(at, end);
    return true;
}

bool readIsoMinutes(const String& body, const char* key, int* outMin, int from = 0) {
    int at = body.indexOf(key, from);
    if (at < 0) return false;
    at = body.indexOf('T', at);
    if (at < 0 || at + 5 >= body.length()) return false;
    int hh = body.substring(at + 1, at + 3).toInt();
    int mm = body.substring(at + 4, at + 6).toInt();
    if (hh < 0 || hh > 23 || mm < 0 || mm > 59) return false;
    *outMin = hh * 60 + mm;
    return true;
}

String loadSsid() {
    Preferences prefs;
    prefs.begin(kNs, true);
    String ssid = prefs.getString("ssid", "");
    prefs.end();
    return ssid;
}

String loadPass() {
    Preferences prefs;
    prefs.begin(kNs, true);
    String pass = prefs.getString("pass", "");
    prefs.end();
    return pass;
}

bool zoneOk(const String& zone) {
    if (zone.length() < 3 || zone.length() > 48 || zone.indexOf('/') < 0) return false;
    for (unsigned i = 0; i < zone.length(); ++i) {
        char c = zone[i];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '/' || c == '_' || c == '-' || c == '+';
        if (!ok) return false;
    }
    return true;
}

String urlEncode(const String& in) {
    String out;
    const char* hex = "0123456789ABCDEF";
    for (unsigned i = 0; i < in.length(); ++i) {
        unsigned char c = static_cast<unsigned char>(in[i]);
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0xF];
        }
    }
    return out;
}

void drawPortal(const char* detail) {
    auto& display = M5Dial.Display;
    display.fillScreen(TFT_BLACK);
    display.setTextDatum(middle_center);
    display.setTextColor(TFT_WHITE);
    display.setFont(&fonts::Font2);
    display.drawString("On your phone, join", 120, 78);
    display.setFont(&fonts::Font4);
    display.drawString(kApName, 120, 118);
    display.setFont(&fonts::Font2);
    display.setTextColor(0xFE75);
    display.drawString(detail, 120, 168);
}

bool probePhoneLan(const char* ipStr) {
    if (!ipStr || !ipStr[0] || WiFi.status() != WL_CONNECTED) return false;
    IPAddress target;
    if (!target.fromString(ipStr)) return false;

    // Brief non-blocking TCP connect to iOS lockdownd port 62078.
    // Either a connect OR an immediate RST (ECONNREFUSED) proves the phone is on the LAN.
    int sock = lwip_socket(AF_INET, SOCK_STREAM, 0);
    if (sock >= 0) {
        int flags = lwip_fcntl(sock, F_GETFL, 0);
        lwip_fcntl(sock, F_SETFL, flags | O_NONBLOCK);
        struct sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(62078);
        addr.sin_addr.s_addr = static_cast<uint32_t>(target);
        int r = lwip_connect(sock, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr));
        if (r == 0) {
            lwip_close(sock);
            return true;
        }
        if (errno == EINPROGRESS) {
            fd_set wfds;
            FD_ZERO(&wfds);
            FD_SET(sock, &wfds);
            struct timeval tv = {0, 650000};
            int sel = lwip_select(sock + 1, nullptr, &wfds, nullptr, &tv);
            if (sel > 0) {
                int soErr = 0;
                socklen_t len = sizeof(soErr);
                lwip_getsockopt(sock, SOL_SOCKET, SO_ERROR, &soErr, &len);
                lwip_close(sock);
                if (soErr == 0 || soErr == ECONNREFUSED) return true;
            } else {
                lwip_close(sock);
            }
        } else {
            int err = errno;
            lwip_close(sock);
            if (err == ECONNREFUSED) return true;
        }
    }

    // Fallback: check lwIP ARP table after the probe above triggered an ARP resolution.
    ip4_addr_t ip4;
    ip4.addr = static_cast<uint32_t>(target);
    struct eth_addr* ethRet = nullptr;
    const ip4_addr_t* ipRet = nullptr;
    for (struct netif* nif = netif_list; nif != nullptr; nif = nif->next) {
        if (etharp_find_addr(nif, &ip4, &ethRet, &ipRet) >= 0) {
            return true;
        }
    }
    return false;
}

void computeSolarFallback(float lat, float lon, int tzOffsetSec, int* sunriseMin, int* sunsetMin) {
    time_t nowUtc = 0;
    time(&nowUtc);
    if (nowUtc < 1700000000) return;
    time_t local = nowUtc + tzOffsetSec;
    struct tm t;
    gmtime_r(&local, &t);
    int doy = t.tm_yday + 1;

    // NOAA solar declination & hour-angle approximation (accurate within ~5 min).
    const double deg2rad = 3.14159265358979323846 / 180.0;
    double decl = -23.44 * cos((360.0 / 365.0) * (doy + 10) * deg2rad) * deg2rad;
    double latR = lat * deg2rad;
    double cosH = (cos(90.833 * deg2rad) - sin(latR) * sin(decl)) / (cos(latR) * cos(decl));
    if (cosH < -1.0) cosH = -1.0;
    if (cosH > 1.0) cosH = 1.0;
    double halfDayMin = (acos(cosH) / deg2rad) * 4.0;
    double tzHours = tzOffsetSec / 3600.0;
    double solarNoonMin = 720.0 + (tzHours * 15.0 - lon) * 4.0;
    int sr = static_cast<int>(solarNoonMin - halfDayMin + 0.5);
    int ss = static_cast<int>(solarNoonMin + halfDayMin + 0.5);
    if (sr < 0) sr = 0;
    if (sr > 1439) sr = 1439;
    if (ss < 0) ss = 0;
    if (ss > 1439) ss = 1439;
    if (*sunriseMin < 0) *sunriseMin = sr;
    if (*sunsetMin < 0) *sunsetMin = ss;
}

int metSymbolToWmo(const String& sym) {
    if (sym.indexOf("thunder") >= 0) return 95;
    if (sym.indexOf("snow") >= 0 || sym.indexOf("sleet") >= 0) return 73;
    if (sym.indexOf("rain") >= 0 || sym.indexOf("drizzle") >= 0 || sym.indexOf("shower") >= 0) return 61;
    if (sym.indexOf("fog") >= 0) return 45;
    if (sym.indexOf("cloudy") >= 0) return 3;
    if (sym.indexOf("partlycloudy") >= 0) return 2;
    return 0;
}

bool fetchMetNoFallback(const WorkerConfig& wc, float lat, float lon, Sky* outSky) {
    String url = "https://api.met.no/weatherapi/locationforecast/2.0/compact?lat=" +
                 String(lat, 4) + "&lon=" + String(lon, 4);
    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    http.setTimeout(8000);
    http.setUserAgent("PixelDial/2.0 (https://github.com/abhi-kirk/pixel)");
    if (!http.begin(client, url)) return false;

    int code = http.GET();
    if (code != 200) {
        http.end();
        Serial.printf("[wifi] met.no failed %d\n", code);
        return false;
    }

    // Stream only the first ~1800 bytes containing timeseries[0] so RAM stays tiny.
    WiFiClient* stream = http.getStreamPtr();
    String head;
    head.reserve(1850);
    uint8_t buf[256];
    uint32_t deadline = millis() + 4000;
    while (head.length() < 1800 && millis() < deadline) {
        int avail = stream->available();
        if (avail > 0) {
            int want = avail > static_cast<int>(sizeof(buf)) ? static_cast<int>(sizeof(buf)) : avail;
            if (head.length() + want > 1800) want = 1800 - head.length();
            int n = stream->readBytes(buf, want);
            for (int i = 0; i < n; ++i) head += static_cast<char>(buf[i]);
        } else if (!stream->connected()) {
            break;
        } else {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    http.end();

    int tsAt = head.indexOf("\"timeseries\":");
    if (tsAt < 0) return false;
    float tempC = 0, cloud = 0, windMs = 0, precipMm = 0;
    if (!readNumber(head, "\"air_temperature\"", &tempC, tsAt)) return false;
    readNumber(head, "\"cloud_area_fraction\"", &cloud, tsAt);
    readNumber(head, "\"wind_speed\"", &windMs, tsAt);
    int next1 = head.indexOf("\"next_1_hours\":", tsAt);
    String sym;
    if (next1 >= 0) {
        readJsonString(head, "\"symbol_code\"", &sym, next1);
        readNumber(head, "\"precipitation_amount\"", &precipMm, next1);
    }

    float tempF = tempC * 9.0f / 5.0f + 32.0f;
    outSky->known = true;
    outSky->tempF = static_cast<int>(tempF + (tempF >= 0 ? 0.5f : -0.5f));
    outSky->code = metSymbolToWmo(sym);
    outSky->windKmh = static_cast<int>(windMs * 3.6f + 0.5f);
    outSky->cloudPct = static_cast<int>(cloud + 0.5f);
    outSky->rainProb = precipMm > 0.1f ? 75 : (outSky->code >= 51 ? 65 : 0);
    outSky->sunriseMin = -1;
    outSky->sunsetMin = -1;
    outSky->lat = lat;
    outSky->lon = lon;
    outSky->hasLat = true;
    computeSolarFallback(lat, lon, wc.tzOffset, &outSky->sunriseMin, &outSky->sunsetMin);
    Serial.printf("[wifi] sky %dF code=%d cloud=%d%% rain=%d%% wind=%d sun=%02d:%02d-%02d:%02d (met.no/%s)\n",
                  outSky->tempF, outSky->code, outSky->cloudPct, outSky->rainProb, outSky->windKmh,
                  outSky->sunriseMin >= 0 ? outSky->sunriseMin / 60 : -1,
                  outSky->sunriseMin >= 0 ? outSky->sunriseMin % 60 : 0,
                  outSky->sunsetMin >= 0 ? outSky->sunsetMin / 60 : -1,
                  outSky->sunsetMin >= 0 ? outSky->sunsetMin % 60 : 0,
                  wc.pinSet ? "home-pin" : "ip");
    return true;
}

bool fetchWeatherOnce(const WorkerConfig& wc, Sky* outSky, int* outTz, bool* tzUpdated) {
    float lat = wc.pinSet ? wc.pinLat : wc.lat;
    float lon = wc.pinSet ? wc.pinLon : wc.lon;

    String url = "https://api.open-meteo.com/v1/forecast?latitude=" + String(lat, 4) +
                 "&longitude=" + String(lon, 4) +
                 "&current=temperature_2m,weather_code,wind_speed_10m,cloud_cover"
                 "&daily=sunrise,sunset,precipitation_probability_max&forecast_days=1"
                 "&temperature_unit=fahrenheit&wind_speed_unit=kmh&timezone=" +
                 (wc.namedZone ? urlEncode(String(wc.zone)) : String("auto"));
    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    http.setTimeout(8000);
    http.setUserAgent("PixelDial/2.0");
    if (http.begin(client, url)) {
        int code = http.GET();
        String body = http.getString();
        http.end();

        float temp = 0, wcode = 0, wind = 0, cloud = 0, rainProb = 0;
        int sunriseMin = -1, sunsetMin = -1;
        int currentAt = body.indexOf("\"current\":");
        if (currentAt < 0) currentAt = 0;
        int dailyAt = body.indexOf("\"daily\":");

        if (code == 200 &&
            readNumber(body, "\"temperature_2m\"", &temp, currentAt) &&
            readNumber(body, "\"weather_code\"", &wcode, currentAt)) {
            readNumber(body, "\"wind_speed_10m\"", &wind, currentAt);
            readNumber(body, "\"cloud_cover\"", &cloud, currentAt);
            if (dailyAt >= 0) {
                readIsoMinutes(body, "\"sunrise\"", &sunriseMin, dailyAt);
                readIsoMinutes(body, "\"sunset\"", &sunsetMin, dailyAt);
                readArrayNumber(body, "\"precipitation_probability_max\"", &rainProb, dailyAt);
            }
            outSky->known = true;
            outSky->tempF = static_cast<int>(temp + (temp >= 0 ? 0.5f : -0.5f));
            outSky->code = static_cast<int>(wcode);
            outSky->windKmh = static_cast<int>(wind + 0.5f);
            outSky->cloudPct = static_cast<int>(cloud + 0.5f);
            outSky->rainProb = static_cast<int>(rainProb + 0.5f);
            outSky->sunriseMin = sunriseMin;
            outSky->sunsetMin = sunsetMin;
            outSky->lat = lat;
            outSky->lon = lon;
            outSky->hasLat = true;

            float offset = 0;
            if ((wc.namedZone || !wc.tzPhone) && readNumber(body, "\"utc_offset_seconds\"", &offset)) {
                *outTz = static_cast<int>(offset);
                *tzUpdated = true;
            }
            computeSolarFallback(lat, lon, *outTz, &outSky->sunriseMin, &outSky->sunsetMin);
            Serial.printf("[wifi] sky %dF code=%d cloud=%d%% rain=%d%% wind=%d sun=%02d:%02d-%02d:%02d (%s)\n",
                          outSky->tempF, outSky->code, outSky->cloudPct, outSky->rainProb, outSky->windKmh,
                          outSky->sunriseMin >= 0 ? outSky->sunriseMin / 60 : -1,
                          outSky->sunriseMin >= 0 ? outSky->sunriseMin % 60 : 0,
                          outSky->sunsetMin >= 0 ? outSky->sunsetMin / 60 : -1,
                          outSky->sunsetMin >= 0 ? outSky->sunsetMin % 60 : 0,
                          wc.pinSet ? "home-pin" : "ip");
            return true;
        }
        Serial.printf("[wifi] open-meteo %d -> trying met.no\n", code);
    }
    return fetchMetNoFallback(wc, lat, lon, outSky);
}

bool fetchQuakeOnce(const WorkerConfig& wc, char* outId, size_t idLen, float* outMag, char* outPlace, size_t placeLen) {
    if (!wc.quakeOn) return false;
    float lat = wc.pinSet ? wc.pinLat : wc.lat;
    float lon = wc.pinSet ? wc.pinLon : wc.lon;

    time_t nowUtc = 0;
    time(&nowUtc);
    if (nowUtc < 1700000000) return false;
    time_t since = nowUtc - 2 * 3600;  // last 2 hours
    struct tm t;
    gmtime_r(&since, &t);
    char startBuf[32];
    strftime(startBuf, sizeof(startBuf), "%Y-%m-%dT%H:%M:%S", &t);

    String url = "https://earthquake.usgs.gov/fdsnws/event/1/query?format=geojson&limit=1"
                 "&minmagnitude=2.5&maxradiuskm=160&latitude=" + String(lat, 3) +
                 "&longitude=" + String(lon, 3) + "&starttime=" + String(startBuf);
    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    http.setTimeout(8000);
    http.setUserAgent("PixelDial/2.0");
    if (!http.begin(client, url)) return false;

    int code = http.GET();
    String body = http.getString();
    http.end();
    if (code != 200) return false;

    int featAt = body.indexOf("\"features\":[");
    if (featAt < 0) return false;
    int propsAt = body.indexOf("\"properties\":", featAt);
    if (propsAt < 0) return false;

    float mag = 0;
    String place, id;
    if (!readNumber(body, "\"mag\"", &mag, propsAt)) return false;
    readJsonString(body, "\"place\"", &place, propsAt);
    int idAt = body.indexOf("\"id\":", propsAt);
    if (idAt < 0 || !readJsonString(body, "\"id\"", &id, idAt)) return false;
    if (id.isEmpty() || id == wc.lastQuakeId) return false;

    copyStr(outId, idLen, id);
    *outMag = mag;
    copyStr(outPlace, placeLen, place);
    return true;
}

void netWorkerTask(void*) {
    uint32_t nextWeatherMs = 0;
    uint32_t nextQuakeMs = 15000;
    uint32_t nextProbeMs = 30000;
    bool ntpDoneThisBoot = false;

    while (true) {
        WorkerConfig wc;
        portENTER_CRITICAL(&gMux);
        wc = gWork;
        gWork.forceRefresh = false;
        portEXIT_CRITICAL(&gMux);

        if (wc.ssid[0] == '\0') {
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }

        if (WiFi.status() != WL_CONNECTED) {
            uint32_t start = millis();
            while (WiFi.status() != WL_CONNECTED && millis() - start < 8000) {
                vTaskDelay(pdMS_TO_TICKS(250));
            }
            if (WiFi.status() != WL_CONNECTED) {
                WiFi.reconnect();
                vTaskDelay(pdMS_TO_TICKS(5000));
                continue;
            }
            Serial.printf("[wifi] connected %s\n", WiFi.localIP().toString().c_str());
        }

        uint32_t nowMs = millis();
        bool needWeather = wc.forceRefresh || nowMs >= nextWeatherMs;
        bool needQuake = wc.quakeOn && (wc.forceRefresh || nowMs >= nextQuakeMs);
        bool needProbe = wc.phoneIp[0] != '\0' && nowMs >= nextProbeMs;

        // Run SNTP first so solar fallback & quake timestamps have true UTC.
        if (!ntpDoneThisBoot || needWeather) {
            sntp_set_sync_status(SNTP_SYNC_STATUS_RESET);
            configTime(0, 0, "pool.ntp.org", "time.nist.gov");
            uint32_t s = millis();
            while (sntp_get_sync_status() != SNTP_SYNC_STATUS_COMPLETED && millis() - s < 8000) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            if (sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) {
                time_t nowUtc = 0;
                time(&nowUtc);
                if (nowUtc > 1700000000) {
                    ntpDoneThisBoot = true;
                    portENTER_CRITICAL(&gMux);
                    gInbox.hasNtp = true;
                    gInbox.ntpUtc = nowUtc;
                    gInbox.ntpTz = wc.tzOffset;
                    portEXIT_CRITICAL(&gMux);
                }
            }
        }

        // IP place lookup only when neither home pin nor cached place exists.
        if (needWeather && !wc.pinSet && !wc.hasPlace) {
            HTTPClient http;
            http.setTimeout(8000);
            http.setUserAgent("PixelDial/2.0");
            if (http.begin("http://ip-api.com/json/?fields=status,lat,lon,offset")) {
                int code = http.GET();
                String body = http.getString();
                http.end();
                float foundLat = 0, foundLon = 0, foundOffset = 0;
                if (code == 200 && body.indexOf("success") >= 0 &&
                    readNumber(body, "\"lat\"", &foundLat) &&
                    readNumber(body, "\"lon\"", &foundLon) &&
                    readNumber(body, "\"offset\"", &foundOffset) &&
                    foundLat >= -90 && foundLat <= 90 && foundLon >= -180 && foundLon <= 180) {
                    wc.lat = foundLat;
                    wc.lon = foundLon;
                    wc.hasPlace = true;
                    bool updTz = !wc.tzPhone && !wc.namedZone;
                    if (updTz) wc.tzOffset = static_cast<int>(foundOffset);
                    portENTER_CRITICAL(&gMux);
                    gWork.lat = foundLat;
                    gWork.lon = foundLon;
                    gWork.hasPlace = true;
                    if (updTz) gWork.tzOffset = wc.tzOffset;
                    gInbox.hasPlace = true;
                    gInbox.lat = foundLat;
                    gInbox.lon = foundLon;
                    gInbox.tzOffset = wc.tzOffset;
                    gInbox.updateTz = updTz;
                    portEXIT_CRITICAL(&gMux);
                    Serial.printf("[wifi] place %.3f,%.3f tz=%d\n", foundLat, foundLon, static_cast<int>(foundOffset));
                }
            }
        }

        if (needWeather && (wc.pinSet || wc.hasPlace)) {
            Sky fetched = {};
            int newTz = wc.tzOffset;
            bool tzUpd = false;
            if (fetchWeatherOnce(wc, &fetched, &newTz, &tzUpd)) {
                nextWeatherMs = millis() + kWeatherIntervalMs;
                portENTER_CRITICAL(&gMux);
                gInbox.hasSky = true;
                gInbox.sky = fetched;
                if (tzUpd) {
                    gWork.tzOffset = newTz;
                    gInbox.tzOffset = newTz;
                    gInbox.updateTz = true;
                    wc.tzOffset = newTz;
                }
                portEXIT_CRITICAL(&gMux);
            } else {
                nextWeatherMs = millis() + kWeatherRetryMs;
            }
        }

        if (needQuake && (wc.pinSet || wc.hasPlace)) {
            nextQuakeMs = millis() + kQuakeIntervalMs;
            char qId[32] = "";
            float qMag = 0;
            char qPlace[64] = "";
            if (fetchQuakeOnce(wc, qId, sizeof(qId), &qMag, qPlace, sizeof(qPlace))) {
                portENTER_CRITICAL(&gMux);
                std::strncpy(gWork.lastQuakeId, qId, sizeof(gWork.lastQuakeId) - 1);
                gInbox.hasQuake = true;
                std::strncpy(gInbox.quakeId, qId, sizeof(gInbox.quakeId) - 1);
                gInbox.quakeMag = qMag;
                std::strncpy(gInbox.quakePlace, qPlace, sizeof(gInbox.quakePlace) - 1);
                portEXIT_CRITICAL(&gMux);
            }
        }

        if (needProbe) {
            nextProbeMs = millis() + kProbeIntervalMs;
            bool seen = probePhoneLan(wc.phoneIp);
            portENTER_CRITICAL(&gMux);
            gInbox.hasProbe = true;
            gInbox.probeSeen = seen;
            portEXIT_CRITICAL(&gMux);
        }

        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

void notePhoneVisit() {
    gLastPhoneHttpMs = millis();
    gMissedProbes = 0;
    gPhoneSeenNow = true;
    IPAddress remote = gServer.client().remoteIP();
    if (remote != IPAddress(0, 0, 0, 0)) {
        String ipStr = remote.toString();
        if (ipStr != gSnapCfg.phoneIp) {
            copyStr(gLatestPhoneIp, sizeof(gLatestPhoneIp), ipStr);
            gPhoneIpDirty = true;
        }
    }
}

static const char kPhoneHtml[] PROGMEM = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Pixel</title>
<style>
:root{color-scheme:dark;--bg:#1c140f;--card:#2a1f18;--line:#3d2f25;--ink:#f6efe6;--muted:#b9aa9a;--accent:#e7a15a;--good:#58c996;--blue:#5ea6ff;--rose:#f08ca8}
*{box-sizing:border-box}
body{margin:0;padding:18px 16px 36px;background:var(--bg);color:var(--ink);font:15px/1.45 system-ui,-apple-system,sans-serif;max-width:440px;margin-inline:auto}
header{display:flex;justify-content:space-between;align-items:center;margin-bottom:14px}
h1{margin:0;font-size:1.45rem;letter-spacing:-.01em}
.pill{font-size:12px;padding:4px 10px;border-radius:999px;background:#3a2b20;color:var(--ink)}
.pill.home{background:#214234;color:#8ef0c0}
.pill.quiet{background:#342d46;color:#c7b8ff}
.card{background:var(--card);border:1px solid var(--line);border-radius:16px;padding:14px 16px;margin-bottom:12px}
.card h2{margin:0 0 10px;font-size:.92rem;text-transform:uppercase;letter-spacing:.06em;color:var(--muted)}
.stat{margin-bottom:9px}
.stat:last-child{margin-bottom:0}
.stat-top{display:flex;justify-content:space-between;font-size:13px;margin-bottom:4px}
.bar{height:8px;border-radius:999px;background:#1a130e;overflow:hidden}
.fill{height:100%;border-radius:999px;transition:width .35s}
.grid{display:grid;grid-template-columns:repeat(3,1fr);gap:8px}
.grid2{display:grid;grid-template-columns:1fr 1fr;gap:8px}
button{appearance:none;border:1px solid var(--line);background:#3a2c22;color:var(--ink);border-radius:12px;padding:11px 8px;font:600 14px/1.1 inherit;cursor:pointer}
button:active{transform:scale(.98)}
button.primary{background:var(--accent);color:#1f140c;border-color:transparent}
.sky-row{display:flex;justify-content:space-between;align-items:baseline;gap:8px}
.temp{font-size:2rem;font-weight:700;line-height:1}
.meta{font-size:13px;color:var(--muted)}
.rfid{font-family:ui-monospace,Menlo,monospace;font-size:12px;color:#e4d6c5}
details summary{cursor:pointer;font-weight:600;color:var(--muted);list-style:none}
label{display:block;font-size:13px;color:var(--muted);margin:10px 0 4px}
input{width:100%;padding:9px 10px;border-radius:10px;border:1px solid var(--line);background:#1b130e;color:var(--ink);font:inherit}
.row{display:flex;gap:8px;align-items:center}
.check{display:flex;align-items:center;gap:8px;margin-top:10px;color:var(--ink)}
.check input{width:auto}
#toast{position:fixed;left:50%;bottom:16px;transform:translateX(-50%);background:#3b2c21;color:var(--ink);padding:8px 14px;border-radius:999px;font-size:13px;opacity:0;transition:opacity .2s;pointer-events:none;border:1px solid var(--line)}
#toast.show{opacity:1}
</style>
</head>
<body>
<header>
  <div>
    <h1 id="petName">Pixel</h1>
    <div class="meta" id="modeLine">Connecting...</div>
  </div>
  <span class="pill" id="presencePill">...</span>
</header>

<section class="card">
  <h2>Care</h2>
  <div class="grid">
    <button class="primary" onclick="act('feed')">Feed</button>
    <button onclick="act('play')">Play</button>
    <button onclick="act('pet')">Pet</button>
    <button id="sleepBtn" onclick="act('sleep')">Sleep</button>
    <button onclick="act('glance')">Glance</button>
    <button onclick="act('quake')">Quake</button>
  </div>
</section>

<section class="card">
  <h2>Stats</h2>
  <div class="stat"><div class="stat-top"><span>Fullness</span><span id="vFull">0%</span></div><div class="bar"><div id="bFull" class="fill" style="background:var(--accent)"></div></div></div>
  <div class="stat"><div class="stat-top"><span>Energy</span><span id="vEng">0%</span></div><div class="bar"><div id="bEng" class="fill" style="background:var(--blue)"></div></div></div>
  <div class="stat"><div class="stat-top"><span>Mood</span><span id="vMood">0%</span></div><div class="bar"><div id="bMood" class="fill" style="background:var(--rose)"></div></div></div>
  <div class="stat"><div class="stat-top"><span>Bond</span><span id="vBond">0%</span></div><div class="bar"><div id="bBond" class="fill" style="background:var(--good)"></div></div></div>
</section>

<section class="card">
  <h2>Home Sky</h2>
  <div class="sky-row">
    <div class="temp" id="skyTemp">--°F</div>
    <div id="skyText">Updating</div>
  </div>
  <div class="meta" id="skyMeta" style="margin-top:6px"></div>
  <div class="meta" id="quakeMeta" style="margin-top:4px"></div>
</section>

<section class="card">
  <h2>RFID Cards</h2>
  <div class="meta">Tap a card on the dial to pair Treat (eat) or Toy (play).</div>
  <div class="rfid" id="rfidInfo" style="margin:8px 0"></div>
  <div class="grid">
    <button onclick="act('bind_treat')">Set Treat</button>
    <button onclick="act('bind_toy')">Set Toy</button>
    <button onclick="act('clear_rfid')">Clear</button>
  </div>
</section>

<section class="card">
  <details id="cfgBox">
    <summary>Home pin, quiet hours &amp; settings</summary>
    <form id="cfgForm" onsubmit="saveCfg(event)">
      <label>Cat's name</label>
      <input id="fName" maxlength="20">
      <div class="grid2">
        <div><label>Work start (0-23)</label><input id="fStart" type="number" min="0" max="23"></div>
        <div><label>Work end (0-23)</label><input id="fEnd" type="number" min="0" max="23"></div>
      </div>
      <div class="grid2">
        <div><label>Home latitude</label><input id="fLat" type="text" placeholder="37.7749"></div>
        <div><label>Home longitude</label><input id="fLon" type="text" placeholder="-122.4194"></div>
      </div>
      <div class="grid2" style="margin-top:8px">
        <button type="button" onclick="useGeo()">Use phone pin</button>
        <button type="button" onclick="clearPin()">Use IP lookup</button>
      </div>
      <label class="check"><input id="fQuake" type="checkbox"> Watch nearby earthquakes</label>
      <div class="grid2" style="margin-top:12px">
        <button type="button" onclick="act('home')">I'm home</button>
        <button type="button" onclick="act('away')">I'm away</button>
      </div>
      <button class="primary" type="submit" style="width:100%;margin-top:10px">Save home settings</button>
    </form>
  </details>
</section>

<div id="toast"></div>
<script>
let hydrated=false;
const $=id=>document.getElementById(id);
function toast(msg){const t=$('toast');t.textContent=msg;t.classList.add('show');clearTimeout(t._tm);t._tm=setTimeout(()=>t.classList.remove('show'),1800);}
function fmtMin(m){if(m<0)return'--';const h=Math.floor(m/60),mm=String(m%60).padStart(2,'0'),ap=h>=12?'pm':'am',h12=h%12||12;return`${h12}:${mm}${ap}`;}
async function refresh(){
  try{
    const r=await fetch('/api/state');
    const s=await r.json();
    $('petName').textContent=s.name||'Pixel';
    document.title=s.name||'Pixel';
    const mode=s.asleep?'Sleeping':s.focusing?'Focusing':s.quiet?'Quiet hours':'Awake';
    $('modeLine').textContent=`${mode} · ${s.clip}`;
    const p=$('presencePill');
    p.textContent=s.phoneHome?'Home':(s.quiet?'Quiet':'Away');
    p.className='pill '+(s.phoneHome?'home':s.quiet?'quiet':'');
    $('sleepBtn').textContent=s.asleep?'Wake':'Sleep';
    const full=Math.max(0,100-s.hunger);
    $('vFull').textContent=full+'%';$('bFull').style.width=full+'%';
    $('vEng').textContent=s.energy+'%';$('bEng').style.width=s.energy+'%';
    $('vMood').textContent=s.mood+'%';$('bMood').style.width=s.mood+'%';
    $('vBond').textContent=s.bond+'%';$('bBond').style.width=s.bond+'%';
    $('skyTemp').textContent=s.sky.known?`${s.sky.tempF}°F`:'--°F';
    $('skyText').textContent=s.sky.summary;
    const pin=s.sky.pinSet?`Home pin (${s.sky.lat.toFixed(2)}, ${s.sky.lon.toFixed(2)})`:'IP location';
    $('skyMeta').textContent=`Clouds ${s.sky.cloudPct}% · Rain ${s.sky.rainProb}% · Sun ${fmtMin(s.sky.sunriseMin)}–${fmtMin(s.sky.sunsetMin)} · ${pin}`;
    $('quakeMeta').textContent=s.quake.mag>0?`Last nearby quake: M${s.quake.mag.toFixed(1)} ${s.quake.place}`:(s.quake.on?'Earthquake watch active':'Earthquake watch off');
    $('rfidInfo').textContent=`Last: ${s.rfid.last||'none'} | Treat: ${s.rfid.treat||'auto'} | Toy: ${s.rfid.toy||'auto'}`;
    if(!hydrated){
      hydrated=true;
      $('fName').value=s.name||'Pixel';
      $('fStart').value=s.workStart;
      $('fEnd').value=s.workEnd;
      $('fLat').value=s.sky.pinSet?s.sky.lat.toFixed(4):'';
      $('fLon').value=s.sky.pinSet?s.sky.lon.toFixed(4):'';
      $('fQuake').checked=!!s.quake.on;
    }
  }catch(e){}
}
async function act(name){
  const body=new URLSearchParams({action:name});
  await fetch('/api/action',{method:'POST',body});
  toast(name.replace('_',' '));
  setTimeout(refresh,180);
}
function useGeo(){
  if(!navigator.geolocation){toast('Location unavailable on HTTP');return;}
  navigator.geolocation.getCurrentPosition(pos=>{
    $('fLat').value=pos.coords.latitude.toFixed(4);
    $('fLon').value=pos.coords.longitude.toFixed(4);
    toast('Pin filled — tap Save');
  },()=>toast('Enter lat/lon manually'));
}
async function clearPin(){
  $('fLat').value='';$('fLon').value='';
  const body=new URLSearchParams({clearPin:'1',name:$('fName').value,workStart:$('fStart').value,workEnd:$('fEnd').value,quakeOn:$('fQuake').checked?'1':'0'});
  await fetch('/api/settings',{method:'POST',body});
  toast('Switched to IP lookup');setTimeout(refresh,300);
}
async function saveCfg(e){
  e.preventDefault();
  const body=new URLSearchParams({
    name:$('fName').value,workStart:$('fStart').value,workEnd:$('fEnd').value,
    lat:$('fLat').value,lon:$('fLon').value,quakeOn:$('fQuake').checked?'1':'0'
  });
  await fetch('/api/settings',{method:'POST',body});
  toast('Saved home settings');
  setTimeout(refresh,300);
}
refresh();
setInterval(refresh,3000);
</script>
</body>
</html>)HTML";

void setupHttpServer() {
    gServer.on("/", HTTP_GET, []() {
        notePhoneVisit();
        gServer.send_P(200, "text/html", kPhoneHtml);
    });

    gServer.on("/api/state", HTTP_GET, []() {
        notePhoneVisit();
        String j;
        j.reserve(560);
        j += "{\"name\":\""; j += jsonEscape(gSnapCfg.name);
        j += "\",\"hunger\":"; j += gSnap.hunger;
        j += ",\"energy\":"; j += gSnap.energy;
        j += ",\"mood\":"; j += gSnap.mood;
        j += ",\"bond\":"; j += gSnap.bond;
        j += ",\"asleep\":"; j += gSnap.asleep ? "true" : "false";
        j += ",\"focusing\":"; j += gSnap.focusing ? "true" : "false";
        j += ",\"quiet\":"; j += gSnap.quiet ? "true" : "false";
        j += ",\"phoneHome\":"; j += gSnap.phoneHome ? "true" : "false";
        j += ",\"clip\":\""; j += jsonEscape(gSnap.clipName);
        j += "\",\"workStart\":"; j += gSnapCfg.workStart;
        j += ",\"workEnd\":"; j += gSnapCfg.workEnd;
        j += ",\"sky\":{\"known\":"; j += gSnapSky.known ? "true" : "false";
        j += ",\"tempF\":"; j += gSnapSky.tempF;
        j += ",\"summary\":\""; j += jsonEscape(gSnap.skyText);
        j += "\",\"cloudPct\":"; j += gSnapSky.cloudPct;
        j += ",\"rainProb\":"; j += gSnapSky.rainProb;
        j += ",\"sunriseMin\":"; j += gSnapSky.sunriseMin;
        j += ",\"sunsetMin\":"; j += gSnapSky.sunsetMin;
        j += ",\"pinSet\":"; j += gSnapCfg.pinSet ? "true" : "false";
        j += ",\"lat\":"; j += String(gSnapCfg.pinSet ? gSnapCfg.pinLat : gSnapSky.lat, 4);
        j += ",\"lon\":"; j += String(gSnapCfg.pinSet ? gSnapCfg.pinLon : gSnapSky.lon, 4);
        j += "},\"quake\":{\"on\":"; j += gSnapCfg.quakeOn ? "true" : "false";
        j += ",\"mag\":"; j += String(gSnapCfg.lastQuakeMag, 1);
        j += ",\"place\":\""; j += jsonEscape(gSnapCfg.lastQuakePlace);
        j += "\"},\"rfid\":{\"last\":\""; j += jsonEscape(gSnap.lastRfidUid);
        j += "\",\"treat\":\""; j += jsonEscape(gSnapCfg.treatUid);
        j += "\",\"toy\":\""; j += jsonEscape(gSnapCfg.toyUid);
        j += "\"}}";
        gServer.send(200, "application/json", j);
    });

    gServer.on("/api/action", HTTP_POST, []() {
        String a = gServer.arg("action");
        if (a != "away") notePhoneVisit();
        if (a == "feed") gPendingCmd = kNetFeed;
        else if (a == "play") gPendingCmd = kNetPlay;
        else if (a == "pet") gPendingCmd = kNetPet;
        else if (a == "sleep") gPendingCmd = kNetSleepToggle;
        else if (a == "glance") gPendingCmd = kNetGlance;
        else if (a == "quake") gPendingCmd = kNetQuakeTest;
        else if (a == "bind_treat") gPendingCmd = kNetBindTreat;
        else if (a == "bind_toy") gPendingCmd = kNetBindToy;
        else if (a == "clear_rfid") gPendingCmd = kNetClearRfid;
        else if (a == "home") gPendingCmd = kNetMarkHome;
        else if (a == "away") gPendingCmd = kNetMarkAway;
        gServer.send(200, "application/json", "{\"ok\":true}");
    });

    gServer.on("/api/settings", HTTP_POST, []() {
        notePhoneVisit();
        String name = gServer.arg("name");
        name.trim();
        if (name.length() > 0) copyStr(gSnapCfg.name, sizeof(gSnapCfg.name), name);

        int ws = gServer.arg("workStart").toInt();
        int we = gServer.arg("workEnd").toInt();
        if (ws >= 0 && ws <= 23) gSnapCfg.workStart = static_cast<uint8_t>(ws);
        if (we >= 0 && we <= 23) gSnapCfg.workEnd = static_cast<uint8_t>(we);

        gSnapCfg.quakeOn = (gServer.arg("quakeOn") == "1" || gServer.arg("quakeOn") == "true");

        if (gServer.arg("clearPin") == "1") {
            gSnapCfg.pinSet = false;
        } else {
            String latS = gServer.arg("lat");
            String lonS = gServer.arg("lon");
            latS.trim();
            lonS.trim();
            if (latS.length() > 0 && lonS.length() > 0) {
                float lat = latS.toFloat();
                float lon = lonS.toFloat();
                if (lat >= -90.0f && lat <= 90.0f && lon >= -180.0f && lon <= 180.0f &&
                    (lat != 0.0f || lon != 0.0f)) {
                    gSnapCfg.pinSet = true;
                    gSnapCfg.pinLat = lat;
                    gSnapCfg.pinLon = lon;
                }
            }
        }
        gSettingsDirty = true;
        gServer.send(200, "application/json", "{\"ok\":true}");
    });

    gServer.onNotFound([]() {
        gServer.send(404, "text/plain", "Not found");
    });

    gServer.begin();
    gServerStarted = true;
}

}  // namespace

bool netHasWifi() {
    return loadSsid().length() > 0;
}

void netLoad(Sky* sky, HomeConfig* cfg) {
    Preferences prefs;
    prefs.begin(kNs, true);
    sky->known = prefs.getBool("known", false);
    sky->code = prefs.getInt("code", 0);
    sky->tempF = prefs.getInt("tempF", 0);
    sky->windKmh = prefs.getInt("wind", 0);
    sky->cloudPct = prefs.getInt("cloud", 0);
    sky->rainProb = prefs.getInt("rainProb", 0);
    sky->sunriseMin = prefs.getInt("sunrise", -1);
    sky->sunsetMin = prefs.getInt("sunset", -1);
    sky->hasLat = prefs.isKey("lat");
    sky->lat = sky->hasLat ? prefs.getFloat("lat", 0.0f) : 0.0f;
    sky->lon = sky->hasLat ? prefs.getFloat("lon", 0.0f) : 0.0f;

    copyStr(cfg->name, sizeof(cfg->name), prefs.getString("petName", "Pixel"));
    cfg->workStart = prefs.getUChar("workS", 9);
    cfg->workEnd = prefs.getUChar("workE", 17);
    cfg->pinSet = prefs.getBool("pinSet", false);
    cfg->pinLat = prefs.getFloat("pinLat", 0.0f);
    cfg->pinLon = prefs.getFloat("pinLon", 0.0f);
    if (cfg->pinSet) {
        sky->hasLat = true;
        sky->lat = cfg->pinLat;
        sky->lon = cfg->pinLon;
    }
    cfg->quakeOn = prefs.getBool("quakeOn", true);
    copyStr(cfg->treatUid, sizeof(cfg->treatUid), prefs.getString("treatUid", ""));
    copyStr(cfg->toyUid, sizeof(cfg->toyUid), prefs.getString("toyUid", ""));
    copyStr(cfg->phoneIp, sizeof(cfg->phoneIp), prefs.getString("phoneIp", ""));
    copyStr(cfg->lastQuakeId, sizeof(cfg->lastQuakeId), prefs.getString("quakeId", ""));
    cfg->lastQuakeMag = prefs.getFloat("quakeMag", 0.0f);
    copyStr(cfg->lastQuakePlace, sizeof(cfg->lastQuakePlace), prefs.getString("quakePl", ""));
    prefs.end();
}

void netSaveRfid(const HomeConfig& cfg) {
    Preferences prefs;
    prefs.begin(kNs, false);
    prefs.putString("treatUid", cfg.treatUid);
    prefs.putString("toyUid", cfg.toyUid);
    prefs.end();
}

bool skyRaining(const Sky& sky) {
    if (!sky.known) return false;
    return (sky.code >= 51 && sky.code <= 67) || (sky.code >= 80 && sky.code <= 82) || sky.code >= 95;
}

bool skySnowing(const Sky& sky) {
    if (!sky.known) return false;
    return (sky.code >= 71 && sky.code <= 77) || (sky.code >= 85 && sky.code <= 86);
}

bool skyThunder(const Sky& sky) {
    return sky.known && sky.code >= 95;
}

void netPortal() {
    drawPortal("Open the page that appears");
    Serial.println("[wifi] setup portal");

    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(kApName);
    IPAddress ip = WiFi.softAPIP();

    int count = WiFi.scanNetworks();
    String options;
    for (int i = 0; i < count && i < 16; ++i) {
        String name = WiFi.SSID(i);
        if (name.isEmpty()) continue;
        String safe = htmlEscape(name);
        options += "<option value=\"" + safe + "\">" + safe + "</option>";
    }
    if (options.isEmpty()) {
        options = "<option value=\"\">No networks found</option>";
    }
    WiFi.scanDelete();

    DNSServer dns;
    dns.start(53, "*", ip);
    WebServer server(80);

    server.on("/save", HTTP_POST, [&server]() {
        String ssid = server.arg("custom");
        ssid.trim();
        if (ssid.isEmpty()) ssid = server.arg("ssid");
        ssid.trim();
        String pass = server.arg("pass");
        if (ssid.isEmpty()) {
            server.send(400, "text/html", "<p>Pick or type a network name.</p><a href=/>Back</a>");
            return;
        }
        Preferences prefs;
        prefs.begin(kNs, false);
        prefs.putString("ssid", ssid);
        prefs.putString("pass", pass);
        prefs.remove("lat");
        prefs.remove("lon");

        String petName = server.arg("petName");
        petName.trim();
        if (petName.isEmpty()) petName = "Pixel";
        prefs.putString("petName", petName.substring(0, 20));

        int ws = server.arg("workS").toInt();
        int we = server.arg("workE").toInt();
        if (ws < 0 || ws > 23) ws = 9;
        if (we < 0 || we > 23) we = 17;
        prefs.putUChar("workS", static_cast<uint8_t>(ws));
        prefs.putUChar("workE", static_cast<uint8_t>(we));

        String latS = server.arg("lat");
        String lonS = server.arg("lon");
        latS.trim();
        lonS.trim();
        if (latS.length() > 0 && lonS.length() > 0) {
            float lat = latS.toFloat();
            float lon = lonS.toFloat();
            if (lat >= -90.0f && lat <= 90.0f && lon >= -180.0f && lon <= 180.0f &&
                (lat != 0.0f || lon != 0.0f)) {
                prefs.putBool("pinSet", true);
                prefs.putFloat("pinLat", lat);
                prefs.putFloat("pinLon", lon);
                Serial.printf("[wifi] saved home pin %.3f,%.3f\n", lat, lon);
            }
        } else {
            prefs.putBool("pinSet", false);
        }

        String zone = server.arg("zone");
        zone.trim();
        String tzArg = server.arg("tz");
        tzArg.trim();
        if (zoneOk(zone)) {
            prefs.putString("zone", zone);
            Serial.printf("[wifi] zone %s\n", zone.c_str());
        }
        if (tzArg.length()) {
            prefs.putInt("tz", tzArg.toInt());
            prefs.putBool("tzPhone", true);
        }
        prefs.end();
        Serial.printf("[wifi] saved ssid=%s name=%s work=%d-%d\n", ssid.c_str(), petName.c_str(), ws, we);
        server.send(200, "text/html",
                    "<meta name=viewport content=\"width=device-width,initial-scale=1\">"
                    "<body style=\"font-family:sans-serif;background:#1c140f;color:#f6efe6;padding:24px\">"
                    "<h1>Saved</h1><p>Pixel is restarting. Once on home Wi-Fi, open "
                    "<b>http://pixel.local</b> on your phone.</p></body>");
        delay(400);
        ESP.restart();
    });

    auto sendForm = [&server, &options]() {
        String page;
        page.reserve(2400 + options.length());
        page += "<!DOCTYPE html><html><head><meta name=viewport content=\"width=device-width,initial-scale=1\">"
                "<title>Pixel Setup</title><style>"
                "body{font-family:sans-serif;background:#1c140f;color:#f6efe6;margin:0;padding:22px}"
                "h1{font-size:1.5rem;margin-top:0}p{line-height:1.4;color:#cbbba8}"
                "label{display:block;margin:14px 0 5px;font-size:.92rem}"
                "select,input,button{width:100%;font-size:1rem;padding:11px;border-radius:11px;border:0;box-sizing:border-box}"
                ".row{display:grid;grid-template-columns:1fr 1fr;gap:8px}"
                "button{background:#e7a15a;color:#1c140f;font-weight:700;margin-top:18px}"
                "button.sub{background:#3a2c22;color:#f6efe6;margin-top:8px;font-weight:600}"
                "</style></head><body>"
                "<h1>Pixel's Home</h1>"
                "<p>Choose your home Wi-Fi, cat's name, weekday work hours, and optional home pin. "
                "Hold the dial button for 4 seconds anytime to reopen setup.</p>"
                "<form method=POST action=/save>"
                "<label>Network</label><select name=ssid>";
        page += options;
        page += "</select><label>Or type the network name</label>"
                "<input name=custom placeholder=\"Network name\" autocapitalize=none autocorrect=off>"
                "<label>Password</label>"
                "<input name=pass type=password autocomplete=current-password>"
                "<label>Cat's name</label>"
                "<input name=petName value=\"Pixel\" maxlength=20>"
                "<div class=row><div><label>Work start (0-23)</label><input name=workS type=number min=0 max=23 value=9></div>"
                "<div><label>Work end (0-23)</label><input name=workE type=number min=0 max=23 value=17></div></div>"
                "<label>Home pin (optional — falls back to IP lookup)</label>"
                "<div class=row><input id=lat name=lat placeholder=\"Latitude\">"
                "<input id=lon name=lon placeholder=\"Longitude\"></div>"
                "<button type=button class=sub onclick=\"geo()\">Use phone location</button>"
                "<input type=hidden name=tz id=tz><input type=hidden name=zone id=zone>"
                "<button type=submit>Save</button></form>"
                "<script>document.getElementById('tz').value=String(-new Date().getTimezoneOffset()*60);"
                "try{document.getElementById('zone').value=Intl.DateTimeFormat().resolvedOptions().timeZone||'';}catch(e){}"
                "function geo(){if(!navigator.geolocation)return;navigator.geolocation.getCurrentPosition(p=>{"
                "document.getElementById('lat').value=p.coords.latitude.toFixed(4);"
                "document.getElementById('lon').value=p.coords.longitude.toFixed(4);});}</script>"
                "</body></html>";
        server.send(200, "text/html", page);
    };

    server.on("/", HTTP_GET, sendForm);
    server.onNotFound([&server, &sendForm]() {
        if (server.method() == HTTP_GET) sendForm();
        else server.send(404, "text/plain", "");
    });
    server.begin();

    while (true) {
        dns.processNextRequest();
        server.handleClient();
        delay(2);
    }
}

void netBegin(const Sky& sky, const HomeConfig& cfg) {
    gSnapSky = sky;
    gSnapCfg = cfg;

    String ssid = loadSsid();
    String pass = loadPass();
    if (ssid.isEmpty()) return;

    Preferences prefs;
    prefs.begin(kNs, true);
    String zone = prefs.getString("zone", "");
    int tz = prefs.getInt("tz", 0);
    bool tzPhone = prefs.getBool("tzPhone", false);
    bool ntpOk = prefs.getBool("ntpOk", false);
    prefs.end();

    portENTER_CRITICAL(&gMux);
    copyStr(gWork.ssid, sizeof(gWork.ssid), ssid);
    copyStr(gWork.pass, sizeof(gWork.pass), pass);
    copyStr(gWork.zone, sizeof(gWork.zone), zone);
    gWork.namedZone = zoneOk(zone);
    gWork.tzPhone = tzPhone;
    gWork.tzOffset = tz;
    gWork.ntpOk = ntpOk;
    gWork.pinSet = cfg.pinSet;
    gWork.pinLat = cfg.pinLat;
    gWork.pinLon = cfg.pinLon;
    gWork.hasPlace = sky.hasLat;
    gWork.lat = sky.lat;
    gWork.lon = sky.lon;
    gWork.quakeOn = cfg.quakeOn;
    std::strncpy(gWork.lastQuakeId, cfg.lastQuakeId, sizeof(gWork.lastQuakeId) - 1);
    std::strncpy(gWork.phoneIp, cfg.phoneIp, sizeof(gWork.phoneIp) - 1);
    gWork.forceRefresh = true;
    portEXIT_CRITICAL(&gMux);

    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.setSleep(false);
    WiFi.setHostname("pixel");
    WiFi.begin(ssid.c_str(), pass.c_str());

    if (!gWorkerStarted) {
        gWorkerStarted = true;
        xTaskCreatePinnedToCore(netWorkerTask, "netWorker", 8192, nullptr, 1, nullptr, 0);
    }
}

NetEvents netPoll(Sky* sky, HomeConfig* cfg, const PhoneSnapshot& snap) {
    NetEvents ev = {};
    gSnap = snap;
    gSnapSky = *sky;
    if (!gSettingsDirty) gSnapCfg = *cfg;

    if (WiFi.status() == WL_CONNECTED) {
        if (!gMdnsStarted) {
            if (MDNS.begin("pixel")) {
                MDNS.addService("http", "tcp", 80);
                gMdnsStarted = true;
                Serial.printf("[wifi] ready http://pixel.local (%s)\n", WiFi.localIP().toString().c_str());
            }
        }
        if (!gServerStarted) {
            setupHttpServer();
        }
        gServer.handleClient();
    } else {
        gMdnsStarted = false;
    }

    // Drain any command from the phone page.
    if (gPendingCmd != kNetNone) {
        ev.cmd = gPendingCmd;
        gPendingCmd = kNetNone;
    }

    if (gPhoneSeenNow) {
        gPhoneSeenNow = false;
        ev.presenceUpdated = true;
        ev.phoneHome = true;
    }

    // Persist newly seen phone IP.
    if (gPhoneIpDirty) {
        gPhoneIpDirty = false;
        std::strncpy(cfg->phoneIp, gLatestPhoneIp, sizeof(cfg->phoneIp) - 1);
        Preferences prefs;
        prefs.begin(kNs, false);
        prefs.putString("phoneIp", cfg->phoneIp);
        prefs.end();
        portENTER_CRITICAL(&gMux);
        std::strncpy(gWork.phoneIp, cfg->phoneIp, sizeof(gWork.phoneIp) - 1);
        portEXIT_CRITICAL(&gMux);
        ev.presenceUpdated = true;
        ev.phoneHome = true;
    }

    // Persist phone-page settings changes and push to worker.
    if (gSettingsDirty) {
        gSettingsDirty = false;
        *cfg = gSnapCfg;
        Preferences prefs;
        prefs.begin(kNs, false);
        prefs.putString("petName", cfg->name);
        prefs.putUChar("workS", cfg->workStart);
        prefs.putUChar("workE", cfg->workEnd);
        prefs.putBool("pinSet", cfg->pinSet);
        prefs.putFloat("pinLat", cfg->pinLat);
        prefs.putFloat("pinLon", cfg->pinLon);
        prefs.putBool("quakeOn", cfg->quakeOn);
        prefs.end();

        if (cfg->pinSet) {
            sky->hasLat = true;
            sky->lat = cfg->pinLat;
            sky->lon = cfg->pinLon;
        }
        portENTER_CRITICAL(&gMux);
        gWork.pinSet = cfg->pinSet;
        gWork.pinLat = cfg->pinLat;
        gWork.pinLon = cfg->pinLon;
        gWork.quakeOn = cfg->quakeOn;
        gWork.forceRefresh = true;
        portEXIT_CRITICAL(&gMux);
        ev.configChanged = true;
        Serial.printf("[cfg] name=%s work=%u-%u pin=%d (%.3f,%.3f) quake=%d\n",
                      cfg->name, cfg->workStart, cfg->workEnd, cfg->pinSet ? 1 : 0,
                      cfg->pinLat, cfg->pinLon, cfg->quakeOn ? 1 : 0);
    }

    // Drain Core 0 worker results on Core 1 so NVS + RTC stay single-threaded.
    WorkerInbox inbox = {};
    portENTER_CRITICAL(&gMux);
    inbox = gInbox;
    gInbox = {};
    portEXIT_CRITICAL(&gMux);

    if (inbox.hasPlace || inbox.updateTz || inbox.hasSky || inbox.hasQuake || inbox.hasNtp) {
        Preferences prefs;
        prefs.begin(kNs, false);

        if (inbox.hasPlace) {
            prefs.putFloat("lat", inbox.lat);
            prefs.putFloat("lon", inbox.lon);
            if (!cfg->pinSet) {
                sky->hasLat = true;
                sky->lat = inbox.lat;
                sky->lon = inbox.lon;
            }
        }
        if (inbox.updateTz) {
            prefs.putInt("tz", inbox.tzOffset);
        }
        if (inbox.hasSky) {
            *sky = inbox.sky;
            prefs.putBool("known", true);
            prefs.putInt("tempF", sky->tempF);
            prefs.putInt("code", sky->code);
            prefs.putInt("wind", sky->windKmh);
            prefs.putInt("cloud", sky->cloudPct);
            prefs.putInt("rainProb", sky->rainProb);
            if (sky->sunriseMin >= 0) prefs.putInt("sunrise", sky->sunriseMin);
            if (sky->sunsetMin >= 0) prefs.putInt("sunset", sky->sunsetMin);
            ev.weatherUpdated = true;
        }
        if (inbox.hasNtp) {
            time_t localEpoch = inbox.ntpUtc + inbox.ntpTz;
            struct tm local;
            gmtime_r(&localEpoch, &local);
            if (M5Dial.Rtc.setDateTime(&local)) {
                prefs.putBool("ntpOk", true);
                ev.clockSynced = true;
            }
        }
        if (inbox.hasQuake) {
            std::strncpy(cfg->lastQuakeId, inbox.quakeId, sizeof(cfg->lastQuakeId) - 1);
            cfg->lastQuakeMag = inbox.quakeMag;
            std::strncpy(cfg->lastQuakePlace, inbox.quakePlace, sizeof(cfg->lastQuakePlace) - 1);
            prefs.putString("quakeId", cfg->lastQuakeId);
            prefs.putFloat("quakeMag", cfg->lastQuakeMag);
            prefs.putString("quakePl", cfg->lastQuakePlace);
            ev.quakeHit = true;
        }
        prefs.end();
    }

    if (inbox.hasProbe) {
        bool recentHttp = (gLastPhoneHttpMs != 0 && (millis() - gLastPhoneHttpMs) < kPhoneFreshMs);
        if (inbox.probeSeen || recentHttp) {
            gMissedProbes = 0;
            ev.presenceUpdated = true;
            ev.phoneHome = true;
        } else {
            if (gMissedProbes < 10) ++gMissedProbes;
            if (gMissedProbes >= 2) {
                ev.presenceUpdated = true;
                ev.phoneHome = false;
            }
        }
    }

    return ev;
}
