// SPDX-License-Identifier: GPL-3.0-or-later
#include "cube/App.h"
#include "cube/Http.h"
#include "DeviceIdentity.h"
#include <LittleFS.h>
#include <WiFiClientSecure.h>
#include <WiFiServerSecure.h>
#include <Updater.h>
#include <memory>

namespace cube {
using Client = BearSSL::WiFiClientSecure;
static BearSSL::WiFiServerSecure server(443);
static bool listening = false;
static uint8_t buffer[1024];
static uint32_t started;

void startServer() {
    using namespace identity;
    static BearSSL::X509List chain(TLS_CERT, sizeof(TLS_CERT));
    static BearSSL::PrivateKey key(TLS_KEY, sizeof(TLS_KEY));
    if (!key.isEC() || chain.getCount() != 1 || !server.setSSLVersion(BR_TLS12, BR_TLS12)) {
        banner("TLS setup error", "Use serial");
        return;
    }
    server.setECCert(&chain, BR_KEYTYPE_EC, &key);
    server.setBufferSizes(4096, 1024);
    server.begin();
    listening = true;
}

void stopServer() {
    listening = false;
    server.stop();
}

static Role identify(const char *token) {
    if (strlen(token) != 64) return Role::None;
    uint8_t digest[32];
    br_sha256_context hash;
    br_sha256_init(&hash);
    br_sha256_update(&hash, token, 64);
    br_sha256_out(&hash, digest);
    uint8_t admin = 0, display = 0;
    for (size_t i = 0; i < sizeof(digest); i++) {
        admin |= digest[i] ^ pgm_read_byte(identity::ADMIN_HASH+i);
        display |= digest[i] ^ pgm_read_byte(identity::DISPLAY_HASH+i);
    }
    if (admin == 0) return Role::Admin;
    if (display == 0) return Role::Display;
    return Role::None;
}

static bool readExact(Client &client, uint8_t *out, size_t size, uint32_t limit) {
    uint32_t last = millis();
    while (size) {
        if (elapsed(millis(), started, limit) || setupExpired()) return false;
        int count = client.read(out, size);
        if (count > 0) {
            out += count;
            size -= count;
            last = millis();
        } else {
            if (!client.connected() || elapsed(millis(), last, 3500)) return false;
            delay(1);
        }
    }
    return true;
}

static bool readHeaders(Client &client, Request &req) {
    char line[257];
    for (unsigned i = 0; i < 25; i++) {
        size_t n = 0;
        uint8_t c;
        while (true) {
            if (!readExact(client, &c, 1, 6000)) return false;
            if (c == '\r') {
                if (!readExact(client, &c, 1, 6000) || c != '\n') return false;
                break;
            }
            if (c < 32 || c > 126 || n >= sizeof(line)-1) return false;
            line[n++] = c;
        }
        line[n] = 0;
        if (!n) return i != 0;
        if (!(i ? req.header(line) : req.firstLine(line))) return false;
    }
    return false;
}

static int inventory(JsonDocument *out) {
    Dir dir = LittleFS.openDir("/cube");
    int count = 0;
    JsonArray files;
    if (out) files = (*out)["files"].to<JsonArray>();
    while (dir.next()) {
        String name = dir.fileName();
        if (!dir.isFile() || !validGifName(name.c_str())) continue;
        if (out) {
            auto entry = files.add<JsonObject>();
            entry["name"] = name;
            entry["size"] = dir.fileSize();
        }
        if (++count >= int(MAX_GIFS)) break;
    }
    if (out) {
        FSInfo info{};
        if (LittleFS.info(info)) {
            (*out)["usedBytes"] = info.usedBytes;
            (*out)["totalBytes"] = info.totalBytes;
            (*out)["freeBytes"] = info.totalBytes - info.usedBytes;
        }
    }
    return count;
}

static int upload(Client &client, const Request &req) {
    if (!mounted) return 409;
    if (!req.binary || req.length < 14 || req.length > MAX_GIF || !validGifName(req.file)) return 400;
    String path = String("/cube/") + req.file;
    if (currentGif == req.file) return 409;
    if (!LittleFS.exists(path) && inventory(nullptr) >= int(MAX_GIFS)) return 409;
    if (!LittleFS.exists("/cube") && !LittleFS.mkdir("/cube")) return 507;
    constexpr char TEMP[] = "/cube/.incoming";
    File file = LittleFS.open(TEMP, "w");
    if (!file) return 507;
    int status = 200;
    for (size_t left = req.length; left;) {
        size_t n = std::min(sizeof(buffer), left);
        if (!readExact(client, buffer, n, 120000)) { status = 408; break; }
        if ((left == req.length && !gifHeader(buffer, n)) || (left == n && buffer[n-1] != 0x3b)) {
            status = 422;
            break;
        }
        if (file.write(buffer, n) != n) { status = 507; break; }
        left -= n;
        yield();
    }
    file.close();
    if (status == 200 && !LittleFS.rename(TEMP, path)) status = 507;
    if (status != 200) LittleFS.remove(TEMP);
    return status;
}

// The only OTA path. The matching RSA private key never leaves the build host.
static int firmware(Client &client, const Request &req) {
    if (!req.binary || req.length <= 4096 || req.length > ESP.getFreeSketchSpace()) return 413;
    BearSSL::PublicKey signer(identity::SIGNER, sizeof(identity::SIGNER));
    if (!signer.isRSA()) return 500;
    BearSSL::HashSHA256 hash;
    BearSSL::SigningVerifier verifier(&signer);
    Update.installSignature(&hash, &verifier);
    if (!pairing) clear();
    bool ok = Update.begin(req.length, U_FLASH);
    if (ok) {
        for (size_t left = req.length; left;) {
            size_t n = std::min(sizeof(buffer), left);
            if (!readExact(client, buffer, n, 180000) || Update.write(buffer, n) != n) {
                ok = false;
                break;
            }
            left -= n;
            yield();
        }
        // Require the complete signed length, including on interrupted transfers.
        ok = Update.end(false) && ok;
    }
    Update.installSignature(nullptr, nullptr);
    restarting = ok;
    return ok ? 200 : 422;
}

static int dispatch(Client &client, JsonDocument &reply) {
    Request req;
    if (!readHeaders(client, req)) return 400;
    const Role role = identify(req.bearer);
    memset(req.bearer, 0, sizeof(req.bearer));
    if (role == Role::None) return 401;
    const Op op = authorize(req.method, req.path, role, pairing);
    if (op == Op::None) return 403;
    if (op == Op::Update) return firmware(client, req);
    if (op == Op::Upload) return upload(client, req);
    if (req.length > MAX_JSON) return 413;
    JsonDocument doc;
    if (req.length) {
        if (!req.json || !readExact(client, buffer, req.length, 10000)) return 400;
        if (deserializeJson(doc, reinterpret_cast<char*>(buffer), req.length,
                            DeserializationOption::NestingLimit(4)) || !doc.is<JsonObject>()) return 400;
    }
    switch (op) {
        case Op::State: state(reply); return 200;
        case Op::Network: return configure(doc);
        case Op::Reboot: restarting = true; return 200;
        case Op::Setup: restarting = requestSetup(); return restarting ? 200 : 500;
        case Op::Initialize:
            if (mounted || (doc["confirm"] | String("")) != "ERASE MEDIA") return 409;
            mounted = LittleFS.format() && LittleFS.begin();
            return mounted ? 200 : 500;
        case Op::List:
            if (!mounted) return 409;
            inventory(&reply);
            return 200;
        case Op::Delete: {
            const char *name = doc["name"];
            if (!validGifName(name) || strlen(name) != doc["name"].as<JsonString>().size()) return 400;
            if (!mounted || currentGif == name) return 409;
            return LittleFS.remove(String("/cube/")+name) ? 200 : 404;
        }
        default: {
            int result = render(op, doc);
            if (result == 200) reply["status"] = op == Op::Stop ? "stopped" : "ok";
            return result;
        }
    }
}

void serve() {
    if (!listening || !server.hasClient()) return;
    suspendPlayback();
    Client client = server.accept();
    if (!client || setupExpired()) return;
    started = millis();
    JsonDocument reply;
    int code = dispatch(client, reply);
    memset(buffer, 0, sizeof(buffer));
    if (reply.overflowed()) {
        reply.clear();
        code = 503;
    }
    if (code == 202) reply["status"] = "queued";
    else if (!reply["status"].is<const char*>()) reply["status"] = code == 200 ? "ok" : "error";
    String payload;
    serializeJson(reply, payload);
    client.printf("HTTP/1.1 %d %s\r\nConnection: close\r\nContent-Type: application/json\r\n"
                  "Cache-Control: no-store\r\nContent-Length: %u\r\n\r\n",
                  code, code == 200 ? "OK" : code == 202 ? "Accepted" : "Error", unsigned(payload.length()));
    client.print(payload);
    client.stop(500);
}
} // namespace cube
