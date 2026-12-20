// SPDX-License-Identifier: GPL-3.0-or-later
#include "cube/Http.h"
#include <cassert>
#include <iostream>

using namespace cube;

int main() {
    size_t display = 0, setup = 0;
    for (const auto &r : routes) {
        for (bool pairing : {false, true}) {
            assert(authorize(r.method, r.path, Role::None, pairing) == Op::None);
            const auto allowed = authorize(r.method, r.path, Role::Display, pairing);
            if (allowed != Op::None) {
                ++display;
                assert(!pairing);
                assert(allowed == Op::State || allowed == Op::List || allowed == Op::Play ||
                       allowed == Op::Stop || allowed == Op::Brightness || allowed == Op::Screen ||
                       allowed == Op::Rotation || allowed == Op::Clock || allowed == Op::Text);
            }
            auto admin = authorize(r.method, r.path, Role::Admin, pairing);
            if (pairing && admin != Op::None) {
                ++setup;
                assert(admin == Op::Network || admin == Op::Update);
            }
            if (!pairing && r.op != Op::Network) assert(admin == r.op);
        }
    }
    assert(display == 9 && setup == 2);
    assert(authorize("POST", "/api/v1/wifi/connect", Role::Admin, false) == Op::None);
    assert(authorize("GET", "/api/v1/display/state", Role::Display, false) == Op::State);
    assert(authorize("POST", "/api/v1/display/text", Role::Display, false) == Op::Text);
    assert(authorize("POST", "/api/v1/ota/fw", Role::Display, false) == Op::None);
    assert(authorize("GET", "/", Role::Admin, false) == Op::None);
    assert(!elapsed(299999, 0, SETUP_MS) && elapsed(300000, 0, SETUP_MS));
    assert(elapsed(100, UINT32_MAX-100, 200));
    assert(localIp(10,255) && localIp(172,16) && localIp(172,31) && localIp(192,168));
    assert(!localIp(172,15) && !localIp(172,32) && !localIp(192,0));
    assert(validGifName("idle-01.gif") && !validGifName("space here.gif"));
    assert(!validGifName("bad/path.gif") && !validGifName("test.txt"));
    uint8_t sample[] = {'G','I','F','8','9','a',240,0,240,0,0,0,0};
    assert(gifHeader(sample,sizeof(sample)));
    sample[8] = 241;
    assert(!gifHeader(sample,sizeof(sample)));
    assert(fits("READY", 6, 192) && !fits("READY", 6, 193));
    assert(!fits("1234567",6,0) && !fits("abc\n",2,0));
    assert(color("#000000") == 0 && color("#FfFfFf") == 65535);
    assert(color("#ff0000") == 0xf800 && color("#00ff00") == 0x07e0);
    assert(color("blue") < 0 && color("#aa00gg") < 0);
    Request req;
    char start[] = "POST /api/v1/display/text HTTP/1.1";
    char length[] = "Content-Length: 42";
    char type[] = "Content-Type: application/json";
    char lengthAgain[] = "Content-Length: 42";
    assert(req.firstLine(start) && req.header(length) && req.header(type));
    assert(req.json && req.length == 42 && !req.header(lengthAgain));
    std::cout << "Role, setup, timing, media, presentation and HTTP checks passed\n";
}
