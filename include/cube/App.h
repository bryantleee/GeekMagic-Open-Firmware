// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESP8266WiFi.h>
#include "cube/Policy.h"

namespace cube {
constexpr char VERSION[] = "2.0.0-local.1";
struct Settings {
    uint32_t magic;
    char ssid[33];
    char password[64];
    char ntp[16];
    int16_t offsetMinutes;
    bool paired;
    bool setupRequested;
};
extern Settings settings;
extern bool pairing;
extern bool mounted;
extern bool restarting;
extern String currentGif;

void banner(const String &title, const String &line, const String &detail = "");
void refreshDisplay();
void suspendPlayback();
void clear();
int render(Op op, JsonDocument &doc);
void state(JsonDocument &out);
void startServer();
void stopServer();
void serve();
int configure(JsonDocument &doc);
bool requestSetup();
bool setupExpired();
} // namespace cube
