# GeekMagic HelloCubic-Lite · 2.0.0-local.6

Local display firmware for the 25 mm glass cube with a 4 MB ESP8266 and a 240 × 240 ST7789 panel. This fork retains the display and GIF drivers from [Times-Z](https://github.com/Times-Z/GeekMagic-Open-Firmware) and provides an HTTPS API and a Python controller. Home Assistant is optional.

**Experimental.** Signed updates through local.5, GIF playback, automatic media selection and autonomous weather after a software restart have been exercised on one paired cube. Recovery and other hardware variants remain unverified. GeekMagic sells several similar devices. Confirm the exact model, flash size and controller. Do not install on a Cube-Max, ESP32 or unknown clone.

## Local build

Use Python 3.12, OpenSSL 3 or later, PlatformIO Core 6.2.0 and a C++17 compiler. Run from the repository root with the virtual environment active.

```sh
umask 077
python3.12 -m venv .cube-venv
. .cube-venv/bin/activate
python -m pip install platformio==6.2.0 cryptography
python scripts/identity.py init
pio run
python scripts/preflight.py
```

Run `init` only once per cube. It refuses to overwrite a profile. The default is `~/.config/geekmagic-cube/hello-01`. To build for another unit, set `CUBE_PROFILE` to a different absolute directory outside this checkout, initialize it and perform a clean build. Keep an encrypted backup of the complete profile. Losing the admin token or update key may require serial recovery.

The new profile includes a separate WPA2 password in `recovery.txt`. For a local.1 profile that has never had a recovery password, run `python scripts/identity.py add-recovery` once. Preserve the original file across builds. Install Python dependencies while online. Only the one-time wireless transfer and its host tests need the Python cryptography package.

**Keep the build directory private.** Only `wireless-installer.bin` is suitable for the factory web updater. The other images include device TLS, settings and recovery secrets. The signing private key and plain bearer tokens stay on the build host. Exclude the profile, flash backups and `.pio` directory from shared storage. The [inactive CI example](ci/secure-build.example.yml) uses ephemeral credentials and publishes no binaries. Never install a CI build.

## First installation

**Verify the hardware first.** Confirm HelloCubic-Lite, ESP8266, 4 MiB flash, DIO 40 MHz and the expected display. Keep power stable through every reboot. Both images check flash size, mode, speed and linker boundaries before application storage or OTA writes. These checks run only after first boot and cannot protect an incompatible factory flash. Neither image validates the physical display wiring.

1. Prefer reading the entire chip twice over [3.3 V UART](https://docs.espressif.com/projects/esptool/en/latest/esp8266/esptool/serial-connection.html) with [esptool](https://docs.espressif.com/projects/esptool/en/latest/esp8266/esptool/basic-commands.html#read-flash-contents-read-flash). Compare the dumps byte for byte, store them privately, and run `python scripts/preflight.py --reference /path/to/your-backup.bin`. The default reference is the upstream 7.0.17 example. An identical boot block alone cannot confirm the board or free factory OTA space.
2. **Preferred wired route.** With a verified backup and compatible serial bootloader, write only the private profile's `build/serial-only.bin` at offset 0. Follow the board's normal boot procedure after flashing. Skip to pairing. This avoids trusting the factory network.
3. **Optional wireless route.** Work in a controlled location with the factory cube isolated from your home network. The [factory web updater documented upstream](https://github.com/Times-Z/GeekMagic-Open-Firmware#ota-flashing) typically uses `http://192.168.4.1/update`. Send only **`build/wireless-installer.bin`**. It contains the signing public key and no per-device secrets. Stop if the model, address, available space or updater is unexpected. Never force a compressed image or upload a filesystem. Factory HTTP cannot authenticate the first image. An active replacement or a compromised factory device could still capture subsequent secrets.
4. Wait for `Cube-Install-…`. Join using its displayed Wi-Fi password. Run `python scripts/cube.py install` from this checkout. At the hidden prompt enter **both rows of the install key** in order, 32 hex digits total. Never enter that key into a browser. The controller sends only the signed application over a separate encrypted connection to 192.168.4.1 port 8080. The device authenticates each AES-GCM record before staging it and checks the owner's RSA signature before activation. This step permits one connection within five minutes. After a failure or timeout check the screen and restart the installer to obtain a fresh key. An acknowledgment alone does not establish a successful boot. Leave power connected.

### Pairing

After either route boots the application, join the temporary `Cube-…` network with the new random 16-character password displayed on the cube. This setup window lasts up to five minutes. Run the following and enter the isolated IoT network credentials at the prompts.

```sh
python scripts/cube.py --host 192.168.4.1 pair
```

For a local clock, add `--ntp 192.168.10.1 --offset -300` with your own private time server and UTC offset in minutes. The offset is fixed. Without a configured server the time client stays off unless you enable autonomous weather.

A queued response starts a 30-second RAM-only trial. The cube checks the requested SSID, IP assignment and HTTPS listener before saving. It alternates encrypted records between the EEPROM sector and the spare sector immediately below it, verifying each write. A failed trial returns to saved settings, or opens a fresh protected setup window on an unpaired device. Ordinary outages retry the existing network. A successful trial cannot confirm that your router allows controller access.

Reconnect your computer to a network permitted to reach the address on the cube. Reserve the address on your router and check `health` after a minute.

## Daily use

```sh
export CUBE_HOST=192.168.10.42
python3 scripts/cube.py health
python3 scripts/cube.py state
python3 scripts/cube.py text "READY" --size 5 --color '#86efac'
python3 scripts/cube.py screen examples/status.json
python3 scripts/cube.py brightness 45
python3 scripts/cube.py list
python3 scripts/cube.py upload ready.gif
python3 scripts/cube.py play ready.gif
python3 scripts/cube.py stop
```

Provide your own trusted GIFs (up to 240 × 240 pixels, 512 KiB each, 20 files). Names use 1–24 letters, digits, underscores or hyphens and the lowercase `.gif` suffix. Stop playback before replacing or deleting that file. The controller also supports `clock`, `rotation 4` and `delete ready.gif`.

Release local.4 rejoins saved Wi-Fi and advertises the profile's randomly assigned `.local` name via multicast DNS on the paired LAN. Discovery requires local multicast. Clients must still pin the device certificate before sending a credential. Use an address reservation on networks that suppress multicast.

Use `python scripts/cube.py play ready.gif --resume` to remember a trusted file across restarts. Check the `startup` filename in `state`. The address banner stays visible for about six seconds before playback. If the router is offline the cube tries the saved media after 15 seconds. Early boot failures skip auto-play to allow recovery. Stop, a different display scene, or playback without `--resume` clears this selection. Brightness and live applet data remain volatile.

Playback is queued. To verify, wait a few seconds and check `state` for mode `gif` and the requested filename. The decoder releases its memory during HTTPS connections, so even a status check restarts the loop. Avoid frequent polling. Mode `gif_retry` indicates a brief recovery window. If the decoder still fails after two retries, the cube reports `gif_error`.

Release local.3 separates the two 8 KiB LZW buffers from the decoder object so GIF playback can resume on a fragmented heap. The total memory requirement is similar. The build verifies the three AnimatedGIF 2.2.3 source files and generates the modified copy under `.pio/build`, retaining the original 12-bit dictionary. Review [the generator](scripts/split_gif.py) before changing the library version.

If `state` returns `"storage": false`, text and screen rendering still work. The firmware avoids auto-formatting storage. **`python3 scripts/cube.py initialize-media --erase-media` erases the media partition** and is accepted only when the filesystem is unmounted. Back up before using it. An existing readable volume uses its own `/cube` directory.

## Updates and recovery

Increase `CUBE_RELEASE` in [Safety.h](include/cube/Safety.h) for each new release. Use the original profile, run `pio run` and `python scripts/preflight.py`, then `python scripts/cube.py update` for an intentional update. The application accepts **only strictly newer** releases, including in rescue. For a repair based on known-good source, retain the safeguards and sign it with a higher release. The first-install bootstrap permits the matching release too.

The package starts with a signed 16-byte prefix containing the target, release and length. The updater stages only the application and signature trailer. It verifies the prefix together with the application read back from flash. The new format is incompatible with local.1. Check the version and `boot_confirmed` through `health` after reboot. There is no automatic image rollback or hardware protection against physical reflashing.

- To change networks while connected, use `python scripts/cube.py setup`, join the temporary network and repeat pairing. If the previous network disappeared, recreate its SSID on an isolated access point or send `PAIR-CUBE` followed by LF over the 115200-baud internal 3.3 V UART. The admin credential is still required.
- After three consecutive boots that reset before the 60-second checkpoint, the next warm boot starts `Cube-Rescue-…` **before** the display, filesystem or settings. A blank display is expected. Join with the password from the original profile's `recovery.txt`. For five minutes only authenticated health checks and newer signed firmware are available. Use `python scripts/cube.py --host 192.168.4.1 health` and, once a higher release is ready, `python scripts/cube.py --host 192.168.4.1 update`. After expiry the radio shuts off.
- Boot counters use [RTC user memory](https://arduino-esp8266.readthedocs.io/en/3.1.2/libraries.html) outside the OTA command area. Power loss may clear the count. Clean requested reboots reset it. A crash before application entry, an incompatible flash, damaged bootloader, unusable TLS or a failed rescue can still require wired restoration. Physical flash access can reveal keys. Keep the network isolated.

## Integration and source layout

[REST reference](API.md) · [OpenAPI](swagger.yml) · [Historical upstream notes](https://github.com/Times-Z/GeekMagic-Open-Firmware/blob/v1.6.0/readme.md)

Allow the controller to initiate TCP 443 to the cube. Allow DHCP, replies and optionally UDP 123 to the configured private time server. Keep outbound internet access blocked for local-only use. A display client needs only the matching `display.json` and `cube.crt` in a private profile directory. Keep administrator and signing credentials off the automation server.

### Optional autonomous weather

Release local.6 animates all nine weather icons on the display at up to ten frames per second. Existing saved layouts work without reconfiguration. The [art generator](scripts/weather_art.py) writes a starting image and a list of changed pixels for each step to firmware flash at build time. The display needs no GIF file or framebuffer. The animation continues offline while a forecast is displayed. HTTPS transactions can briefly pause it. Refreshes, stopping the applet and selecting other scenes control the animation locally.

Release local.5 adds an admin-only [applet selection](API.md#autonomous-applets). A saved layout can refresh directly on the cube across restarts. The only supported internet provider is [Open-Meteo](https://open-meteo.com/en/docs). Enabling it requires DNS and TCP 443 to `api.open-meteo.com`. The provider sees the source IP and coordinates rounded to three decimals. City labels and device credentials stay local. When no private time server is configured, weather also uses UDP 123 to [time.cloudflare.com](https://developers.cloudflare.com/time-services/ntp/). NTP is unauthenticated. Prefer a trusted LAN time source. Without valid time, the applet waits. TLS 1.2 requires a valid chain to a bundled [ISRG root](https://letsencrypt.org/certificates/) and the forecast hostname. A change of issuing authority may require a signed update.

Stopping the applet or selecting another screen disables forecast requests and the applet's public time sync. The schedule is off by default. The device stores the encrypted selection in LittleFS. Physical access to the firmware can expose its key. The local controller can be briefly unavailable during an outbound fetch. A failed request displays an error and retries after five minutes. A disconnected display can keep showing the last reading. Check the observation time.

PlatformIO builds both the application and an installer that shares only the display driver and update support. Legacy v1 sources, UI, scripts, sample settings, mock server and backups are retained for reference and excluded from the firmware. Do not run old upload, release or filesystem scripts. The new build needs no `data/config.json`. GPL-3.0-or-later.

### Offline verification

```sh
c++ -std=c++17 -Wall -Wextra -Werror -Iinclude test/policy.cpp -o .pio/test-policy
.pio/test-policy
c++ -std=c++17 -Wall -Wextra -Werror -Iinclude test/startup.cpp -o .pio/test-startup
.pio/test-startup
c++ -std=c++17 -Wall -Wextra -Werror -Iinclude -I.pio/libdeps/esp12e/ArduinoJson/src test/weather.cpp -o .pio/test-weather
.pio/test-weather
python3 test/test_applet_runtime.py
python3 test/test_controller.py -v
python3 scripts/preflight.py
python3 test/test_decoder.py
```

After a PlatformIO build, pass paths to trusted full-frame opaque GIFs as additional arguments to `test/test_decoder.py`. The test compares frame timing and pixel checksums between the stock and modified libraries over ten rounds, with two loops per file. Without arguments it uses a tiny built-in smoke test.

For a cross-language transfer test, compile `test/installer.cpp` with `-Iinclude` and the host BearSSL library, then set `CUBE_TEST_READER` to that executable when running the Python tests. The reader consumes only synthetic test data.

Before unattended use, exercise setup timeout, successful pairing, an outage and reconnect, the media decoder, the clock with WAN blocked, and a signed update with a known recovery path. Check router logs and free heap on the real board. Host tests do not establish hardware compatibility.
