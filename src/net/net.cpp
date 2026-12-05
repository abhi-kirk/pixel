#include "net.h"

#include <M5Dial.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <time.h>

namespace {

constexpr char kApName[] = "Pixel-Setup";
constexpr char kNs[] = "loopnet";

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

bool readNumber(const String& body, const char* key, float* out, int from = 0) {
    int at = body.indexOf(key, from);
    if (at < 0) return false;
    at = body.indexOf(':', at);
    if (at < 0) return false;
    ++at;
    while (at < body.length() && (body[at] == ' ' || body[at] == '\n' || body[at] == '\r' || body[at] == '\t')) {
        ++at;
    }
    // Skip unit labels such as "°F". The numeric reading follows a later copy of the key.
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

bool connectSta(const String& ssid, const String& pass, uint32_t timeoutMs) {
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(true);
    WiFi.begin(ssid.c_str(), pass.c_str());
    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
        delay(150);
    }
    return WiFi.status() == WL_CONNECTED;
}

void radioOff() {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
}

bool setRtcFromNtp(int tzOffsetSec, bool alreadySynced) {
    // The RTC is copied into the system clock at boot, so a year check alone
    // accepts local time before SNTP replies. Wait until the clock jumps.
    time_t before = 0;
    time(&before);
    configTime(0, 0, "pool.ntp.org", "time.nist.gov");
    uint32_t start = millis();
    time_t now = before;
    bool fresh = false;
    while (millis() - start < 8000) {
        time(&now);
        long long jump = static_cast<long long>(now) - static_cast<long long>(before);
        if (jump < 0) jump = -jump;
        if (now > 1700000000 && jump > 30) {
            fresh = true;
            break;
        }
        delay(50);
    }
    if (!fresh && alreadySynced && before > 1700000000) {
        time(&now);
        long long jump = static_cast<long long>(now) - static_cast<long long>(before);
        if (jump < 0) jump = -jump;
        fresh = jump <= 30;
    }
    if (!fresh) {
        Serial.println("[wifi] ntp failed");
        return false;
    }
    now += tzOffsetSec;
    struct tm local;
    gmtime_r(&now, &local);
    if (!M5Dial.Rtc.setDateTime(&local)) {
        Serial.println("[wifi] rtc write failed");
        return false;
    }
    Serial.printf("[wifi] clock %04d-%02d-%02d %02d:%02d:%02d tz=%d\n",
                  local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
                  local.tm_hour, local.tm_min, local.tm_sec, tzOffsetSec);
    return true;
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

}  // namespace

bool netHasWifi() {
    return loadSsid().length() > 0;
}

void netLoad(Sky* sky) {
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
        Serial.printf("[wifi] saved ssid=%s\n", ssid.c_str());
        server.send(200, "text/html",
                    "<meta name=viewport content=\"width=device-width,initial-scale=1\">"
                    "<body style=\"font-family:sans-serif;padding:24px\">"
                    "<h1>Saved</h1><p>Pixel is restarting. You can leave this page.</p></body>");
        delay(400);
        ESP.restart();
    });

    auto sendForm = [&server, &options]() {
        String page;
        page.reserve(1400 + options.length());
        page += "<!DOCTYPE html><html><head><meta name=viewport content=\"width=device-width,initial-scale=1\">"
                "<title>Pixel</title><style>"
                "body{font-family:sans-serif;background:#1c140f;color:#f6efe6;margin:0;padding:24px}"
                "h1{font-size:1.5rem}p{line-height:1.4}"
                "label{display:block;margin:18px 0 6px}"
                "select,input,button{width:100%;font-size:1.05rem;padding:12px;border-radius:12px;border:0;box-sizing:border-box}"
                "button{background:#e7a15a;margin-top:20px}"
                "</style></head><body>"
                "<h1>Pixel's Wi-Fi</h1>"
                "<p>Choose the network this dial should use at home. "
                "To change it later, hold the button on the dial for 4 seconds.</p>"
                "<form method=POST action=/save>"
                "<label>Network</label><select name=ssid>";
        page += options;
        page += "</select><label>Or type the name</label>"
                "<input name=custom placeholder=\"Network name\" autocapitalize=none autocorrect=off>"
                "<label>Password</label>"
                "<input name=pass type=password autocomplete=current-password>"
                "<input type=hidden name=tz id=tz><input type=hidden name=zone id=zone>"
                "<button type=submit>Save</button></form>"
                "<script>document.getElementById('tz').value=String(-new Date().getTimezoneOffset()*60);"
                "try{document.getElementById('zone').value=Intl.DateTimeFormat().resolvedOptions().timeZone||'';}catch(e){}</script>"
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

bool netFetch(Sky* sky, bool* clockSynced) {
    String ssid = loadSsid();
    String pass = loadPass();
    if (ssid.isEmpty()) return false;
    if (!connectSta(ssid, pass, 12000)) {
        Serial.println("[wifi] connect failed");
        radioOff();
        return false;
    }
    Serial.printf("[wifi] connected %s\n", WiFi.localIP().toString().c_str());

    Preferences prefs;
    prefs.begin(kNs, false);
    float lat = prefs.getFloat("lat", 0);
    float lon = prefs.getFloat("lon", 0);
    bool havePlace = prefs.isKey("lat") && prefs.isKey("lon");
    bool haveTz = prefs.isKey("tz");
    bool tzPhone = prefs.getBool("tzPhone", false);
    String zone = prefs.getString("zone", "");
    bool namedZone = zoneOk(zone);

    if (!havePlace || !haveTz) {
        HTTPClient http;
        http.setTimeout(8000);
        http.setUserAgent("PixelDial/1.0");
        if (http.begin("http://ip-api.com/json/?fields=status,lat,lon,offset")) {
            int code = http.GET();
            String body = http.getString();
            http.end();
            float foundLat = 0;
            float foundLon = 0;
            float foundOffset = 0;
            if (code == 200 && body.indexOf("success") >= 0 &&
                readNumber(body, "\"lat\"", &foundLat) &&
                readNumber(body, "\"lon\"", &foundLon) &&
                readNumber(body, "\"offset\"", &foundOffset) &&
                foundLat >= -90 && foundLat <= 90 && foundLon >= -180 && foundLon <= 180) {
                lat = foundLat;
                lon = foundLon;
                prefs.putFloat("lat", lat);
                prefs.putFloat("lon", lon);
                havePlace = true;
                if (!tzPhone && !namedZone) {
                    prefs.putInt("tz", static_cast<int>(foundOffset));
                    haveTz = true;
                }
                Serial.printf("[wifi] place %.3f,%.3f tz=%d\n", lat, lon, static_cast<int>(foundOffset));
            } else {
                Serial.printf("[wifi] place lookup failed %d\n", code);
            }
        }
    }

    bool updated = false;
    if (havePlace) {
        sky->hasLat = true;
        sky->lat = lat;
        String url = "https://api.open-meteo.com/v1/forecast?latitude=" + String(lat, 4) +
                     "&longitude=" + String(lon, 4) +
                     "&current=temperature_2m,weather_code,wind_speed_10m,cloud_cover"
                     "&daily=sunrise,sunset,precipitation_probability_max&forecast_days=1"
                     "&temperature_unit=fahrenheit&wind_speed_unit=kmh&timezone=" +
                     (namedZone ? urlEncode(zone) : String("auto"));
        WiFiClientSecure client;
        client.setInsecure();
        HTTPClient http;
        http.setTimeout(8000);
        http.setUserAgent("PixelDial/1.0");
        if (http.begin(client, url)) {
            int code = http.GET();
            String body = http.getString();
            http.end();
            float temp = 0;
            float wcode = 0;
            float wind = 0;
            float cloud = 0;
            float rainProb = 0;
            int sunriseMin = -1;
            int sunsetMin = -1;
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
                sky->known = true;
                sky->tempF = static_cast<int>(temp + (temp >= 0 ? 0.5f : -0.5f));
                sky->code = static_cast<int>(wcode);
                sky->windKmh = static_cast<int>(wind + 0.5f);
                sky->cloudPct = static_cast<int>(cloud + 0.5f);
                sky->rainProb = static_cast<int>(rainProb + 0.5f);
                if (sunriseMin >= 0) sky->sunriseMin = sunriseMin;
                if (sunsetMin >= 0) sky->sunsetMin = sunsetMin;
                prefs.putBool("known", true);
                prefs.putInt("tempF", sky->tempF);
                prefs.putInt("code", sky->code);
                prefs.putInt("wind", sky->windKmh);
                prefs.putInt("cloud", sky->cloudPct);
                prefs.putInt("rainProb", sky->rainProb);
                if (sky->sunriseMin >= 0) prefs.putInt("sunrise", sky->sunriseMin);
                if (sky->sunsetMin >= 0) prefs.putInt("sunset", sky->sunsetMin);
                float offset = 0;
                if ((namedZone || !tzPhone) && readNumber(body, "\"utc_offset_seconds\"", &offset)) {
                    prefs.putInt("tz", static_cast<int>(offset));
                    haveTz = true;
                }
                updated = true;
                Serial.printf("[wifi] sky %dF code=%d cloud=%d%% rain=%d%% wind=%d sun=%02d:%02d-%02d:%02d\n",
                              sky->tempF, sky->code, sky->cloudPct, sky->rainProb, sky->windKmh,
                              sky->sunriseMin >= 0 ? sky->sunriseMin / 60 : -1,
                              sky->sunriseMin >= 0 ? sky->sunriseMin % 60 : 0,
                              sky->sunsetMin >= 0 ? sky->sunsetMin / 60 : -1,
                              sky->sunsetMin >= 0 ? sky->sunsetMin % 60 : 0);
            } else {
                Serial.printf("[wifi] weather failed %d\n", code);
            }
        }
    }
    int tzOffset = prefs.getInt("tz", 0);
    bool alreadySynced = prefs.getBool("ntpOk", false);
    prefs.end();

    bool synced = false;
    if (haveTz) synced = setRtcFromNtp(tzOffset, alreadySynced);
    if (synced) {
        Preferences mark;
        mark.begin(kNs, false);
        mark.putBool("ntpOk", true);
        mark.end();
    }
    if (clockSynced) *clockSynced = synced;
    radioOff();
    return updated;
}
