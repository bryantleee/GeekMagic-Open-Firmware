// SPDX-License-Identifier: GPL-3.0-or-later
#include "cube/App.h"
#include "cube/Hardware.h"
#include "display/DisplayManager.h"
#include <LittleFS.h>
#include <ESP8266mDNS.h>
#include <Crypto.h>
#include "DeviceIdentity.h"
#include <ctime>

namespace cube {
Settings settings{};
bool pairing = false;
bool rescue = false;
bool mounted = false;
bool restarting = false;
static Settings candidate{};
static bool trial = false, pending = false, rolledBack = false;
static bool online = false, expired = false, blocked = false;
static bool confirmed = false, setupOnRestart = false;
static bool advertising = false;
static uint32_t opened = 0, stationSince = 0, bootFailures = 0;
static uint32_t activeRecord = 0;
constexpr uint32_t MAGIC = 0x474d0202;
// Words 0..31 are reserved for eboot. No flash wear from boot counting.
constexpr uint32_t RTC_WORD = 64;

static bool mark(BootRecord record) {
    return ESP.rtcUserMemoryWrite(RTC_WORD, reinterpret_cast<uint32_t*>(&record), sizeof(record));
}

static bool localTimeServer(const char *addr) {
    IPAddress ip;
    return ip.fromString(addr) && ip.toString() == addr && localIp(ip[0], ip[1]);
}

// Two independently erased records in the gap after LittleFS and the
// EEPROM sector. A power loss during a save leaves the active sector intact.
struct alignas(4) Stored {
    uint8_t salt[16], nonce[12], tag[16];
    uint8_t ciphertext[sizeof(Settings)];
};
static_assert(sizeof(Stored) <= 4096 && sizeof(Stored) % 4 == 0, "flash record");

static bool load(uint32_t address, Settings &out) {
    Stored data{};
    if (!ESP.flashRead(address, reinterpret_cast<uint32_t*>(&data), sizeof(data))) return false;
    uint8_t key[32];
    memcpy_P(key, identity::SETTINGS_KEY, sizeof(key));
    if (!experimental::crypto::ChaCha20Poly1305::decrypt(
            data.ciphertext, sizeof(data.ciphertext), key, data.salt, sizeof(data.salt),
            data.nonce, data.tag)) return false;
    memcpy(&out, data.ciphertext, sizeof(out));
    return out.magic == MAGIC && out.generation && out.ssid[0] && !out.ssid[32] &&
           !out.password[63] && strlen(out.password) >= 8 && !out.ntp[15] &&
           (!out.ntp[0] || localTimeServer(out.ntp)) &&
           out.offsetMinutes >= -720 && out.offsetMinutes <= 840;
}

static void restore() {
    Settings copy{};
    for (auto address : {RECORD_A, RECORD_B}) {
        if (load(address, copy) && copy.generation > settings.generation) {
            activeRecord = address;
            settings = copy;
        }
    }
}

static bool save(Settings record) {
    if (!flashOK() || settings.generation == UINT32_MAX) return false;
    const uint32_t address = activeRecord == RECORD_A ? RECORD_B : RECORD_A;
    record.magic = MAGIC;
    record.generation = settings.generation + 1;
    Stored data{};
    ESP.random(data.salt, sizeof(data.salt));
    memcpy(data.ciphertext, &record, sizeof(record));
    uint8_t key[32];
    memcpy_P(key, identity::SETTINGS_KEY, sizeof(key));
    experimental::crypto::ChaCha20Poly1305::encrypt(
        data.ciphertext, sizeof(data.ciphertext), key, data.salt, sizeof(data.salt),
        data.nonce, data.tag);
    Settings verified{};
    if (!ESP.flashEraseSector(address / 4096) ||
        !ESP.flashWrite(address, reinterpret_cast<uint32_t*>(&data), sizeof(data)) ||
        !load(address, verified) || memcmp(&record, &verified, sizeof(record))) return false;
    settings = verified;
    activeRecord = address;
    return true;
}

bool requestSetup() {
    setupOnRestart = true;
    return true;
}

bool setupExpired() {
    return (pairing || rescue) && elapsed(millis(), opened, SETUP_MS);
}

void health(JsonDocument &out) {
    out["version"] = VERSION;
    out["release"] = CUBE_RELEASE;
    out["uptime_s"] = uint32_t(micros64() / 1000000ULL);
    out["reset_reason"] = ESP.getResetReason();
    out["free_heap"] = ESP.getFreeHeap();
    out["largest_free_block"] = ESP.getMaxFreeBlockSize();
    out["flash_bytes"] = ESP.getFlashChipRealSize();
    out["ota_bytes"] = ESP.getFreeSketchSpace();
    out["rescue"] = rescue;
    out["boot_failures"] = bootFailures;
    out["boot_confirmed"] = confirmed;
    out["wifi_rollback"] = rolledBack;
    out["storage"] = mounted;
}

int configure(JsonDocument &doc) {
    if (!pairing || rescue || pending) return 403;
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
        if (!addr || strlen(addr) != doc["ntp"].as<JsonString>().size() ||
            !localTimeServer(addr)) return 400;
        strlcpy(next.ntp, addr, sizeof(next.ntp));
    }
    if (!doc["offset"].isNull() && !doc["offset"].is<int>()) return 400;
    int offset = doc["offset"] | 0;
    if (offset < -720 || offset > 840) return 400;
    next.offsetMinutes = offset;
    candidate = next;
    pending = true;  // Flush the HTTPS acknowledgment before switching radios.
    return 202;
}

static void closeAP() {
    stopServer();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    pairing = false;
}

static void join(const Settings &target) {
    online = false;
    stopServer();
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    WiFi.setAutoReconnect(true);
    WiFi.begin(target.ssid, target.password);
    stationSince = millis();
    banner(rolledBack ? "Restoring Wi-Fi" : "Joining Wi-Fi", VERSION);
}

static void openAP() {
    pairing = !rescue;
    opened = millis();
    bool ok = WiFi.mode(WIFI_AP);
    const String name = String(rescue ? "Cube-Rescue-" : "Cube-") + String(ESP.getChipId(), HEX);
    char password[33]{};
    if (rescue) {
        static_assert(sizeof(identity::RECOVERY) == sizeof(password), "recovery password");
        memcpy_P(password, identity::RECOVERY, sizeof(password));
    } else {
        char temporary[17];
        randomPassword(temporary);
        strlcpy(password, temporary, sizeof(password));
    }
    if (!ok || !WiFi.softAP(name.c_str(), password, 1, false, 1) || !startServer()) {
        closeAP();
        expired = true;
        if (!rescue) banner("Setup failed", "Restart cube");
        return;
    }
    if (!rescue) banner(name, password, "192.168.4.1   5 min");
}

static void boot() {
    WiFi.persistent(false);
    if (!flashOK()) {
        blocked = true;
        WiFi.mode(WIFI_OFF);
        Serial.println(F("Flash size, mode or layout mismatch. Application writes disabled."));
        return;
    }
    BootRecord record{};
    if (!ESP.rtcUserMemoryRead(RTC_WORD, reinterpret_cast<uint32_t*>(&record), sizeof(record)))
        record = checkpoint(MAX_FAILURES);
    const BootPath path = enterBoot(record);
    bootFailures = path == BootPath::Rescue ? MAX_FAILURES : record.attempts - 1;
    if (path == BootPath::Rescue || !mark(record)) {
        rescue = true;
        openAP();
        return;
    }
    DisplayManager::begin();
    LittleFS.setConfig(LittleFSConfig(false));
    mounted = LittleFS.begin();
    restore();
    if (path == BootPath::Setup || !activeRecord) openAP();
    else {
        join(settings);
        // Allow an existing media selection to work even during a router outage.
        armStartup(bootFailures ? 0 : 15000);
    }
}

static void rollback() {
    trial = false;
    candidate = Settings{};
    rolledBack = true;
    if (activeRecord) join(settings);
    else {
        WiFi.disconnect(true);
        openAP();
    }
}

static void network() {
    if (expired) return;
    if (pairing || rescue) {
        if (setupExpired()) {
            closeAP();
            if (!rescue && activeRecord) join(settings);
            else {
                expired = true;
                if (!rescue) banner("Setup closed", "Restart cube");
            }
        }
        return;
    }
    const bool connected = WiFi.status() == WL_CONNECTED && WiFi.localIP().isSet();
    const uint32_t duration = millis() - stationSince;
    if (trial) {
        const Trial action = trialAction(connected && WiFi.SSID() == candidate.ssid,
                                         activeRecord != 0, duration);
        if (action == Trial::Wait) return;
        if (action != Trial::Commit || !startServer() || !save(candidate)) {
            stopServer();
            rollback();
            return;
        }
        trial = false;
        candidate = Settings{};
    } else if (!connected) {
        if (online) {
            online = false;
            if (advertising) MDNS.close();
            advertising = false;
            stationSince = millis();
            stopServer();
        } else if (duration >= TRIAL_MS) {
            WiFi.reconnect();
            stationSince = millis();
        }
        return;
    } else if (online) {
        return;
    } else if (!startServer()) {
        // A failed listener must not count as a successful boot.
        delay(2000);
        ESP.restart();
        return;
    }
    online = true;
    char hostname[sizeof(identity::LOCAL_NAME)];
    memcpy_P(hostname, identity::LOCAL_NAME, sizeof(hostname));
    advertising = MDNS.begin(hostname);
    if (settings.ntp[0]) configTime(0, 0, settings.ntp);
    static bool first = true;
    if (first && !currentGif.length()) {
        banner("Cube ready", WiFi.localIP().toString(), VERSION);
        if (!bootFailures) {
            armStartup(6000);
            restoreApplet();
        }
    }
    first = false;
}

static void poll() {
    if (blocked) { delay(100); return; }
    static constexpr char trigger[] = "PAIR-CUBE\n";
    static size_t pos = 0;
    if (!rescue && Serial.available()) {
        pos = Serial.read() == trigger[pos] ? pos+1 : 0;
        if (pos == sizeof(trigger)-1) {
            pos = 0;
            restarting = requestSetup();
        }
    }
    network();
    if (online && advertising) MDNS.update();
    if (!expired && (online || pairing || rescue) && !restarting) serve();
    if (restarting) {
        mark(checkpoint(0, setupOnRestart));
        delay(300);
        ESP.restart();
        return;
    }
    if (pending) {
        pending = false;
        delay(250);
        closeAP();
        trial = true;
        join(candidate);
    }
    if (!rescue) {
        refreshDisplay();
        if (online && !trial && !pending && !pairing && !expired && !currentGif.length()) tickApplet();
        if (!confirmed && !expired && !trial && millis() >= CONFIRM_MS)
            confirmed = mark(checkpoint());
    }
    delay(1);
}
} // namespace cube

void setup() {
    Serial.begin(115200);
    cube::boot();
}
void loop() { cube::poll(); }
