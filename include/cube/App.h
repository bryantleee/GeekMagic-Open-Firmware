// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESP8266WiFi.h>
#include "cube/Policy.h"
#include "cube/Safety.h"

namespace cube {
struct Settings {
    uint32_t magic;
    uint32_t generation;
    char ssid[33];
    char password[64];
    char ntp[16];
    int16_t offsetMinutes;
};
extern Settings settings;
extern bool pairing;
extern bool rescue;
extern bool mounted;
extern bool restarting;
extern String currentGif;

void banner(const String &title, const String &line, const String &detail = "");
void refreshDisplay();
void armStartup(uint32_t wait);
void restoreApplet();
void tickApplet(bool online);
void appletState(JsonDocument &out);
int configureApplet(JsonDocument &doc);
bool disableApplet();
void cancelStartup();
void forgetDeletedMedia(const char *name);
void suspendPlayback();
void clear();
int render(Op op, JsonDocument &doc);
void state(JsonDocument &out);
bool startServer();
void health(JsonDocument &out);
void stopServer();
void serve();
int configure(JsonDocument &doc);
bool requestSetup();
bool setupExpired();
} // namespace cube
