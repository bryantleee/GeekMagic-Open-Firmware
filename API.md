# Cube API v1

The service listens only on TCP 443 with TLS 1.2. Use the certificate and DNS name in the device profile to validate the server, and verify the SHA-256 certificate fingerprint before sending `Authorization: Bearer <token>`. The name identifies the certificate and does not require a DNS lookup. [The controller](scripts/cube.py) connects directly by IPv4 and sets the TLS name separately.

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
| POST /gif/play | `{"name":"ready.gif"}` returns HTTP 202 with status `queued`. |
| POST /gif/stop | Stops any scene and clears the screen. Brightness remains unchanged. |

Text uses printable ASCII with scale 1–6, default 2. Each character occupies 6 × 8 pixels times scale. Rows are horizontally centered. The optional `y` is the top coordinate and defaults to vertical centering. Keep rows within 240 × 240. Colors use six hexadecimal digits after #. Invalid rows leave the current scene intact.

During an HTTPS connection the display holds the last frame and releases decoder memory. Playback restarts at the beginning afterward. A failed decoder open results in `mode: gif_error`. Use event-driven updates instead of repeated polling. A controller can restore the desired scene after a reboot. A Home Assistant integration can render a new JSON scene for a changed sensor without writing to flash.

## Administrator

The admin token also permits display actions in normal operation. The temporary setup network accepts **only** Wi-Fi provisioning and signed firmware uploads, both authenticated as admin.

| Request | Data and result |
|---|---|
| POST /wifi/connect | Setup only. `ssid` (1–32 bytes), `password` (8–63 bytes), optional `ntp` private IPv4 address and `offset` UTC minutes from −720 to 840. Reboots on save. |
| POST /setup | Requests one protected setup window after restart. |
| PUT /gif | Binary `image/gif` body and `X-Filename` header. The device stages the file before renaming. Only upload trusted images. Header and size checks do not guarantee a valid stream. |
| DELETE /gif | JSON `name` field. |
| POST /storage/initialize | Explicit destructive opt-in for an unmounted filesystem. See [the guide](readme.md). |
| POST /ota/fw | Signed binary with `application/octet-stream`. The verification key is fixed by the original profile. Reboots only after accepted update. |
| POST /reboot | Restart the cube. |

Requests for an unknown operation or outside the active role return 403. Missing or incorrect credentials return 401. Other errors include 400 for invalid data, 404 for missing media, 409 for incompatible state, 413 for a size limit, 422 for rejected content and 507 for a storage error.
