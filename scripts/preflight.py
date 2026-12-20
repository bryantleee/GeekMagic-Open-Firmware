"""Read-only first-install checks for the 4 MB HelloCubic ESP8266 build.

No serial port, network, or device access. Only the Arduino sketch header
and boot block are read from a reference dump. Never print its user data.
"""
from argparse import ArgumentParser
from pathlib import Path
import struct
from identity import ROOT, profile, PREFIX
from verify_build import verify

REFERENCE = ROOT / "backup/hellocubic-lite/7.0.17_backup_full.bin"
SECTOR = 4096
FS_OFFSET = 0x200000  # eagle.flash.4m2m.ld: _FS_start 0x40400000, flash mapped at 0x40200000


def require(test, message):
    if not test:
        raise SystemExit("HOLD: " + message)


def rounded(n):
    return (n + SECTOR - 1) // SECTOR * SECTOR


def crc8266(data):
    """ESP8266 Arduino 3.1.2 tools/elf2bin.py uses a non-reflected CRC."""
    value = 0xffffffff
    for byte in data:
        value ^= byte << 24
        for _ in range(8):
            value = ((value << 1) ^ (0x04c11db7 if value & 0x80000000 else 0)) & 0xffffffff
    return value


def verify_segments(image, offset, limit):
    magic, count, mode, size_speed, entry = struct.unpack_from("<BBBBI", image, offset)
    require(magic == 0xe9 and 1 <= count <= 16, "unexpected ESP8266 segment header")
    require((mode, size_speed) == (2, 0x40), "expected 4 MB, DIO, 40 MHz")
    position, checksum, executable = offset + 8, 0xef, False
    for _ in range(count):
        require(position + 8 <= limit, "truncated segment header")
        address, length = struct.unpack_from("<II", image, position)
        position += 8
        require(position + length <= limit, "segment crosses the image boundary")
        executable |= address <= entry < address + length
        for byte in image[position:position + length]:
            checksum ^= byte
        position += length
    footer = position | 15
    require(executable and footer < limit and image[footer] == checksum,
            "invalid entry point or segment checksum")
    return footer + 1


def verify_sketch(payload):
    raw = bytearray(payload)
    require(len(raw) >= SECTOR + 24, "incomplete application header")
    length, expected = struct.unpack_from("<II", raw, SECTOR + 16)
    require(length == len(raw), "Arduino image length differs from file size")
    # elf2bin writes the size and CRC after computing the segment checksums.
    struct.pack_into("<II", raw, SECTOR + 16, 0, 0)
    require(crc8266(raw) == expected, "Arduino image CRC mismatch")
    verify_segments(raw, 0, SECTOR)
    require(verify_segments(raw, SECTOR, length) == length, "unexpected application end")


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--reference", type=Path, default=REFERENCE,
                        help="Optional full flash backup from the actual unit")
    args = parser.parse_args()
    verify()
    build = profile() / "build"
    payload = (build / "serial-only.bin").read_bytes()
    wireless = (build / "wireless-installer.bin").read_bytes()
    for image in (payload, wireless):
        verify_sketch(image)
    print("Both images passed segment checksums and full Arduino CRC. Target 4 MB DIO 40 MHz.")
    require("board_build.ldscript = eagle.flash.4m2m.ld" in (ROOT / "platformio.ini").read_text(),
            "flash layout changed, review the OTA boundaries")
    signed = (build / "update.signed.bin").stat().st_size - PREFIX.size
    require(FS_OFFSET >= rounded(len(wireless)) + rounded(signed), "installer and update do not fit")
    spare = FS_OFFSET - rounded(len(payload)) - rounded(signed)
    require(spare >= 0, "signed image and running image do not fit together")
    print(f"Future OTA on this layout: {spare:,} bytes spare for this image pair.")
    print("Reference:", "upstream 7.0.17 example only" if args.reference == REFERENCE else "provided dump")
    require(args.reference.stat().st_size == 4 * 1024 * 1024, "reference is not a 4 MiB dump")
    with args.reference.open("rb") as stream:
        header = stream.read(SECTOR + 24)
    require(payload[:SECTOR] == header[:SECTOR] == wireless[:SECTOR],
            "reference boot block differs; check bootloader and flash settings manually")
    print("Boot block matches the reference. Factory OTA space and hardware remain unverified.")


if __name__ == "__main__":
    main()
