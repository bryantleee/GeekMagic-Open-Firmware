// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "cube/Policy.h"

namespace cube {
// The TCP stack may hold buffers briefly after a client closes. Do not
// block the API or spin on a file that cannot be decoded.
class PlaybackRetry {
    uint32_t since = 0;
    uint8_t attempts = 0;
public:
    void reset() { attempts = 0; }
    bool ready(uint32_t now) const {
        return !attempts || elapsed(now, since, attempts == 1 ? 350 : 1200);
    }
    bool defer(uint32_t now) {
        if (attempts >= 2) return false;
        ++attempts;
        since = now;
        return true;
    }
};

// Only a validated media basename is persistent. Store it outside the media
// directory so it cannot appear in inventory or be replaced via a GIF upload.
class Startup {
    static constexpr const char *path = "/startup";
    static constexpr const char *temp = "/startup.new";
    uint32_t since = 0, delayMs = 0;
public:
    char name[29]{};
    void cancel() { delayMs = 0; }
    void arm(uint32_t now, uint32_t delay) { since = now; delayMs = delay; }
    bool due(uint32_t now) {
        if (!delayMs || !elapsed(now, since, delayMs)) return false;
        cancel();
        return name[0] != 0;
    }
    template<class FS> void read(FS &fs) {
        name[0] = 0;
        auto file = fs.open(path, "r");
        if (!file) return;
        size_t n = file.size();
        if (n == 0 || n >= sizeof(name)) return;
        name[n] = 0;
        if (file.readBytes(name,n) != n || strlen(name) != n || !validGifName(name)) name[0] = 0;
    }
    template<class FS> bool save(FS &fs, const char *value) {
        cancel();
        if (!value || (*value && !validGifName(value))) return false;
        if (!strcmp(value,name)) return true;
        if (!*value) {
            if (fs.exists(path) && !fs.remove(path)) return false;
        } else {
            auto file = fs.open(temp, "w");
            if (!file) return false;
            const size_t n = strlen(value);
            bool ok = file.write(reinterpret_cast<const uint8_t*>(value), n) == n;
            file.close();
            if (!ok || !fs.rename(temp, path)) {
                fs.remove(temp);
                return false;
            }
        }
        memcpy(name, value, strlen(value)+1);
        return true;
    }
};
} // namespace cube
