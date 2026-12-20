// SPDX-License-Identifier: GPL-3.0-or-later
// Host-only compatibility test. Use synthetic keys and data.
#include "cube/Installer.h"
#include <algorithm>
#include <cstdio>

int main() {
    cube::InstallStream stream{};
    uint8_t key[16], buffer[1024], tag[16];
    if (!fread(key, sizeof(key), 1, stdin) ||
        !fread(stream.header, sizeof(stream.header), 1, stdin)) return 1;
    size_t remaining = stream.begin(key);
    if (!remaining || remaining > cube::MAX_PACKAGE) return 1;
    while (remaining) {
        const size_t n = std::min(remaining, sizeof(buffer));
        if (!fread(buffer, n, 1, stdin) || !fread(tag, sizeof(tag), 1, stdin) ||
            !stream.authenticate(buffer, n, tag)) return 1;
        if (!fwrite(buffer, n, 1, stdout)) return 1;
        remaining -= n;
    }
    return 0;
}
