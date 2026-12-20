"""Compare the stock and generated decoders on a smoke test and optional local GIFs."""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
LIB = ROOT / ".pio/libdeps/esp12e/AnimatedGIF/src"


def compare(paths):
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        subprocess.run([sys.executable, ROOT / "scripts/split_gif.py", LIB, work], check=True)
        outputs = []
        for name, flags in (("stock", ["-I", LIB, LIB / "AnimatedGIF.cpp"]),
                            ("split", ["-I", work, "-DCUBE_SPLIT_GIF"])):
            binary = work / name
            subprocess.run(["c++", "-std=c++17", "-O1", ROOT / "test/decoder.cpp",
                            *flags, "-o", binary], check=True)
            outputs.append(subprocess.check_output([binary, *paths]))
        if not outputs[0] or outputs[0] != outputs[1]:
            raise SystemExit("Decoded pixels or frame timing differ")
        print(f"Matched {len(outputs[0].splitlines())} frames including two smoke-test frames")


if __name__ == "__main__":
    compare(sys.argv[1:])
