"""Run the firmware scheduler with simulated peripherals, a controllable clock and no network."""
from pathlib import Path
import subprocess
import struct
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "scripts"))
import weather_art


def rgb565(value):
    r, g, b = bytes.fromhex(value or "071c32")
    return (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)


with tempfile.TemporaryDirectory() as directory:
    out = Path(directory)
    for header in ("cube/App.h", "display/DisplayManager.h", "DeviceIdentity.h", "Crypto.h",
                   "LittleFS.h", "WiFiClientSecureBearSSL.h", "sntp.h"):
        path = out / header
        path.parent.mkdir(exist_ok=True)
        path.touch()
    subprocess.run([sys.executable, root / "scripts/weather_art.py", out], check=True)
    exe = out / "applet"
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    "-I", out, "-I", root / "include",
                    "-I", root / ".pio/libdeps/esp12e/ArduinoJson/src",
                    root / "test/applet_runtime.cpp", "-o", exe], check=True)
    capture = out / "frames.raw"
    subprocess.run([exe, capture], check=True)
    with capture.open("rb") as display:
        for kind in weather_art.NAMES:
            unique = set()
            for frame in range(weather_art.FRAMES + 1):
                grid = weather_art.sprite(kind, frame % weather_art.FRAMES)
                expected = struct.pack("=1632H", *(rgb565(c) for row in grid for c in row))
                if display.read(len(expected)) != expected:
                    raise SystemExit(f"Display mismatch for {kind} at frame {frame}")
                unique.add(expected)
            assert len(unique) >= 16, kind
        assert not display.read(1)
    print("All nine animations match pixel for pixel, including the loop seam")
