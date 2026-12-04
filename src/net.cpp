#include "net.h"

#include <M5Dial.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>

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
                "<button type=submit>Save</button></form></body></html>";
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

bool netFetch(Sky* sky) {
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

    if (!havePlace) {
        HTTPClient http;
        http.setTimeout(8000);
        http.setUserAgent("PixelDial/1.0");
        if (http.begin("http://ip-api.com/json/?fields=status,lat,lon")) {
            int code = http.GET();
            String body = http.getString();
            http.end();
            float foundLat = 0;
            float foundLon = 0;
            if (code == 200 && body.indexOf("success") >= 0 &&
                readNumber(body, "\"lat\"", &foundLat) &&
                readNumber(body, "\"lon\"", &foundLon) &&
                foundLat >= -90 && foundLat <= 90 && foundLon >= -180 && foundLon <= 180) {
                lat = foundLat;
                lon = foundLon;
                prefs.putFloat("lat", lat);
                prefs.putFloat("lon", lon);
                havePlace = true;
                Serial.printf("[wifi] place %.3f,%.3f\n", lat, lon);
            } else {
                Serial.printf("[wifi] place lookup failed %d\n", code);
            }
        }
    }

    bool updated = false;
    if (havePlace) {
        String url = "https://api.open-meteo.com/v1/forecast?latitude=" + String(lat, 4) +
                     "&longitude=" + String(lon, 4) +
                     "&current=temperature_2m,weather_code,wind_speed_10m"
                     "&temperature_unit=fahrenheit&wind_speed_unit=kmh";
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
            int currentAt = body.indexOf("\"current\":");
            if (currentAt < 0) currentAt = 0;
            if (code == 200 &&
                readNumber(body, "\"temperature_2m\"", &temp, currentAt) &&
                readNumber(body, "\"weather_code\"", &wcode, currentAt)) {
                readNumber(body, "\"wind_speed_10m\"", &wind, currentAt);
                sky->known = true;
                sky->tempF = static_cast<int>(temp + (temp >= 0 ? 0.5f : -0.5f));
                sky->code = static_cast<int>(wcode);
                sky->windKmh = static_cast<int>(wind + 0.5f);
                prefs.putBool("known", true);
                prefs.putInt("tempF", sky->tempF);
                prefs.putInt("code", sky->code);
                prefs.putInt("wind", sky->windKmh);
                updated = true;
                Serial.printf("[wifi] sky %dF code=%d wind=%d\n", sky->tempF, sky->code, sky->windKmh);
            } else {
                Serial.printf("[wifi] weather failed %d\n", code);
            }
        }
    }
    prefs.end();
    radioOff();
    return updated;
}
