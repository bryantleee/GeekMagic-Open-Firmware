# GeekMagic HelloCubic-Lite · 2.0.0-local.1

Local display firmware for the 25 mm glass cube with a 4 MB ESP8266 and a 240 × 240 ST7789 panel. This fork retains the display and GIF drivers from [Times-Z](https://github.com/Times-Z/GeekMagic-Open-Firmware) and provides an HTTPS API and a Python controller. Home Assistant is optional.

**Experimental.** Tested by compilation and host tests. The initial upload, radio, TLS memory usage, rendering and recovery still need physical verification. GeekMagic sells several similar devices. Confirm the exact model, flash size and controller. Do not install on a Cube-Max, ESP32 or unknown clone.

## Local build

Use Python 3.12, OpenSSL 3 or later, PlatformIO Core 6.2.0 and a C++17 compiler. Run from the repository root with the virtual environment active.

```sh
umask 077
python3.12 -m venv .cube-venv
. .cube-venv/bin/activate
python -m pip install platformio==6.2.0
python scripts/identity.py init
pio run
python scripts/verify_build.py
```

Run `init` only once per cube. It refuses to overwrite a profile. The default is `~/.config/geekmagic-cube/hello-01`. To build for another unit, set `CUBE_PROFILE` to a different absolute directory outside this checkout, initialize it and perform a clean build. Keep an encrypted backup of the complete profile. Losing the admin token or update key may require serial recovery.

**Keep all binaries private.** They include this device's TLS and settings keys. The signing private key and both plain bearer tokens stay on the build host. The profile contains them. Keep the profile, flash backups and `.pio` directory out of shared storage. The inherited Actions workflow is incompatible with personalized builds. The build refuses to use a personal profile in CI. The [inactive example](ci/secure-build.example.yml) shows how to test with ephemeral credentials and publish no binaries. Never install a CI build.

## First installation

1. Make a verified full flash backup over [3.3 V UART](https://docs.espressif.com/projects/esptool/en/latest/esp8266/esptool/serial-connection.html) when possible. Protect it like a password. Wireless replacement may make returning to the vendor firmware difficult. The first install changes application storage and will eventually replace the settings sector. Keep power stable.
2. For a compatible factory build, join the cube's own setup Wi-Fi on a trusted computer. Leave the factory Wi-Fi credentials blank. The [upstream project documents a browser updater](https://github.com/Times-Z/GeekMagic-Open-Firmware#ota-flashing), typically at `http://192.168.4.1/update` on the factory network. Its initial HTTP hop lacks confidentiality and publisher verification. Prefer a wired initial install for stronger assurance. Only use the wireless path in a controlled setting. Do not continue if the model, address or updater differs unexpectedly.
3. Select **`build/first-install.bin`** from the private profile. The optional `.bin.gz` copy is for a factory updater explicitly known to support compressed ESP8266 images. Acceptance and free OTA space vary. Do not use a signed update as the initial image. Do not upload a second filesystem image.
4. The cube displays a temporary `Cube-…` SSID and a random 16-character WPA2 password, valid for up to five minutes. Join that network. Run the following with the profile used for this unit. Enter the **IoT network** credentials at the prompts.

```sh
python3 scripts/cube.py --host 192.168.4.1 pair
```

For the optional clock, add `--ntp 192.168.10.1 --offset -300` to the pair command, using your own private time server and UTC offset in minutes. The offset is fixed and does not follow daylight saving changes. With no server set, the application never starts a time client.

5. A successful configuration restarts the device. If the new credentials have never worked, it can reopen a protected setup window after 30 seconds. An expired first setup window requires a power cycle. Once associated, ordinary Wi-Fi failures cause a station retry and keep the current display. The device does not open a fallback hotspot on those failures.
6. Reconnect your computer to a network allowed to reach the cube. Set `CUBE_HOST` to the IP shown on the display. Reserve its address on the router.

## Daily use

```sh
export CUBE_HOST=192.168.10.42
python3 scripts/cube.py state
python3 scripts/cube.py text "READY" --size 5 --color '#86efac'
python3 scripts/cube.py screen examples/status.json
python3 scripts/cube.py brightness 45
python3 scripts/cube.py list
python3 scripts/cube.py upload ready.gif
python3 scripts/cube.py play ready.gif
python3 scripts/cube.py stop
```

Provide your own trusted GIFs (up to 240 × 240 pixels, 512 KiB each, 20 files). Names use 1–24 letters, digits, underscores or hyphens and the lowercase `.gif` suffix. Stop playback before replacing or deleting that file. The controller also supports `clock`, `rotation 4` and `delete ready.gif`. Scenes and brightness are volatile. The screen boots to the address banner.

If `state` returns `"storage": false`, text and screen rendering still work. The firmware avoids auto-formatting storage. **`python3 scripts/cube.py initialize-media --erase-media` erases the media partition** and is accepted only when the filesystem is unmounted. Back up before using it. An existing readable volume uses its own `/cube` directory.

## Updates and recovery

With the original profile active, rebuild with `pio run`, verify with `python scripts/verify_build.py`, then use `python3 scripts/cube.py update` for an intentional update. It sends only `build/update.signed.bin`. OTA requires the admin credential and a valid ESP8266 Arduino Core signature from the device's RSA signing key. There is no unsigned fallback, filesystem updater, version downgrade prevention or automatic rollback. A failed boot can still require a wired restore.

- To change networks while connected, use `python3 scripts/cube.py setup`, join the displayed temporary network and repeat pairing. Specify `--host 192.168.4.1` explicitly while on the temporary network.
- With the old router gone, recreate its SSID and credentials on an isolated access point or send `PAIR-CUBE` followed by LF on the cube's 115200-baud internal 3.3 V UART. Physical serial access requests setup. The admin credential is still required. A valid setup window also accepts a signed OTA update.
- A missing, invalid or undecryptable settings record starts protected provisioning. There is no boot-loop admin server. Full physical flash access can disclose keys or replace the running program. Keep the network isolated even with encrypted settings.

## Integration and source layout

[REST reference](API.md) · [OpenAPI](swagger.yml) · [Historical upstream notes](https://github.com/Times-Z/GeekMagic-Open-Firmware/blob/v1.6.0/readme.md)

Allow the controller to initiate TCP 443 to the cube. Allow DHCP, replies and optionally UDP 123 to the configured private time server. Block other outbound connections and internet access. A display client needs only the matching `display.json` and `cube.crt` in a private profile directory. Keep administrator and signing credentials off the automation server.

The only PlatformIO target selects `src/cube/` and `src/display/`. Legacy v1 sources, UI, scripts, sample settings, mock server and backups are retained for reference and excluded from the firmware. Do not run old upload, release or filesystem scripts. The new build needs no `data/config.json`. GPL-3.0-or-later.

### Offline verification

```sh
c++ -std=c++17 -Wall -Wextra -Werror -Iinclude test/policy.cpp -o .pio/test-policy
.pio/test-policy
python3 test/test_controller.py -v
python3 scripts/verify_build.py
```

Before unattended use, exercise setup timeout, successful pairing, an outage and reconnect, the media decoder, the clock with WAN blocked, and a signed update with a known recovery path. Check router logs and free heap on the real board. Host tests do not establish hardware compatibility.
