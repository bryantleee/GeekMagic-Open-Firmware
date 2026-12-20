// SPDX-License-Identifier: GPL-3.0-or-later
// Compare the stock and split decoders on full-frame opaque GIFs. Each
// connection to the display releases the decoder, so recreate it every time.
#ifdef CUBE_SPLIT_GIF
#include "CubeGifDecoder.inc"
static_assert(sizeof(AnimatedGIF) < 9000);
#else
#include <AnimatedGIF.h>
#endif
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <vector>

static int rows;
static uint32_t checksum;

static void draw(GIFDRAW *line) {
    assert(line->iX == 0 && line->iY == 0 && !line->ucHasTransparency);
    assert(line->y == rows);
    ++rows;
    for (int i = 0; i < line->iWidth; ++i)
        checksum = (checksum ^ line->pPalette[line->pPixels[i]]) * 16777619u;
}

static void decode(std::vector<uint8_t>& bytes) {
    auto gif = std::make_unique<AnimatedGIF>();
#ifdef CUBE_SPLIT_GIF
    assert(gif->buffersReady());
#endif
    gif->begin(GIF_PALETTE_RGB565_LE);
    for (int repeat = 0; repeat < 2; ++repeat) {
        int rc = 0, delay = 0, frames = 0;
        const auto opened = gif->open(bytes.data(), int(bytes.size()), draw);
        assert(opened > 0);
        do {
            rows = 0;
            checksum = 2166136261u;
            rc = gif->playFrame(false, &delay, nullptr);
            ++frames;
            assert(rc >= 0 && rows == gif->getCanvasHeight() && frames < 10000);
            std::cout << frames << ' ' << delay << ' ' << checksum << '\n';
        } while (rc > 0);
        gif->close();
    }
}

int main(int argc, char** argv) {
    std::cerr << "Decoder object size " << sizeof(AnimatedGIF) << '\n';
    // A minimal opaque square for a self-contained smoke test.
    std::vector<uint8_t> tiny = {'G','I','F','8','9','a',1,0,1,0,128,0,0,
        0,0,0,255,255,255,44,0,0,0,0,1,0,1,0,0,2,2,68,1,0,59};
    decode(tiny);
    for (int pass = 0; pass < 10; ++pass) {
        for (int i = 1; i < argc; ++i) {
            std::ifstream file(argv[i], std::ios::binary);
            std::vector<uint8_t> bytes(std::istreambuf_iterator<char>{file}, {});
            assert(!bytes.empty() && bytes.size() <= 512 * 1024);
            decode(bytes);
        }
    }
}
