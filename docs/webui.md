# AKN ONE Web UI — AKN-0037 core, AKN-0038 pages, ADR-0085 / ADR-0086

The Web UI is the device's own local HTTP service on its 240×240 softAP, reached from a
phone or PC browser on the operator's authorised lab network. AKN-0037 ships the core
(pure HTTP/1.1 server core, the lwIP TCP port, the WPA2-PSK softAP, login auth and a
minimal dashboard). AKN-0038 extends it with the read-only pages: the dashboard survey
card, the records list, whitelisted file download, the diagnostics/storage summary,
live refresh and sign-out.

Everything is English and every page states `authorised lab only — local network`.
The Web UI is **read-only**: no Wi-Fi transmit action (scan, deauth, beacon, evil twin)
can be started from the browser.

## Architecture

```
components/akn_webui/
  include/web_http_core.h   pure HTTP/1.1 core (no ESP-IDF/lwIP headers, host-tested)
  web_http_core.c           parser, routes, auth/CSRF/lockout, response builder, pages
  include/web_server_core.h pure bounded connection loop (no sockets)
  web_server_core.c         4 client slots, 8 s deadline, request assembly, dispatch
  include/akn_webui_port.h  target-only port API
  port/webui_port.c         the only esp_wifi/esp_netif/lwIP socket caller here
  port/webui_services.c     read-only data hooks: diag/storage summary, last saved
                            survey, whitelisted listing/download (target-only)
apps/app_webui/             "Web: UI" app (Network row): warning, running screen, BACK stop
apps/app_webui/webui_tick.c 500 ms UI refresh tick while the server runs
```

- **Pure core + thin port (ARCHITECTURE §2).** `web_http_core` and `web_server_core`
  contain no ESP-IDF, lwIP, NVS or socket call; both are host-tested. `webui_port.c` wires
  lwIP BSD sockets (`accept/recv/send/close`), the WPA2-PSK softAP, NVS passphrase storage
  and a FreeRTOS task. `webui_services.c` (same component, target-only) reads diagnostics,
  storage, the last saved survey and whitelisted files through the public `akn_diag` /
  `akn_storage` / `akn_wifi` APIs; the pure core sees only callback pointers
  (`web_http_services_t`), so host tests inject fakes. `scripts/check_radio_policy.py`
  pins the Wi-Fi/AP-netif calls and the socket primitives to `webui_port.c`; the
  component's pure cores are checked to stay free of ESP/lwIP/NVS headers, radio calls
  and socket calls. `check_layers.py` allows the sideways L3 edges
  (`akn_webui` → `akn_storage`, `akn_wifi`, `akn_diag`, and `akn_records`) for the
  read-only hooks. Since AKN-0039/ADR-0087 the record whitelist (`web_file_name_valid()`
  delegates to `akn_record_name_valid()`) and the saved-survey parser
  (`akn_record_survey_read()`) live in the shared pure `components/akn_records`, reused by
  the Serial CLI (`docs/cli.md`).
- **Bounded server loop.** One task (8 KB stack, core 0, 50 ms poll), at most **4
  concurrent clients**, **8 s** per connection from accept to close, **8 KB** request
  buffer per slot (4 × 8 KB in PSRAM with internal-RAM fallback) and one response buffer
  of `WEB_HTTP_FILE_MAX + 1024` bytes (256 KB + header reserve) in PSRAM with fallback.
  No per-client task and no dynamic allocation after open. Pages render directly into the
  response buffer behind a 768-byte header reserve, so large survey/file tables need no
  large stack buffers.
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
  this rule. The Web UI therefore cannot trigger a survey scan: the dashboard's
  "Last survey" card reads the newest saved `logs/wifi_NNNN.txt` written by the device
  `WiFi: Survey` app, and shows `No survey data — run WiFi: Survey on the device` when no
  saved survey exists. Helper-node status is not reported while the AP owns the radio
  (the dashboard shows `—` and an honest note).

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
`Transfer-Encoding`, bad percent escapes and decoded NUL bytes (`%00`) are 400. Incomplete
requests wait until the 8 s deadline, then the connection is closed silently.

Routes (fixed table, no filesystem paths):

| Method | Path | Auth | Behaviour |
| --- | --- | --- | --- |
| GET | `/` | session | 303 `/login` when logged out; 200 dashboard: status cards (firmware, commit, uptime, free heap, board, clients, node `—`, last request, storage), optional System diagnostics cards, Last survey card, read-only/single-radio notes, nav + sign-out form, `/app.js` and a `<noscript>` 5 s meta refresh |
| GET | `/login` | none | Logged in → 303 `/`; otherwise 200 login form with CSRF token, `akncsrf` cookie |
| POST | `/login` | CSRF | Single-password login; success → 303 `/` + `aknweb` session cookie |
| POST | `/logout` | session + session CSRF | Clears the session, expires `aknweb` (`Max-Age=0`), 303 `/login`; bad/missing token → 403 |
| GET | `/files` | session | 303 `/login` when logged out; 200 records page listing whitelisted `captures/` and `logs/` entries (directory, name link, size), or an honest `Storage unavailable` / `No saved capture or log files` message |
| GET | `/file?name=<name>` | session | 303 `/login` when logged out; whitelisted name → 200 `application/octet-stream` + `Content-Disposition: attachment`; missing/invalid/non-whitelisted → 404; over 256 KB → 413; storage absent → 503 |
| GET | `/api/status` | session | 401 JSON when logged out (`{"error":"unauthorized"}`); 200 JSON `{uptime_s, heap_free, clients, requests, rejects, last_request:{status, age_s}|null}` |
| GET | `/app.js` | none | 200 external same-origin live-refresh script (`application/javascript`); no secrets, no external origins |

404 Not Found and 405 Method Not Allowed (with `Allow` per path) are HTML error pages
carrying the lab warning. Every response includes:

- `Cache-Control: no-store`
- `X-Content-Type-Options: nosniff`
- `X-Frame-Options: DENY`
- `Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; script-src 'self'; connect-src 'self'`
  (inline CSS, one same-origin script, same-origin status fetch; no inline JavaScript, no
  images, no external origins; ADR-0086)
- `Content-Type`, `Content-Length`, `Connection: close`

## Authentication, CSRF and lockout

- **Login flow.** `GET /login` issues an anonymous CSRF token in both the hidden form field
  `_csrf` and the `akncsrf` cookie (`Path=/; HttpOnly; SameSite=Strict`). `POST /login`
  requires both to match the current anonymous token (constant-time compare), otherwise
  403 Forbidden — CSRF failures do not count as password attempts.
- **Session.** A successful password compare (constant-time) generates a 128-bit random
  `aknweb` session token (32 lowercase hex) and session CSRF token, clears the anonymous
  token, and sets `Set-Cookie: aknweb=…; Path=/; HttpOnly; SameSite=Strict`. Session and
  CSRF tokens are never echoed in URLs or logs. The session CSRF token appears only in the
  hidden `_csrf` field of the dashboard/files sign-out form; `POST /logout` requires it.
- **Brute-force lockout.** 5 consecutive wrong passwords lock login for **60 s**; the 5th
  wrong password and requests during the lock return **429 Too Many Requests** with
  `Retry-After` (seconds remaining). After the lock expires the counter resets; a correct
  password clears the counter.
- **No secrets in logs.** The port logs only `open ssid=… ap=…`, request count/status,
  and `closed`; the app logs `open/started/stopped/closed` and failure names. Passwords,
  cookies, CSRF tokens, request bodies and file contents are never logged.
- **No TLS.** Plain HTTP over the device's WPA2-PSK local AP only; it is a local lab
  interface, not an internet-facing service. No remote access, no STA mode join, no
  cloud/telemetry.

## File listing and download security (AKN-0038, ADR-0086)

- **Whitelist only.** `/files` filters storage entries with `web_file_name_valid()` and
  `/file` validates `name` with the same function before touching storage:
  - `captures/`: `portal_*.txt`, `wps_result_*.txt`, `*.22000`
  - `logs/`: `wifi_*.txt`, `uart_*.log`
  Names are 1–32 characters of `[A-Za-z0-9._-]`, not starting with `.`, not ending in
  `.tmp`, with no `..` substring. Slashes, backslashes, spaces, absolute paths, unicode,
  control bytes, NUL (`%00` is rejected by query decoding), over-long names and anything
  not matching the whitelist are refused (404). Storage keeps files in fixed FAT
  directories and the API accepts no path separators, so no symlink or traversal can leave
  those directories; other folders (`apps/`, `config/`, `scripts/`) and other names are
  never listed or served.
- **Download response.** `Content-Type: application/octet-stream` with
  `Content-Disposition: attachment; filename="<name>"` and `X-Content-Type-Options:
  nosniff`; file bytes are never served as HTML or interpreted, and are never logged.
- **Size bound, no streaming.** One response buffer holds the headers plus at most
  **256 KB** (`WEB_HTTP_FILE_MAX`); a file whose read exceeds the bound returns **413
  Payload Too Large**. `/files` marks entries over the limit. Missing files → 404;
  unmounted/exported storage → 503 on download and an honest message on `/files`.
- **Timestamps.** The storage listing API returns only name and size, so `/files` shows
  the directory, name and size (no fabricated dates).
- **Storage summary.** The dashboard shows the `akn_storage` state (`mounted`, `no card`,
  `exported`, ...) and free/total KB when mounted; the card reports the internal-flash
  fallback honestly as the storage state it is.

## Live refresh (AKN-0038)

- `/app.js` (external, same-origin, loaded with `defer`) polls `/api/status` every 4 s and
  updates the Uptime, Free heap, Clients and Last request card values. It uses only
  `fetch` + `textContent` (no innerHTML, no inline script, no external origins) and stops
  silently on errors.
- Without JavaScript the page still works: a `<noscript>` block adds
  `<meta http-equiv="refresh" content="5">`, so the dashboard reloads every 5 s.
- `/api/status` requires the session cookie; it never exposes filenames, file contents,
  passwords, cookies, tokens or SSIDs.

## Fixed pages

- **Login** — title, `authorised lab only — local network`, single password field
  (`maxlength=64`, `type=password`), sign-in button, note that the password is the WPA2-PSK
  passphrase on the device screen; optional error line (`Invalid password.` / lockout).
- **Dashboard** — the same warning, nav (Status, Files, Sign out), a grid of status cards:
  Firmware, Commit, Uptime, Free heap, Board, Clients, Node (`—` + honest note), Last
  request, Storage (when reported); a System section with CPU load, Heap min, Tasks and
  FPS when `akn_diag` provides a snapshot (omitted otherwise); the Last survey card (table
  of SSID, BSSID, channel, RSSI, security label, WPS and PMF from the newest saved
  `logs/wifi_NNNN.txt`, or `No survey data — run WiFi: Survey on the device`); the
  read-only and single-radio notes.
- **Files** — the same warning and nav, storage state/usage, a table of whitelisted
  records (directory, name link, size), honest empty/unavailable messages, and the
  read-only whitelist note.
- **Errors** — 400/401/403/404/405/413/429/431/500/503 pages with the warning and a short
  English reason.
- HTML and JSON escaping helpers (`web_html_escape`, `web_json_escape`) are host-tested;
  dynamic dashboard, survey and file names are HTML-escaped before insertion.

## App (`apps/app_webui`, id `webui`, title `Web: UI`)

- Category **Network**, priority order: `nettool`, `arpspoof`, `dnsdhcp`, **`webui`**,
  `node` (34 apps total). `caps_required = 0` (the S3's own radio). UI screens are
  unchanged by AKN-0038.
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

## Emulator note

esp-emu 1.5 includes a `user-net` mode (its host log shows `host::net_user` and a hint to
add `net=192.168.4.0/24`), but the repository harness (`scripts/test_emu.py` /
`scripts/test_emu.sh`) does not pass a `--net` option or bridge host TCP into the emulated
lwIP/softAP, so an emulator scenario cannot drive the emulated softAP/HTTP path. Nothing
in the production menu/scenario contracts changed in AKN-0038 (the app's screens are
unchanged, so TOMLs are untouched). The Web UI is verified with:

1. host unit tests against `web_http_core` (parser/limits/routes/auth/CSRF/lockout/
   response/escaping/pages/whitelist/download/live-status/logout),
2. host tests against `web_server_core` with an in-memory bidirectional fake network
   (request written into a connection, response read back; fragmentation, 4-client cap,
   8 s timeout, end-to-end login → dashboard → `/files` → `/file` → logout),
3. host UI + narrow tests of the real app (`240×240`), and
4. production/kit/radio builds with the real `webui_port.c` / `webui_services.c`
   compiling under `-Werror`.

HIL-40 covers phone-to-device verification.

## Ecosystem note

The Web UI is the bridge from the device's screen to a phone/PC browser on the same lab
network: no app install, no account, no cloud. It is deliberately a single
password-protected, read-only status, survey and records interface (English, one
same-origin script, CSP-locked). It cannot start Wi-Fi scans or any attack: while the Web
UI owns the S3 radio, use the device's own Wi-Fi apps before opening it (to survey, save
records) or the C3 node for TX work; saved surveys and capture/log records then appear in
the browser. Unsupported capabilities (HTTPS, WAN exposure, cloud sync, uploads, arbitrary
file paths, browser-initiated radio actions) are labelled honestly and stay out of scope.
