// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace cube {
constexpr uint32_t SETUP_MS = 300000;
constexpr size_t MAX_JSON = 768;
constexpr size_t MAX_GIF = 512 * 1024;
constexpr size_t MAX_GIFS = 20;
enum class Role { None, Display, Admin };
enum class Op {
    None, State, Text, Screen, Brightness, Play, Stop, List, Rotation, Clock,
    Upload, Delete, Network, Update, Reboot, Setup, Initialize, Health, Applet
};
struct Route {
    const char *method;
    const char *path;
    Op op;
    Role minimum;
    bool pairing;
};
constexpr Route routes[] = {
    {"GET", "/api/v1/health", Op::Health, Role::Admin, false},
    {"POST", "/api/v1/applet", Op::Applet, Role::Admin, false},
    {"GET", "/api/v1/display/state", Op::State, Role::Display, false},
    {"POST", "/api/v1/display/text", Op::Text, Role::Display, false},
    {"POST", "/api/v1/display/screen", Op::Screen, Role::Display, false},
    {"POST", "/api/v1/display/brightness", Op::Brightness, Role::Display, false},
    {"POST", "/api/v1/display/rotation", Op::Rotation, Role::Display, false},
    {"POST", "/api/v1/display/clock", Op::Clock, Role::Display, false},
    {"GET", "/api/v1/gif", Op::List, Role::Display, false},
    {"POST", "/api/v1/gif/play", Op::Play, Role::Display, false},
    {"POST", "/api/v1/gif/stop", Op::Stop, Role::Display, false},
    {"PUT", "/api/v1/gif", Op::Upload, Role::Admin, false},
    {"DELETE", "/api/v1/gif", Op::Delete, Role::Admin, false},
    {"POST", "/api/v1/wifi/connect", Op::Network, Role::Admin, true},
    {"POST", "/api/v1/ota/fw", Op::Update, Role::Admin, true},
    {"POST", "/api/v1/reboot", Op::Reboot, Role::Admin, false},
    {"POST", "/api/v1/setup", Op::Setup, Role::Admin, false},
    {"POST", "/api/v1/storage/initialize", Op::Initialize, Role::Admin, false},
};

inline Op authorize(const char *method, const char *path, Role role, bool pairing, bool rescue = false) {
    for (const auto &r : routes) {
        if (rescue) {
            if (role == Role::Admin && (r.op == Op::Update || r.op == Op::Health) &&
                !strcmp(method, r.method) && !strcmp(path, r.path)) return r.op;
            continue;
        }
        if (!strcmp(method, r.method) && !strcmp(path, r.path) && (!pairing || r.pairing)
            && (pairing || r.op != Op::Network)
            && (role == Role::Admin || role == r.minimum)) return r.op;
    }
    return Op::None;
}

inline bool elapsed(uint32_t now, uint32_t since, uint32_t ms) {
    return uint32_t(now - since) >= ms;
}

inline bool validGifName(const char *s) {
    if (!s) return false;
    const size_t n = strlen(s);
    if (n < 5 || n > 28 || strcmp(s+n-4, ".gif")) return false;
    for (size_t i = 0; i < n-4; ++i) {
        char c = s[i];
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
            !(c >= '0' && c <= '9') && c != '-' && c != '_') return false;
    }
    return true;
}

inline bool gifHeader(const uint8_t *p, size_t n) {
    if (n < 13 || (memcmp(p, "GIF87a", 6) && memcmp(p, "GIF89a", 6))) return false;
    return p[6] && p[6] <= 240 && !p[7] && p[8] && p[8] <= 240 && !p[9];
}

inline bool localIp(uint8_t a, uint8_t b) {
    return a == 10 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168);
}

inline bool fits(const char *text, int size, int y) {
    if (!text || !*text || size < 1 || size > 6 || y < 0 || y > 240 - size*8) return false;
    if (strlen(text) > size_t(240 / (6 * size))) return false;
    for (; *text; ++text) if (*text < 32 || *text > 126) return false;
    return true;
}

inline int color(const char *s) {
    if (!s || *s != '#' || strlen(s) != 7) return -1;
    unsigned value = 0;
    while (*++s) {
        char c = *s;
        if (c >= '0' && c <= '9') value = value*16 + c-'0';
        else if (c >= 'a' && c <= 'f') value = value*16 + c-'a'+10;
        else if (c >= 'A' && c <= 'F') value = value*16 + c-'A'+10;
        else return -1;
    }
    return ((value >> 8) & 0xf800) | ((value >> 5) & 0x07e0) | ((value >> 3) & 0x1f);
}
} // namespace cube
