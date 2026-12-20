// SPDX-License-Identifier: GPL-3.0-or-later
#include "cube/App.h"
#include "cube/Startup.h"
#include "display/DisplayManager.h"
#include "config/ConfigManager.h"
#include <LittleFS.h>
#include <ctime>

namespace cube {
String currentGif;
static const char *mode = "ready";
static int brightness = 100;
static int rotation = LCD_ROTATION;
static time_t lastMinute = -1;
static bool resume = false;
static Startup startup;
static PlaybackRetry retry;
static bool remember = false;

void armStartup(uint32_t wait) {
    if (!mounted) return;
    startup.read(LittleFS);
    startup.arm(millis(), wait);
}

void cancelStartup() {
    startup.cancel();
    if (mounted) startup.save(LittleFS, "");
}

void forgetDeletedMedia(const char *name) {
    if (!strcmp(name, startup.name)) cancelStartup();
}

static void line(const char *value, int size, int y, uint16_t ink, uint16_t background) {
    auto *gfx = DisplayManager::getGfx();
    gfx->setTextWrap(false);
    gfx->setCursor((240 - int(strlen(value))*size*6)/2, y);
    gfx->setTextSize(size);
    gfx->setTextColor(ink, background);
    gfx->print(value);
}

void clear() {
    DisplayManager::stopGif();
    retry.reset();
    remember = false;
    currentGif = "";
    resume = false;
    mode = "blank";
}

void banner(const String &title, const String &middle, const String &detail) {
    clear();
    mode = "ready";
    line(title.c_str(), 2, 59, 0x07ff, LCD_BLACK);
    line(middle.c_str(), 2, 111, LCD_WHITE, LCD_BLACK);
    line(detail.c_str(), 2, 163, 0xbdf7, LCD_BLACK);
}

// BearSSL and the GIF decoder both need substantial contiguous memory. Keep
// the last rendered frame on the panel, release the decoder, then reopen it
// after the TLS client (including its connection buffers) has been destroyed.
void suspendPlayback() {
    if (!currentGif.length()) return;
    DisplayManager::releaseDecoder();
    resume = true;
}

void refreshDisplay() {
    if (startup.due(millis()) && !currentGif.length() && !pairing && !rescue &&
        LittleFS.exists(String("/cube/") + startup.name)) {
        currentGif = startup.name;
        resume = true;
    }
    if (resume) {
        if (!retry.ready(millis())) return;
        resume = false;
        if (!DisplayManager::playGifFullScreen(String("/cube/") + currentGif)) {
            DisplayManager::releaseDecoder();
            if (retry.defer(millis())) {
                resume = true;
                mode = "gif_retry";
                return;
            }
            clear();
            mode = "gif_error";
            return;
        }
        mode = "gif";
        retry.reset();
        if (remember) {
            startup.save(LittleFS, currentGif.c_str());
            remember = false;
        }
    }
    DisplayManager::update();
    if (currentGif.length() && !DisplayManager::isPlaying()) clear();
    if (strcmp(mode, "clock") != 0) return;
    const time_t now = time(nullptr);
    const time_t minute = now > 1600000000 ? now/60 : 0;
    if (lastMinute == minute) return;
    lastMinute = minute;
    char stamp[6] = "--:--";
    if (minute) {
        time_t local = now + settings.offsetMinutes * 60;
        tm tmLocal{};
        gmtime_r(&local, &tmLocal);
        strftime(stamp, sizeof(stamp), "%H:%M", &tmLocal);
    }
    line(stamp, 6, 96, LCD_WHITE, LCD_BLACK);
}

void state(JsonDocument &out) {
    out["version"] = VERSION;
    out["mode"] = mode;
    out["brightness"] = brightness;
    out["rotation"] = rotation;
    out["playing"] = currentGif;
    out["startup"] = startup.name;
    out["storage"] = mounted;
    out["clock_synced"] = time(nullptr) > 1600000000;
    out["free_heap"] = ESP.getFreeHeap();
}

static bool drawRow(JsonObjectConst row, int bg, bool paint) {
    if (row.isNull() || !row["text"].is<const char*>()) return false;
    if (!row["size"].isNull() && !row["size"].is<int>()) return false;
    if (!row["y"].isNull() && !row["y"].is<int>()) return false;
    if (!row["color"].isNull() && !row["color"].is<const char*>()) return false;
    const char *value = row["text"];
    const int size = row["size"] | 2;
    if (size < 1 || size > 6) return false;
    const int y = row["y"] | (120 - size*4);
    const int ink = color(row["color"] | "#ffffff");
    if (ink < 0 || !fits(value, size, y) || strlen(value) != row["text"].as<JsonString>().size()) return false;
    if (paint) line(value, size, y, ink, bg);
    return true;
}

int render(Op op, JsonDocument &doc) {
    if (op == Op::Brightness) {
        if (!doc["percent"].is<int>()) return 400;
        const int level = doc["percent"];
        if (level < 0 || level > 100) return 400;
        brightness = level;
        analogWriteRange(255);
        const int duty = 255 * level / 100;
        analogWrite(LCD_BACKLIGHT_GPIO, LCD_BACKLIGHT_ACTIVE_LOW ? 255 - duty : duty);
    } else if (op == Op::Rotation) {
        if (!doc["rotation"].is<int>()) return 400;
        const int value = doc["rotation"];
        if (value < 0 || value > 7) return 400;
        cancelStartup();
        clear();
        rotation = value;
        DisplayManager::getGfx()->setRotation(rotation);
    } else if (op == Op::Clock) {
        if (!settings.ntp[0]) return 409;
        cancelStartup();
        clear();
        mode = "clock";
        lastMinute = -1;
        refreshDisplay();
    } else if (op == Op::Stop) {
        cancelStartup();
        clear();
    } else if (op == Op::Play) {
        const char *name = doc["name"];
        if (!validGifName(name) || strlen(name) != doc["name"].as<JsonString>().size()) return 400;
        if (!mounted) return 409;
        String path = String("/cube/") + name;
        if (!LittleFS.exists(path)) return 404;
        if (!doc["resume"].isNull() && !doc["resume"].is<bool>()) return 400;
        remember = doc["resume"] | false;
        retry.reset();
        startup.cancel();
        if (!remember) cancelStartup();
        currentGif = name;
        resume = true;
        return 202;
    } else if (op == Op::Text || op == Op::Screen) {
        if (!doc["background"].isNull() && !doc["background"].is<const char*>()) return 400;
        const int bg = color(doc["background"] | "#000000");
        if (bg < 0) return 400;
        JsonArrayConst lines = doc["lines"].as<JsonArrayConst>();
        if (op == Op::Screen && (lines.size() < 1 || lines.size() > 6)) return 400;
        // Validate the whole scene before interrupting the existing one.
        for (bool paint : {false, true}) {
            if (paint) {
                cancelStartup();
                clear();
                if (bg) DisplayManager::getGfx()->fillScreen(bg);
            }
            if (op == Op::Text) {
                if (!drawRow(doc.as<JsonObjectConst>(), bg, paint)) return 400;
            } else {
                for (auto item : lines) if (!drawRow(item.as<JsonObjectConst>(), bg, paint)) return 400;
            }
        }
        mode = op == Op::Text ? "text" : "screen";
    } else return 400;
    return 200;
}
} // namespace cube
