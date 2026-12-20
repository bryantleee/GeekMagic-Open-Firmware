// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Arduino.h>
#include <flash_hal.h>
#include "cube/Safety.h"

namespace cube {
inline bool flashOK() {
    return compatible(ESP.getFlashChipRealSize(), ESP.getFlashChipSize(),
                      ESP.getFlashChipMode() == FM_DIO, ESP.getFlashChipSpeed(),
                      FS_PHYS_ADDR, FS_end - 0x40200000, EEPROM_start - 0x40200000);
}

// Call only after enabling the radio.
inline void randomPassword(char (&password)[17]) {
    static constexpr char symbols[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    for (size_t i = 0; i < 16; ++i) password[i] = symbols[ESP.random() & 31];
    password[16] = 0;
}
} // namespace cube
