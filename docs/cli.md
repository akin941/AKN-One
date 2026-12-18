# AKN ONE Serial CLI — AKN-0039, ADR-0087

The Serial CLI is a line-based, **read-only** text command interface on the ESP32-S3's
**USB-Serial/JTAG** port. It complements the screen UI and gives scripts/automation a stable
plain-text interface: `help`, `info`, `status`, `ls`, `cat`, `survey`, `selftest`, `version`,
`uptime`, `echo` and `reboot confirm`.

It is deliberately **not** a Marauder-style radio console: no command starts Wi-Fi or BLE,
scans, transmits, writes or deletes a file. Radio/attack actions stay on the device UI
(where each has an explicit confirmation, target, duration limit and stop path) or in the
V2 helper-node link. `docs/SECURITY_SCOPE.md` §3.7 records the boundary.

## Connecting

- **Port:** the USB-C connector labelled **USB** on the ESP32-S3 board (the native
  USB-Serial/JTAG peripheral). The **UART** connector (CP2102 / UART0) carries the console
  **log** output and is not the CLI.
- **Baud:** 115200 (USB-Serial/JTAG ignores the rate; tools still ask for one).
- **Device names:** macOS `/dev/cu.usbmodem*`, Linux `/dev/ttyACM*`, Windows `COM*`.
- **Console logs stay on UART0.** `sdkconfig.defaults` uses `CONFIG_ESP_CONSOLE_UART_DEFAULT`
  with `CONFIG_ESP_CONSOLE_SECONDARY_NONE`, so `esp_log` lines are never mixed into the CLI
  port. The driver install prints one log line `cli: serial cli ready (...)` on UART0 at
  boot.
- **No device echo.** The CLI does not echo typed input (clean responses for automation).
  Use a terminal with local echo, for example
  `python -m serial.tools.miniterm /dev/cu.usbmodemXXXX 115200` (echo on by default), or
  enable local echo in your terminal. `screen /dev/cu.usbmodemXXXX 115200` sends keys
  without echoing them locally, so use it for reading output or with a local-echo setup.
- **TinyUSB note.** The `USB: HID` keyboard and the Storage app's USB export use TinyUSB on
  the same native USB connector; while one of those takes the USB port the CLI connection
  drops. The CLI comes back on the next boot/reset when USB-Serial/JTAG owns the port. The
  CLI is passive and always on otherwise (no ownership, no close path, starts at boot).

Terminal setup for scripts (pyserial):

```python
import serial
s = serial.Serial("/dev/cu.usbmodemXXXX", 115200, timeout=2)
s.write(b"status\r\n")
print(s.read(4096).decode("utf-8", "replace"))
```

## Command table

Every command is read-only. Output is line-based; lines end in `\n`. The device sends
frames of at most **256 bytes** and never splits a valid UTF-8 sequence between frames.

| Command | Arguments | Behaviour |
| --- | --- | --- |
| `help` | none | Command list with one-line descriptions. |
| `info` | none | Firmware version, commit, build time, board name, uptime, free/min heap, reset reason. |
| `status` | none | Uptime, heap, storage state/usage and last saved survey summary. |
| `ls [dir]` | none or `captures` / `logs` (trailing `/` accepted) | No argument: available directories and whitelisted file counts. With a directory: whitelisted entries, each `dir/name  <size> bytes`. |
| `cat <file>` | exactly one | Prints a whitelisted record (bare name or `captures/<name>` / `logs/<name>`). Maximum **4096 bytes**; larger files print `file too large (N bytes > 4096)` and no content. Content is printed raw (binary-safe, UTF-8-safe framing) and never logged. |
| `survey` | none | Newest saved survey `logs/wifi_NNNN.txt` as an AP table (SSID, BSSID, channel, RSSI, security label, WPS, PMF) or `no survey data`. |
| `selftest` | none | Read-only summary of registered self-test rows (name, result, evidence, ms). Never runs a check; run the `Self-Test` app to execute them. |
| `version` | none | `akn-one <version>`, commit and build time. |
| `uptime` | none | `uptime: <n> s`. |
| `echo <text>` | one or more (spaces / `'...'` / `"..."`) | Prints the arguments joined by single spaces. |
| `reboot confirm` | exactly `confirm` | Prints `rebooting...` and calls `esp_restart()`. Bare `reboot` or any other argument only prints the confirmation hint and does not restart. |

Errors: unknown command → `unknown command '<x>' — type help`; wrong argument count →
`usage: <command>`; unterminated quote → `syntax error: unterminated quote`; more than 16
tokens → `too many arguments`; input longer than 255 characters → `line too long` (the
line is refused, the next line works).

## Line editing and limits

- Input line buffer ≤ **256 bytes** (255 characters + NUL). CR or LF submits the line;
  backspace (`0x08`/`0x7F`) removes the last character; Ctrl-U (`0x15`) clears the line.
  CRLF works (the LF submits an empty line, which prints nothing). Other control bytes are
  ignored.
- Tokenizer: ASCII spaces/tabs separate tokens, single and double quotes group spaces;
  quoted text is taken literally (no escape sequences). Empty `""` is an empty token.
- Command table is fixed (11 commands, ≤16 tokens); no filesystem path is accepted by
  storage — only path-free record names in the fixed `captures/` and `logs/` directories.
- `survey` reads at most 64 KB of the newest `logs/wifi_NNNN.txt` and reports at most 32 APs.
- `cat` streams through a fixed 512-byte port scratch buffer; the 4096-byte cap is checked
  before any byte is emitted (two-pass read), so an oversized file never leaks a prefix.

## File whitelist (`ls`, `cat`)

The same whitelist as the Web UI (`akn_records`, ADR-0087; `docs/webui.md`):

- `captures/`: `portal_*.txt`, `wps_result_*.txt`, `*.22000`
- `logs/`: `wifi_*.txt`, `uart_*.log`

Names are 1–32 characters of `[A-Za-z0-9._-]`, do not start with `.`, do not end in
`.tmp`, contain no `..`. Slashes, backslashes, spaces, unicode and control bytes are
refused. Anything else is never listed by `ls` and `cat` answers `not allowed: <arg>`;
missing whitelisted files answer `file not found: <arg>`. `cat logs/portal_0001.txt`
(mismatched directory prefix) is refused.

## Output examples

```
> help
commands:
  help               list commands
  info               firmware, board, uptime, heap, reset reason
  status             heap, storage and last survey summary
  ls [dir]           list captures/ or logs/ (whitelisted records)
  cat <file>         print a whitelisted record (max 4096 bytes)
  survey             latest saved survey AP table
  selftest           read-only diagnostics/selftest summary
  version            firmware version, commit and build
  uptime             seconds since boot
  echo <text>        print text
  reboot confirm     restart the device (needs 'confirm')
```

```
> info
firmware: ab4702e
commit: ab4702e
build: Dec 18 2026 12:00:00
board: devkitc1-kit
uptime: 1234 s
heap: 204460 bytes free (min 203756)
reset: poweron
```

```
> status
uptime: 1234 s
heap: 204460 bytes free (min 203756)
storage: mounted (1979/1979 KB free)
last survey: logs/wifi_0041.txt (2 APs)
```

```
> ls
captures/ 3 files
logs/ 2 files

> ls captures
captures/portal_0001.txt  128 bytes
captures/node_pmkid_0001.22000  412 bytes

> cat captures/portal_0001.txt
akn-portal 1
...
```

```
> survey
survey: logs/wifi_0041.txt (2 APs)
SSID                             BSSID              CH RSSI SEC              WPS     PMF
LabNet                           00:11:22:33:44:55   6  -42 WPA2-PSK         enabled capable
(hidden)                         00:11:22:33:44:66  11  -70 unknown          absent  n/a
```

```
> cat ../secret.txt
not allowed: ../secret.txt
> cat missing_portal.txt
not allowed: missing_portal.txt
> cat portal_9999.txt
file not found: portal_9999.txt
> cat big.22000
file too large (5000 bytes > 4096)
```

## Security

- **Read-only by construction.** No CLI command starts Wi-Fi/BLE, scans, transmits, or
  writes/removes/renames storage. `reboot confirm` only calls `esp_restart()` after the
  explicit two-token command.
- **No secrets.** The CLI never reads or displays the Web UI password, NVS values, PINs or
  PSKs; it does not log commands, arguments, file names or file contents. `cat` prints the
  bytes the operator explicitly requested to the same USB port (and nowhere else).
- **Whitelist only.** `ls` filters and `cat` validates through the shared pure
  `akn_record_name_valid()`; files outside the two record directories are unreachable.
  The `akn_storage` API accepts no path separators, so no traversal or symlink can leave
  the fixed directories.
- **Policy and layers.** `akn_cli` is L3: pure `cli_core.c` (no ESP-IDF header, no radio
  call) plus target-only `port/cli_port.c` (the only `usb_serial_jtag_*` caller) and
  `port/cli_services.c` (read-only hooks over `akn_diag`/`akn_storage`/`akn_board`).
  `scripts/check_radio_policy.py` pins USB-Serial/JTAG calls to `cli_port.c` and checks the
  pure core; `scripts/check_layers.py` classifies `akn_cli` and the shared `akn_records`
  helper. `akn_cli` has no radio/TX call anywhere.
- **Physical access model.** The USB port is physically reachable by the operator; the CLI
  has no login because it exposes only the read-only status/survey/whitelisted records the
  device UI already shows and never changes state (except the explicit reboot).

## Architecture

```
components/akn_cli/
  include/akn_cli.h          public start API (boot-automatic, no close)
  include/cli_core.h         pure core: line buffer, tokenizer, command table, writer, io step
  cli_core.c                 pure, ESP-IDF-free, host-tested
  port/cli_port.c            the only usb_serial_jtag_* caller: driver, 4096 B task, IO ops
  port/cli_services.c        target-only hooks: diag/storage/survey/selftest/list/read/reboot
components/akn_records/
  include/akn_records.h      shared pure whitelist + saved-survey types/parser
  record_names.c             whitelist (Web UI wrapper delegates here)
  record_survey.c            saved-survey parser using akn_wifi's pure log parser
```

- `cli_core` is injected with a `cli_services_t` callback table; host tests pass fake I/O
  (`cli_io_step` with a fake transport table) and fake storage/read/survey services. The
  port runs one low-priority task on core 0 (`akn_cli`, 4096 B stack, prio 2) that reads up
  to 128 bytes per 50 ms poll and writes framed responses back through the same table.
- Large CLI state (line buffer, survey table, selftest rows) lives in PSRAM
  (`EXT_RAM_BSS_ATTR`), like the Web UI server state, so the internal-RAM heap floor stays
  above the 200 kB gate.
- `akn_records` was extracted from the Web UI (AKN-0039/ADR-0087): `web_file_name_valid()`
  now delegates to `akn_record_name_valid()`, and `webui_services.c` and
  `cli_services.c` both call `akn_record_survey_read()` so the dashboard card and `survey`
  show the same rows. `akn_records` reuses the pure Wi-Fi survey log/security parsers from
  `akn_wifi` over an allowlisted sideways L3 edge.

## Emulator note

esp-emu 1.5 boots the production firmware and the USB-Serial/JTAG driver install succeeds
(`cli: serial cli ready` appears in the boot log); the CLI task runs and stays idle. The
repository emulator harness (`scripts/test_emu.py` / `test_emu.sh`) does not expose a host
pipe to the emulated USB-Serial/JTAG serial endpoint, so an emulator scenario cannot type
commands or read responses. The Serial CLI is verified with:

1. host unit tests against the pure `cli_core` over fake I/O and fake services (line
   editing, tokenizer, command table, argument rules, whitelist/traversal, 4096-byte cap,
   binary/UTF-8 framing, survey table, selftest, reboot confirmation, too-long line,
   Ctrl-U/backspace, chunked feed and partial writes),
2. host tests against `akn_records` (whitelist + survey parser shared with the Web UI),
3. production/kit builds with the real `cli_port.c` / `cli_services.c` under `-Werror`, and
4. production emulator smoke scenarios (`v0-boot`, `v0-boot-and-menu`, …): boot and menu
   baseline unchanged, heap gates still pass.

HIL-41 covers USB-port verification on the real kit.

## Ecosystem note

The Serial CLI is the text/automation twin of the Web UI: plain text lines, no account, no
network, no browser, one USB cable. It deliberately stays read-only in v1. Radio command
lists (Marauder-style scan/sniff/deauth) are **not** part of it: starting a radio requires
the device UI's explicit confirmation/target/duration/stop flow and the single-radio rule.
Unsupported capabilities (write/delete commands, session/password, radio commands, PCAP
streaming) are labelled honestly and stay out of scope.
