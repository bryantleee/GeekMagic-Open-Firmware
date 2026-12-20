"""PlatformIO pre-build and post-link steps for a single device."""
from pathlib import Path
import subprocess

Import("env")
script = str(Path(env.subst("$PROJECT_DIR")) / "scripts" / "identity.py")
directory = Path(env.subst("$BUILD_DIR")) / "identity"
cmd = [env.subst("$PYTHONEXE"), script, "--target", env.subst("$PIOENV")]
subprocess.run(cmd + ["header", str(directory / "DeviceIdentity.h")], check=True)
if env.subst("$PIOENV") == "esp12e":
    library = Path(env.subst("$PROJECT_LIBDEPS_DIR")) / "esp12e" / "AnimatedGIF" / "src"
    subprocess.run([cmd[0], str(Path(script).with_name("split_gif.py")),
                    str(library), str(directory)], check=True)
    env.Append(CPPDEFINES=["CUBE_SPLIT_GIF"])
    subprocess.run([cmd[0], str(Path(script).with_name("weather_art.py")), str(directory)], check=True)
env.Append(CPPPATH=[str(directory)])


def sign(source, target, env):
    subprocess.run(cmd + ["package", str(target[0])], check=True)


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", sign)
