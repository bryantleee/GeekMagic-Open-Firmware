# Cube API v1

The control service listens on TCP 443 with TLS 1.2. Release local.4 advertises the profile hostname with mDNS (UDP 5353) on the paired LAN. Treat discovery as an address hint. Use the certificate and DNS name in the device profile to validate the server, and verify the SHA-256 certificate fingerprint before sending `Authorization: Bearer <token>`. [The controller](scripts/cube.py) connects by IPv4 and sets the TLS name separately.

All commands below use `/api/v1` as a prefix. Send one request per connection. Use a fixed Content-Length, short ASCII headers and application/json bodies of at most 768 bytes. No browser UI, CORS, redirects, HTTP, chunked requests or `Expect` handshake. Send binary transfers in TLS writes of at most 1,024 bytes. Treat non-2xx status codes and JSON status `error` as failure.

## Display client

| Request | Data and result |
|---|---|
| GET /display/state | Returns version, mode, currently playing filename, brightness, rotation, storage availability, clock sync flag and free heap sampled while handling the request. |
| POST /display/text | `{"text":"READY","size":4,"color":"#00ffaa","background":"#001122"}` |
| POST /display/screen | One to six vertically positioned rows. See the [example](examples/status.json). |
| POST /display/brightness | `{"percent":45}` with a value from 0 to 100. Zero turns off the backlight. |
| POST /display/rotation | `{"rotation":4}` with a value from 0 to 7. Clears the previous scene. |
| POST /display/clock | Uses the optional local time server. Returns 409 if disabled. |
| GET /gif | Array `files` with names and byte sizes, plus filesystem capacity, use and free space. |
| POST /gif/play | `{"name":"ready.gif","resume":true}` returns HTTP 202 with status `queued`. Optional `resume` defaults to false. On local.4+, check `startup` in display state after playback opens to confirm the remembered name. Stop, playing without resume, or selecting a different non-media scene clears it. |
| POST /gif/stop | Stops any scene and clears the screen. Brightness remains unchanged. |

Text uses printable ASCII with scale 1–6, default 2. Each character occupies 6 × 8 pixels times scale. Rows are horizontally centered. The optional `y` is the top coordinate and defaults to vertical centering. Keep rows within 240 × 240. Colors use six hexadecimal digits after #. Invalid rows leave the current scene intact.

During an HTTPS connection the display holds the last frame and releases decoder memory. Playback restarts at the beginning afterward. Release local.4 retries a failed decoder open after 350 ms and then 1200 ms with mode `gif_retry`. A persistent failure results in `gif_error`. Use event-driven updates instead of repeated polling. A controller can restore the desired scene after a reboot. A Home Assistant integration can render a new JSON scene for a changed sensor without writing to flash.

## Administrator

The admin token also permits display actions in normal operation. The temporary setup network accepts only Wi-Fi provisioning and signed firmware uploads. The rescue network accepts only health checks and signed firmware uploads. Both networks require admin authentication. The temporary wireless installer has a separate encrypted transfer protocol and no API or home network credentials.

| Request | Data and result |
|---|---|
| GET /health | Normal and rescue. Returns `version`, `release`, `uptime_s`, `reset_reason`, `free_heap`, `largest_free_block`, `flash_bytes`, `ota_bytes`, `storage`, `rescue`, `boot_failures`, `boot_confirmed` and `wifi_rollback`. Memory sizes are bytes, sampled during HTTPS. OTA space is the staging area before the package limit. Failure counters and rollback describe the current boot. |
| POST /wifi/connect | Setup only. `ssid` (1–32 bytes), `password` (8–63 bytes), optional `ntp` private IPv4 address and `offset` UTC minutes from −720 to 840. HTTP 202 queues a 30-second trial. Check the resulting IP and health before assuming success. |
| POST /setup | Requests one protected setup window after restart. |
| POST /applet | Paired admin only. Enable a saved layout (202) or disable it (200). |
| PUT /gif | Binary `image/gif` body and `X-Filename` header. The device stages the file before renaming. Only upload trusted images. Header and size checks do not guarantee a valid stream. |
| DELETE /gif | JSON `name` field. |
| POST /storage/initialize | Explicit destructive opt-in for an unmounted filesystem. See [the guide](readme.md). |
| POST /ota/fw | `update.signed.bin` with `application/octet-stream`, maximum 1 MiB. The signed target, size and release must match this model and a strictly newer release. Accepts the original profile's signing key only. HTTP 200 means staged for reboot. Confirm the new release after restart. |
| POST /reboot | Restart the cube. |

Requests for an unknown operation or outside the active role return 403. Missing or incorrect credentials return 401. Other errors include 400 for invalid data, 404 for missing media, 409 for incompatible state, 413 for a size limit, 422 for rejected content and 507 for a storage error.

## Autonomous applets

Release local.6 advertises `weather_animation: true` in display state. With a running weather applet, `applet.animating` indicates whether motion is enabled and `applet.frames` counts icon frames drawn since activation or boot. The `updates` counter still counts successful forecast fetches. A nonnegative `art` position enables local playback by default. Keep the 102-pixel icon band clear of text. Layouts with overlapping row bounds retain a still image. Stopping the schedule freezes the displayed frame.

On local.5+, read `providers` from `GET /display/state`. Each supported provider fixes the endpoint, schema and authentication in the signed firmware. A new layout can select existing outputs using data alone. For Home Assistant, a service on the HA host can also push scenes with the existing display role, keeping HA credentials off the cube.

Only an admin on the paired network can activate a device schedule. The following example uses public sample coordinates. Send compact JSON to `POST /applet` and review the [network requirements](readme.md#optional-autonomous-weather) before enabling.

```json
{
  "provider":"open-meteo","id":"forecast","city":"SAMPLE","lat":36.6,"lon":-121.89,
  "unit":"F","interval":900,"art":26,"background":"#071c32",
  "rows":[["city",2,6,"#85cdff"],["temp",5,132,"#ffffff"],
          ["condition",2,179,"#ffca79"],["range",2,202,"#d5eaff"],["detail",1,226,"#8de5db"]]
}
```

All ten fields are required. Use a lowercase ID beginning with a letter, followed by lowercase letters, digits or hyphens (32 characters total), a printable ASCII city label of at most 20 characters, geographic coordinates, unit `F` or `C`, and a refresh interval of 900–86400 seconds. Use `art` from 0 to 138 for the top of a centered 144 × 102 pixel icon or −1 for text only. One to six rows select a field (city, temp, condition, range, detail or stamp), maximum scale (1–6), Y position and RGB colour. Leave room for the icon. Use Open-Meteo attribution in the controller and review the provider's terms for your use.

The response confirms queuing. Check `applet.status` in display state for `queued`, `waiting_time`, `updated`, `network_error`, `tls_error` or `data_error`. The object also reports ID, provider, successful updates since activation or boot, seconds to the next attempt, and the most recent observation time and icon index when available. A single active selection survives normal restarts. Early boot failures skip automatic loading. Send `{"enabled":false}` to remove it, leaving the screen unchanged. Selecting a different scene or playing or stopping media cancels the applet. Brightness and status requests preserve it.
