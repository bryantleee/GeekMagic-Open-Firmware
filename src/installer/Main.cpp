// SPDX-License-Identifier: GPL-3.0-or-later
#include <ESP8266WiFi.h>
#include "cube/Installer.h"
#include "cube/Policy.h"
#include "cube/Update.h"
#include "display/DisplayManager.h"

namespace {
using namespace cube;
WiFiServer listener(8080);
uint8_t buffer[1024], key[16];
uint32_t opened;
bool active = false;

void row(int y, const char *text) {
    auto *gfx = DisplayManager::getGfx();
    gfx->setTextWrap(false);
    gfx->setTextSize(2);
    gfx->setCursor(6, y);
    gfx->print(text);
}

void finish(const char *message) {
    active = false;
    listener.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    memset(key, 0, sizeof(key));
    memset(buffer, 0, sizeof(buffer));
    DisplayManager::getGfx()->fillScreen(LCD_BLACK);
    row(90, message);
    row(125, "Restart to retry");
}

bool receive(WiFiClient &client, uint8_t *out, size_t n) {
    uint32_t last = millis();
    while (n) {
        if (elapsed(millis(), opened, SETUP_MS)) return false;
        const int count = client.read(out, n);
        if (count > 0) {
            out += count;
            n -= count;
            last = millis();
        } else {
            if (!client.connected() || elapsed(millis(), last, 5000)) return false;
            delay(1);
        }
    }
    return true;
}

bool transfer(WiFiClient &client) {
    InstallStream stream{};
    if (!receive(client, stream.header, sizeof(stream.header))) return false;
    const size_t total = stream.begin(key);
    return installPackage(total, buffer, [&](uint8_t *out, size_t n) {
        uint8_t tag[16];
        return receive(client, out, n) && receive(client, tag, sizeof(tag)) &&
               stream.authenticate(out, n, tag);
    }, true) == 200;
}
} // namespace

void setup() {
    Serial.begin(115200);
    WiFi.persistent(false);
    if (!cube::flashOK()) {
        WiFi.mode(WIFI_OFF);
        Serial.println(F("Incompatible flash. Installer disabled."));
        return;
    }
    DisplayManager::begin();
    if (!WiFi.mode(WIFI_AP)) { finish("Radio failed"); return; }
    char password[17];
    cube::randomPassword(password);
    const String name = "Cube-Install-" + String(ESP.getChipId(), HEX);
    if (!WiFi.softAP(name.c_str(), password, 1, false, 1)) { finish("AP failed"); return; }
    ESP.random(key, sizeof(key));
    listener.begin();
    if (!listener.status()) { finish("Server failed"); return; }
    active = true;
    opened = millis();
    row(9, name.c_str());
    row(40, "Wi-Fi password");
    row(64, password);
    row(101, "Install key");
    char line[17];
    for (int part = 0; part < 2; ++part) {
        for (int i = 0; i < 8; ++i) snprintf(line + 2*i, 3, "%02X", key[8*part+i]);
        row(126 + 24*part, line);
    }
    row(201, "Expires in 5 min");
}

void loop() {
    if (!active) { delay(100); return; }
    if (cube::elapsed(millis(), opened, cube::SETUP_MS)) { finish("Install expired"); return; }
    if (!listener.hasClient()) { delay(1); return; }
    WiFiClient client = listener.accept();
    const bool ok = client && transfer(client);
    client.print(ok ? "OK\n" : "ERROR\n");
    client.stop(500);
    if (!ok) { finish("Install failed"); return; }
    active = false;
    delay(400);
    ESP.restart();
}
