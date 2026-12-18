# AKN ONE Web UI (core) — AKN-0037, ADR-0085

The Web UI is the device's own local HTTP service on its 240×240 softAP, reached from a
phone or PC browser on the operator's authorised lab network. AKN-0037 ships the **core**:
pure HTTP/1.1 server core, the lwIP TCP port, the WPA2-PSK softAP transport, login auth,
and a minimal dashboard. Pages, file listing/download, survey/status actions and live
refresh belong to **AKN-0038** and are not present yet.

Everything is English and every page states `authorised lab only — local network`.

## Architecture

```
components/akn_webui/
  include/web_http_core.h   pure HTTP/1.1 core (no ESP-IDF/lwIP headers, host-tested)
  web_http_core.c           parser, routes, auth/CSRF/lockout, response builder, pages
  include/web_server_core.h pure bounded connection loop (no sockets)
  web_server_core.c         4 client slots, 8 s deadline, request assembly, dispatch
  include/akn_webui_port.h  target-only port API
  port/webui_port.c         the only esp_wifi/esp_netif/lwIP socket caller here
apps/app_webui/             "Web: UI" app (Network row): warning, running screen, BACK stop
apps/app_webui/webui_tick.c 500 ms UI refresh tick while the server runs
```

- **Pure core + thin port (ARCHITECTURE §2).** `web_http_core` and `web_server_core`
  contain no ESP-IDF, lwIP, NVS or socket call; both are host-tested. `webui_port.c` wires
  lwIP BSD sockets (`accept/recv/send/close`), the WPA2-PSK softAP, NVS passphrase storage
  and a FreeRTOS task. `scripts/check_radio_policy.py` pins the Wi-Fi/AP-netif calls and
  the socket primitives to this port; the component's pure cores are checked to stay free
  of ESP/lwIP/NVS headers, radio calls and socket calls.
- **Bounded server loop.** One task (8 KB stack, core 0, 50 ms poll), at most **4
  concurrent clients**, **8 s** per connection from accept to close, **8 KB** request
  buffer per slot (4 × 8 KB in PSRAM with internal-RAM fallback, one 4 KB response buffer
  in PSRAM with fallback). No per-client task and no dynamic allocation after open.
- **Memory.** Request/response buffers are allocated on `akn_webui_open()` and freed on
  `akn_webui_close()`; nothing is allocated at boot.
- **Symmetric lifecycle.** Opening is explicit from the app (never at boot). Close stops
  the task, closes sockets, stops/deinits Wi-Fi, destroys the AP netif and frees buffers;
  idempotent and safe when never opened.

## Transport and credentials

- **SoftAP:** SSID `AKN-ONE`, channel 6, **WPA2-PSK**, max 4 stations, default ESP-IDF AP
  netif address **192.168.4.1/24** with the built-in DHCP server (no captive DNS redirect
  is needed or started). HTTP listens on TCP/80.
- **Passphrase:** 8 characters from the unambiguous alphabet
  `ABCDEFGHJKLMNPQRSTUVWXYZ23456789` (no `I`, `O`, `0`, `1`), generated on first open with
  `esp_fill_random`, stored in NVS namespace `akn_webui`, key `ap_pass`. If NVS is
  unavailable (no partition / erase failure) a RAM-only passphrase is generated for that
  run. It is shown in large unmasked text on the device screen and is **never logged**.
- **Same password for the web login.** The single web login password is the AP WPA2-PSK
  passphrase; it is checked against the value loaded for the AP. No separate default
  password and no hard-coded secret exists.
- **Single radio.** While the Web UI is open the S3's Wi-Fi radio belongs to the softAP.
  The app calls `akn_wifi_stop()` before opening; only one app runs at a time, so evil
  twin, deauth/beacon/PMKID/WPS, raw-L2 and STA/Node ports cannot run concurrently. BLE is
  a separate controller and is unaffected. Both the app warning and the dashboard state
  this rule.

## HTTP contract

Request limits (enforced by `web_http_parse`):

| Limit | Value | Response on violation |
| --- | --- | --- |
| Total request (header block + body) | 8192 bytes | 413 / 431 for oversized header block |
| Header block | 8192 bytes | 431 Request Header Fields Too Large |
| Headers | 16 | 431 Request Header Fields Too Large |
| Body (Content-Length) | 1024 bytes | 413 Payload Too Large |
| Request target | 512 bytes | 400 Bad Request |

Only `HTTP/1.1`, `GET` and `POST` are accepted; other well-formed methods route to 405;
malformed request lines, bad headers, duplicate/conflicting `Content-Length`,
`Transfer-Encoding` and bad percent escapes are 400. Incomplete requests wait until the
8 s deadline, then the connection is closed silently.

Routes (fixed table, no filesystem paths):

| Method | Path | Behaviour |
| --- | --- | --- |
| GET | `/` | Not logged in → 303 `Location: /login`; logged in → 200 dashboard (firmware version, commit, uptime, free internal heap, board, node status `—`) |
| GET | `/login` | Logged in → 303 `/`; otherwise 200 login form with CSRF token, `akncsrf` cookie |
| POST | `/login` | CSRF-required single-password login; success → 303 `/` + `aknweb` session cookie |

404 Not Found and 405 Method Not Allowed (with `Allow`) are HTML error pages carrying the
lab warning. Every response includes:

- `Cache-Control: no-store`
- `X-Content-Type-Options: nosniff`
- `X-Frame-Options: DENY`
- `Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'` (inline CSS
  only; no JavaScript, no images, no external origins)
- `Content-Type: text/html; charset=utf-8`, `Content-Length`, `Connection: close`

## Authentication, CSRF and lockout

- **Login flow.** `GET /login` issues an anonymous CSRF token in both the hidden form field
  `_csrf` and the `akncsrf` cookie (`Path=/; HttpOnly; SameSite=Strict`). `POST /login`
  requires both to match the current anonymous token (constant-time compare), otherwise
  403 Forbidden — CSRF failures do not count as password attempts.
- **Session.** A successful password compare (constant-time) generates a 128-bit random
  `aknweb` session token (32 lowercase hex) and session CSRF token, clears the anonymous
  token, and sets `Set-Cookie: aknweb=…; Path=/; HttpOnly; SameSite=Strict`. Session and
  CSRF tokens are never echoed in URLs or logs.
- **Brute-force lockout.** 5 consecutive wrong passwords lock login for **60 s**; the 5th
  wrong password and requests during the lock return **429 Too Many Requests** with
  `Retry-After` (seconds remaining). After the lock expires the counter resets; a correct
  password clears the counter.
- **No secrets in logs.** The port logs only `open ssid=… ap=…`, request count/status,
  and `closed`; the app logs `open/started/stopped/closed` and failure names. Passwords,
  cookies, CSRF tokens and request bodies are never logged.
- **No TLS.** Plain HTTP over the device's WPA2-PSK local AP only; it is a local lab
  interface, not an internet-facing service. No remote access, no STA mode join, no
  cloud/telemetry.

## Fixed pages

- **Login** — title, `authorised lab only — local network`, single password field
  (`maxlength=64`, `type=password`), sign-in button, note that the password is the WPA2-PSK
  passphrase on the device screen; optional error line (`Invalid password.` / lockout).
- **Dashboard** — the same warning, a grid of status cards: Firmware, Commit (short git
  describe suffix when present, e.g. `-gabc1234`, else the version string), Uptime, Free
  heap, Board, Node (empty → `—` in AKN-0037; helper-node status wiring is AKN-0038), plus
  the single-radio note.
- **Errors** — 400/403/404/405/413/429/431/500 pages with the warning and a short English
  reason.
- HTML and JSON escaping helpers (`web_html_escape`, `web_json_escape`) are host-tested;
  dynamic dashboard values are HTML-escaped before insertion.

## App (`apps/app_webui`, id `webui`, title `Web: UI`)

- Category **Network**, priority order: `nettool`, `arpspoof`, `dnsdhcp`, **`webui`**,
  `node` (34 apps total). `caps_required = 0` (the S3's own radio).
- **Warning screen:** `WEB UI`, `authorised lab only`, `Web UI owns the Wi-Fi radio` /
  `while open; other Wi-Fi off` / `local network only`, `OK: start`, `BACK: exit`.
- **Running screen:** `AP up: AKN-ONE`, password in large mono16 text **not masked**,
  `http://192.168.4.1`, `clients N`, `last <code> <age>s` or `last none`, `BACK stops`,
  footer `single radio: AP only` / `local network only`. A 500 ms tick refreshes clients
  and last-request status/age.
- **BACK/OK while running** stops the tick and closes the port, returning to the warning
  screen (a second BACK exits); leaving the app (`on_stop`) always closes the port.
- **No radio/emulator** (open failure): safe `Web UI unavailable` screen
  (`Wi-Fi radio not available`, `emulator/no radio: safe`, `BACK exits`), nothing started.

## Emulator research note

esp-emu 1.5 includes a `user-net` mode (its host log shows `host::net_user` and a hint to
add `net=192.168.4.0/24`), but the repository harness (`scripts/test_emu.py` /
`scripts/test_emu.sh`) does not pass a `--net` option or bridge host TCP into the emulated
lwIP/softAP. AKN-0037 therefore validates the server with:

1. host unit tests against `web_http_core` (parser/limits/routes/auth/CSRF/lockout/
   response/escaping/pages),
2. host tests against `web_server_core` with an in-memory bidirectional fake network
   (request written into a connection, response read back; fragmentation, 4-client cap,
   8 s timeout, end-to-end login + dashboard),
3. host UI + narrow tests of the real app (`240×240`), and
4. production/kit/radio builds with the real `webui_port.c` compiling under `-Werror`.

An emulator scenario that drives the emulated softAP/TCP path is deferred to **AKN-0038**
if the harness exposes a host-net bridge; HIL-40 covers phone-to-device verification.

## Ecosystem note

The Web UI is the bridge from the device's screen to a phone/PC browser on the same lab
network: no app install, no account, no cloud. In AKN-0037 it is deliberately a single
password-protected status page (English, no JavaScript, CSP-locked to inline CSS). Later
work (AKN-0038) adds survey triggers, capture/log file listing and download, node status
and bounded actions, plus live updates; every new route must keep the same auth/CSRF,
limits and security headers, must stay local-only, and must not expose Wi-Fi transmit
simultaneously with the AP (single-radio rule; use the C3 node for TX work while the Web
UI owns the S3 radio). Unsupported capabilities (HTTPS, WAN exposure, cloud sync, JS
interpreter, arbitrary file paths) are labelled honestly and stay out of scope.
