// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <bearssl/bearssl.h>
#include "cube/Safety.h"

namespace cube {
// The installer knows only the owner's public OTA key. A second, one-time
// key is shown locally. Authenticate each record before exposing it to OTA.
// Wire header = magic[8], total bytes LE32, random transfer ID[8].
// IV = transfer ID || record number LE32. AAD = complete wire header.
struct InstallStream {
    uint8_t header[20]{};
    uint32_t index = 0;
    br_aes_ct_ctr_keys aes;
    br_gcm_context gcm;

    size_t begin(const uint8_t key[16]) {
        if (memcmp(header, "CUBEGCM2", 8)) return 0;
        br_aes_ct_ctr_init(&aes, key, 16);
        br_gcm_init(&gcm, &aes.vtable, br_ghash_ctmul32);
        return readLE(header + 8);
    }

    bool authenticate(uint8_t *data, size_t size, const uint8_t tag[16]) {
        uint8_t iv[12];
        memcpy(iv, header + 12, 8);
        for (unsigned i = 0; i < 4; ++i) iv[8+i] = uint8_t(index >> (8*i));
        ++index;
        br_gcm_reset(&gcm, iv, sizeof(iv));
        br_gcm_aad_inject(&gcm, header, sizeof(header));
        br_gcm_flip(&gcm);
        br_gcm_run(&gcm, 0, data, size);
        return br_gcm_check_tag(&gcm, tag) == 1;
    }
};
} // namespace cube
