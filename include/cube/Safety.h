// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

// One source of truth for the signed release and running version.
// Increase on every release, including a repair based on earlier sources.
#define CUBE_RELEASE 5
#define CUBE_STR_(x) #x
#define CUBE_STR(x) CUBE_STR_(x)

namespace cube {
constexpr char VERSION[] = "2.0.0-local." CUBE_STR(CUBE_RELEASE);
constexpr uint32_t FLASH_BYTES = 4194304;
constexpr uint32_t RECORD_A = 0x3fb000;
constexpr uint32_t RECORD_B = RECORD_A - 4096;

inline bool compatible(uint32_t physical, uint32_t configured, bool dio,
                       uint32_t hz, uint32_t fs, uint32_t end, uint32_t eeprom) {
    return physical == FLASH_BYTES && configured == FLASH_BYTES && dio &&
           hz == 40000000 && fs == 0x200000 && end == RECORD_B && eeprom == RECORD_A;
}

constexpr uint32_t MAX_FAILURES = 3;
constexpr uint32_t CONFIRM_MS = 60000;
constexpr uint32_t TRIAL_MS = 30000;
constexpr uint32_t BOOT_MAGIC = 0xc0be0202;
struct BootRecord {
    uint32_t magic, attempts, inverse, setup;
    bool valid() const {
        return magic == BOOT_MAGIC && attempts <= MAX_FAILURES && inverse == ~attempts &&
               (!setup || (setup == BOOT_MAGIC && !attempts));
    }
};
inline BootRecord checkpoint(uint32_t n = 0, bool setup = false) {
    return {BOOT_MAGIC, n, ~n, setup ? BOOT_MAGIC : 0};
}

enum class BootPath { Normal, Setup, Rescue };
inline BootPath enterBoot(BootRecord &record) {
    if (!record.valid()) record = checkpoint();
    if (record.attempts == MAX_FAILURES) return BootPath::Rescue;
    const bool setup = record.setup;
    record = checkpoint(record.attempts + 1);
    return setup ? BootPath::Setup : BootPath::Normal;
}

enum class Trial { Wait, Commit, Restore, Pair };
inline Trial trialAction(bool ready, bool saved, uint32_t duration) {
    if (ready) return Trial::Commit;
    if (duration < TRIAL_MS) return Trial::Wait;
    return saved ? Trial::Restore : Trial::Pair;
}

constexpr size_t PREFIX_BYTES = 16;
constexpr size_t TRAILER_BYTES = 260;
constexpr size_t MAX_PACKAGE = 1048576;
inline uint32_t readLE(const uint8_t *p) {
    return p[0] | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
inline bool allowRelease(const uint8_t *header, size_t total, bool installer) {
    if (total <= PREFIX_BYTES + 4096 + TRAILER_BYTES || total > MAX_PACKAGE ||
        memcmp(header, "CUBE4M02", 8) != 0 ||
        readLE(header+12) != total - PREFIX_BYTES - TRAILER_BYTES) return false;
    const uint32_t release = readLE(header + 8);
    return release > CUBE_RELEASE || (installer && release == CUBE_RELEASE);
}
inline bool imageHeader(const uint8_t *p) {
    return p[0] == 0xe9 && p[1] && p[1] <= 16 && p[2] == 2 && p[3] == 0x40;
}
} // namespace cube
