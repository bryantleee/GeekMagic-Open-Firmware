// SPDX-License-Identifier: GPL-3.0-or-later
#include "cube/App.h"
#include "display/DisplayManager.h"
#include <EEPROM.h>
#include <LittleFS.h>
#include <Crypto.h>
#include "DeviceIdentity.h"
#include <ctime>

namespace cube {
Settings settings{};
bool pairing = false;
bool mounted = false;
bool restarting = false;
static bool online = false;
static bool expired = false;
static uint32_t opened = 0;
static uint32_t stationSince = 0;
constexpr uint32_t MAGIC = 0x474d0201;

// Protect an isolated settings export. Full flash contains this device's key.
struct Stored {
    uint8_t salt[16], nonce[12], tag[16];
    uint8_t ciphertext[sizeof(Settings)];
};

static bool restore() {
    Stored data;
    EEPROM.get(0, data);
    uint8_t key[32];
    memcpy_P(key, identity::SETTINGS_KEY, sizeof(key));
    if (!experimental::crypto::ChaCha20Poly1305::decrypt(
            data.ciphertext, sizeof(data.ciphertext), key, data.salt, sizeof(data.salt),
            data.nonce, data.tag)) return false;
    memcpy(&settings, data.ciphertext, sizeof(settings));
    return settings.magic == MAGIC;
}

static bool save(Settings record) {
    record.magic = MAGIC;
    Stored data{};
    ESP.random(data.salt, sizeof(data.salt));
    memcpy(data.ciphertext, &record, sizeof(record));
    uint8_t key[32];
    memcpy_P(key, identity::SETTINGS_KEY, sizeof(key));
    experimental::crypto::ChaCha20Poly1305::encrypt(
        data.ciphertext, sizeof(data.ciphertext), key, data.salt, sizeof(data.salt),
        data.nonce, data.tag);
    EEPROM.put(0, data);
    if (!EEPROM.commit()) return false;
    settings = record;
    return true;
}

bool requestSetup() {
    Settings next = settings;
    next.setupRequested = true;
    return save(next);
}

bool setupExpired() {
    return pairing && elapsed(millis(), opened, SETUP_MS);
}

static bool localTimeServer(const char *addr) {
    IPAddress ip;
    return ip.fromString(addr) && ip.toString() == addr && localIp(ip[0], ip[1]);
}

int configure(JsonDocument &doc) {
    if (!pairing) return 403;
    const char *ssid = doc["ssid"];
    const char *pass = doc["password"];
    if (!ssid || !pass || !*ssid || strlen(ssid) > 32 || strlen(pass) < 8 ||
        strlen(pass) > 63 || doc["ssid"].as<JsonString>().size() != strlen(ssid) ||
        doc["password"].as<JsonString>().size() != strlen(pass)) return 400;
    Settings next{};
    strlcpy(next.ssid, ssid, sizeof(next.ssid));
    strlcpy(next.password, pass, sizeof(next.password));
    if (!doc["ntp"].isNull()) {
        const char *addr = doc["ntp"];
        if (!addr || !localTimeServer(addr)) return 400;
        strlcpy(next.ntp, addr, sizeof(next.ntp));
    }
    if (!doc["offset"].isNull() && !doc["offset"].is<int>()) return 400;
    int offset = doc["offset"] | 0;
    if (offset < -720 || offset > 840) return 400;
    next.offsetMinutes = offset;
    // A new credential stays provisional until the first successful association.
    if (!save(next)) return 500;
    restarting = true;
    return 200;
}

static void openSetup() {
    pairing = true;
    opened = millis();
    WiFi.mode(WIFI_AP);
    const String name = "Cube-" + String(ESP.getChipId(), HEX);
    static constexpr char SYMBOLS[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    char password[17]{};
    for (size_t i = 0; i < 16; ++i) password[i] = SYMBOLS[ESP.random() & 31];
    if (!WiFi.softAP(name.c_str(), password, 1, false, 1)) {
        WiFi.mode(WIFI_OFF);
        expired = true;
        banner("Setup failed", "Restart cube");
        return;
    }
    banner(name, password, "192.168.4.1   5 min");
    startServer();
}

static void boot() {
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    DisplayManager::begin();
    // Never auto-format a factory or damaged filesystem. Only the owner can opt in.
    LittleFS.setConfig(LittleFSConfig(false));
    mounted = LittleFS.begin();
    EEPROM.begin(sizeof(Stored));
    if (!restore() ||
        settings.ssid[32] || settings.password[63] || settings.ntp[15] ||
        (settings.ntp[0] && !localTimeServer(settings.ntp))) {
        settings = Settings{};
    }
    if (settings.setupRequested || !settings.ssid[0]) {
        if (settings.setupRequested) {
            Settings next = settings;
            next.setupRequested = false;
            if (!save(next)) {
                expired = true;
                banner("Storage error", "Use serial");
                return;
            }
        }
        openSetup();
        return;
    }
    banner("Joining Wi-Fi", VERSION);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(settings.ssid, settings.password);
    stationSince = millis();
}

static void network() {
    if (expired) return;
    if (pairing) {
        if (setupExpired()) {
            stopServer();
            WiFi.softAPdisconnect(true);
            WiFi.mode(WIFI_OFF);
            expired = true;
            banner("Setup closed", "Restart cube");
        }
        return;
    }
    if (WiFi.status() == WL_CONNECTED) {
        if (online) return;
        if (!settings.paired) {
            Settings next = settings;
            next.paired = true;
            if (!save(next)) {
                WiFi.mode(WIFI_OFF);
                expired = true;
                banner("Storage error", "Use serial");
                return;
            }
        }
        online = true;
        startServer();
        if (settings.ntp[0]) configTime(0, 0, settings.ntp);
        // Preserve any active scene when reconnecting.
        static bool first = true;
        if (first) banner("Cube ready", WiFi.localIP().toString(), VERSION);
        first = false;
    } else {
        if (online) {
            online = false;
            stationSince = millis();
            stopServer();
        }
        if (!elapsed(millis(), stationSince, 30000)) return;
        if (!settings.paired) {
            WiFi.disconnect(true);
            openSetup();
        } else {
            // Normal outages never start setup. Keep rendering the current scene.
            WiFi.reconnect();
            stationSince = millis();
        }
    }
}

static void poll() {
    // UART access requires physical possession. Do not expose this via the API.
    static constexpr char trigger[] = "PAIR-CUBE\n";
    static size_t pos = 0;
    if (Serial.available()) {
        pos = Serial.read() == trigger[pos] ? pos+1 : 0;
        if (pos == sizeof(trigger)-1) {
            pos = 0;
            restarting = requestSetup();
        }
    }
    network();
    if (!expired && (online || pairing) && !restarting) serve();
    if (restarting) {
        delay(300);
        ESP.restart();
        return;
    }
    refreshDisplay();
    delay(1);
}
} // namespace cube

void setup() {
    Serial.begin(115200);
    cube::boot();
}
void loop() { cube::poll(); }
