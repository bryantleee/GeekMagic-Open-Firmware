"""Generate a private build-tree copy of AnimatedGIF 2.2.3 with separate LZW buffers.

The decoder algorithm, table capacity and maximum code size are unchanged.
Fail closed if the upstream source changes. Never edit PlatformIO's library cache.
"""
from pathlib import Path
import hashlib
import sys

PINNED = {
    "AnimatedGIF.h": "4dbae10c7295db6f3ec793e5f67cd6772b8ad098e90eb6c84879554775575d22",
    "AnimatedGIF.cpp": "c0d4c2d09a4526270d6f298b42340aae6e98dbacbb527166a423f2f19d439c02",
    "gif.inl": "195b2b81e4c373bbf18efd65e29a8e500488879203b98b97e3dfbaac6399c229",
}


def generate(src, dst):
    def read(name):
        data = (src / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != PINNED[name]:
            raise SystemExit(f"Unexpected AnimatedGIF source in {name}. Review the allocator patch.")
        return data.decode()

    def replace(text, old, new):
        if text.count(old) != 1:
            raise SystemExit(f"Unexpected AnimatedGIF layout near {old!r}")
        return text.replace(old, new)

    def output(name, body):
        target = dst / name
        text = "// Modified for Cube Desk: use separate owned LZW buffers.\n" + body
        if not target.exists() or target.read_text() != text:
            target.write_text(text)

    h = replace(read("AnimatedGIF.h"), "uint16_t usGIFTable[1<<MAX_CODE_SIZE];", "uint16_t *usGIFTable;")
    h = replace(h, "uint8_t ucGIFPixels[(PIXEL_LAST*2)];", "uint8_t *ucGIFPixels;")
    h = replace(h, "    GIFIMAGE _gif;", """    GIFIMAGE _gif{};
    std::unique_ptr<uint16_t[]> codes{new (std::nothrow) uint16_t[1 << MAX_CODE_SIZE]{}};
    std::unique_ptr<uint8_t[]> pixels{new (std::nothrow) uint8_t[PIXEL_LAST * 2]{}};
  public:
    bool buffersReady() const { return codes && pixels; }""")
    impl = replace(read("AnimatedGIF.cpp"), "    memset(&_gif, 0, sizeof(_gif));", """    memset(&_gif, 0, sizeof(_gif));
    _gif.usGIFTable = codes.get();
    _gif.ucGIFPixels = pixels.get();""")
    decoder = replace(read("gif.inl"), "sizeof(pImage->usGIFTable)", "(sizeof(uint16_t) * (1u << MAX_CODE_SIZE))")
    impl = replace(impl, '#include "gif.inl"', decoder)
    impl = impl.replace('#include "AnimatedGIF.h"', '#include "CubeGifDecoder.h"')
    dst.mkdir(exist_ok=True, parents=True)
    output("CubeGifDecoder.h", "#include <memory>\n#include <new>\n" + h)
    output("CubeGifDecoder.inc", impl)


if __name__ == "__main__":
    generate(Path(sys.argv[1]), Path(sys.argv[2]))
