// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Arduino.h>
#include <Updater.h>
#include <BearSSLHelpers.h>
#include "cube/Hardware.h"
#include "DeviceIdentity.h"

namespace cube {
// Core reads the staged application back from flash before verifying the
// signature. Include the exact wire prefix in that hash, outside the sketch.
class ReleaseHash final : public BearSSL::HashSHA256 {
    uint8_t prefix[PREFIX_BYTES];
public:
    explicit ReleaseHash(const uint8_t *header) { memcpy(prefix, header, sizeof(prefix)); }
    void begin() override {
        BearSSL::HashSHA256::begin();
        add(prefix, sizeof(prefix));
    }
};

// Reader returns an exact block or false. An incomplete stream never reaches
// the bootloader. Only the installed application may use the normal OTA path.
template<typename Reader>
int installPackage(size_t total, uint8_t (&buffer)[1024], Reader readBlock, bool installer) {
    if (!flashOK()) return 409;
    if (total <= PREFIX_BYTES + TRAILER_BYTES + 4096 || total > MAX_PACKAGE ||
        total - PREFIX_BYTES > ESP.getFreeSketchSpace()) return 413;
    size_t n = sizeof(buffer);
    if (!readBlock(buffer, n)) return 408;
    if (!allowRelease(buffer, total, installer) || !imageHeader(buffer + PREFIX_BYTES)) return 422;

    BearSSL::PublicKey signer(identity::SIGNER, sizeof(identity::SIGNER));
    if (!signer.isRSA()) return 500;
    ReleaseHash hash(buffer);
    BearSSL::SigningVerifier verifier(&signer);
    Update.installSignature(&hash, &verifier);
    bool ok = Update.begin(total - PREFIX_BYTES, U_FLASH);
    if (ok) {
        ok = Update.write(buffer + PREFIX_BYTES, n - PREFIX_BYTES) == n - PREFIX_BYTES;
        for (size_t left = total - n; ok && left;) {
            n = std::min(sizeof(buffer), left);
            ok = readBlock(buffer, n) && Update.write(buffer, n) == n;
            left -= n;
            yield();
        }
        // end(false) also releases the updater on a short or rejected stream.
        ok = Update.end(false) && ok;
    }
    Update.installSignature(nullptr, nullptr);
    return ok ? 200 : 422;
}
} // namespace cube
