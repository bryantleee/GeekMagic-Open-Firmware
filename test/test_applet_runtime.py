"""Run the firmware scheduler with simulated peripherals, a controllable clock and no network."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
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
    subprocess.run([exe], check=True)
