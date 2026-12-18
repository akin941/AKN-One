# ARCHITECTURE — AKN ONE firmware

> **Direction note (AKN ONE V1).** This document remains structurally normative, but statements
> such as "receive-only by construction" or "no transmit path" are **superseded for AKN ONE V1's
> attack orientation**. TX capabilities live in their own port components (`wifi_attack`,
> `ble_attack`, NFC Crypto1, network L2) and are always gated by user confirmation, a duration
> limit and a stop path (docs/SECURITY_SCOPE.md §3, docs/V1_PLAN.md). The default board is
> `DEVKITC1_KIT` (ST7789 240×240, RC522, IR, SD optional); the hardware inventory is in
> [Baslangıc.md](Baslangıc.md) §3 and [HARDWARE.md](HARDWARE.md). References to the old
> bring-up folder now point to `docs/archive/legacy-bringup`.

Target: ESP-IDF v6.1, C11, FreeRTOS, ESP32-S3.
This document is normative for the implementation agent. Where it sketches a header,
the sketch is the contract; naming and signatures may be refined but not re-invented.

---

## 1. Principles

1. **Layered, one-directional dependencies.** A layer may depend only on layers below
   it. Violations are build failures, not code-review comments (§10).
2. **Pure core, thin port.** Every non-trivial piece of logic is split into a
   *core* (pure C, no ESP-IDF headers, host-testable) and a *port* (ESP-IDF calls,
   thin enough not to need tests). Host tests target cores.
3. **No simulator conditionals.** Wokwi and real hardware run the same code path.
   Differences are expressed as *board variants* (pin maps, feature flags), never as
   `#ifdef WOKWI` (ADR-0010).
4. **Extensible, not speculative.** Extension points are defined now; implementations
   arrive when a milestone needs them. Empty abstractions are deleted, not kept.
5. **One owner per resource.** Each bus, task and buffer has exactly one owning
   component. Shared access goes through that owner's API.
6. **Errors propagate, they do not print.** Components return `akn_err_t`; only the
   top layer decides what the user sees.

---

## 2. Layer model

```
┌────────────────────────────────────────────────────────────────────┐
│ L5  apps/            gpio · i2c · uart · ir · nfc · subghz · diag  │
├────────────────────────────────────────────────────────────────────┤
│ L4  akn_app  (app manager, registry, lifecycle)                  │
│     akn_ui   (screen stack, list menu, widgets, navigation)      │
├────────────────────────────────────────────────────────────────────┤
│ L3  services:  akn_display · akn_input · akn_buzzer          │
│                akn_storage · akn_settings · akn_module       │
│                akn_power · akn_diag                            │
├────────────────────────────────────────────────────────────────────┤
│ L2  cores (pure C, host-tested):                                   │
│     akn_event · akn_gfx · akn_input_core · akn_ui_model    │
├────────────────────────────────────────────────────────────────────┤
│ L1  akn_hal   (gpio/spi/i2c/pwm/time/task port)                  │
│     akn_log · akn_err · akn_storage_medium (SD port)         │
├────────────────────────────────────────────────────────────────────┤
│ L0  akn_board (pin map, clocks, board_init, capability flags)    │
├────────────────────────────────────────────────────────────────────┤
│     ESP-IDF v6.1 / FreeRTOS / ESP32-S3                             │
└────────────────────────────────────────────────────────────────────┘
```

Rule: L(n) may include headers from L(n-1) … L0 only. L2 cores may include **nothing**
from L1 except `akn_err.h` (header-only, freestanding) — they receive their
dependencies by injection.

`akn_err.h` has no dependencies of its own (not even ESP-IDF) and is available to
**every** layer, including L0 — it is the one universal exception to the rule above,
not an L1-specific one. This is why `akn_board`'s contract below returns
`akn_err_t` despite being listed under L0. `akn_log` is not exempted the same way:
it depends on `esp_log`, and L0 components must not depend on it — `akn_board`
returns `akn_err_t` and logs nothing itself; whatever calls it (currently `main.c`)
decides what to log.

---

## 3. Repository layout

```
akn-one/
├── CMakeLists.txt                  # ESP-IDF project root
├── sdkconfig.defaults              # shared, committed
├── sdkconfig.defaults.esp32s3      # target-specific, committed
├── partitions.csv
├── dependencies.lock               # committed (ADR-0003)
├── diagram.json                    # Wokwi V0 circuit (repo root, ADR-0010)
├── wokwi.toml
├── main/
│   ├── CMakeLists.txt
│   └── akn_main.c                # app_main: board → services → UI task
├── components/
│   ├── akn_err/                  # L1  error codes, header-only
│   ├── akn_log/                  # L1  logging facade
│   ├── akn_board/                # L0  pin map + board_init + caps
│   ├── akn_hal/                  # L1  gpio/spi/pwm/time port
│   ├── akn_event/                # L2  event bus core + port
│   ├── akn_gfx/                  # L2  surfaces, primitives, text
│   ├── akn_input/                # L2 core + L3 service
│   ├── akn_display/              # L3  ILI9341 panel + flush pipeline
│   ├── akn_buzzer/               # L3  LEDC tone sequencer
│   ├── akn_ui/                   # L4  screen stack, list menu
│   └── akn_app/                  # L4  app registry + manager
│   ├── akn_node_proto/           # L1  pure ESP-NOW helper-node protocol v1/v2/v3 (AKN-0029/0031/0036)
│   ├── akn_node_link/            # L3  pure Node Link core + ESP-NOW port (AKN-0030)
│   ├── akn_records/              # L3  pure shared record whitelist + survey parser (AKN-0039)
│   └── akn_cli/                  # L3  pure Serial CLI core + USB-Serial/JTAG port (AKN-0039)
├── apps/                           # L5  one ESP-IDF component per app
│   └── app_about/  app_inputtest/  app_node/ …
├── test/
│   ├── host/                       # standalone CMake + Unity host test project
│   └── scenarios/                  # Wokwi CI automation YAML
├── node/                           # separate ESP-IDF project: ESP32-C3 ESP-NOW helper node
│   ├── CMakeLists.txt              # target esp32c3 guard; EXTRA_COMPONENT_DIRS to pure cores
│   ├── sdkconfig.defaults          # esp32c3, NimBLE observer+broadcaster only, single app partition
│   └── components/akn_node/        # node_radio.c, node_espnow.c, node_ble.c, node_pmkid.c, node_nfc.c, node_ir.c, node_cmd.c, node_main.c, include/node_pins.h
├── scripts/                        # build.sh build_node.sh test_host.sh test_wokwi.sh fmt.sh …
├── tools/                          # font converter, asset packer (host Python)
└── docs/
```

`node/` is a **separate firmware target** (ESP32-C3), not part of the AKN main firmware: its
`CMakeLists.txt` is its own project (built by `scripts/build_node.sh`, output
`node/build/akn-node.bin`) and its own radio policy is enforced by
`scripts/check_node_policy.py` (ADR-0076). It reuses the repository's pure cores
(`components/akn_node_proto` (protocol v1/v2/v3), `components/akn_wifi_attack/dot11_mgmt.c`,
`components/akn_ble_attack/{adv_build,adv_policy,ble_spam_ctrl}.c`,
`components/akn_wifi/{eapol_core,wpa22000,survey,dot11_frame,sec_audit}.c`,
`components/akn_nfc/{rc522,nfc_ident}.c`, `components/akn_ir/{ir_codec,ir_nec,ir_rc5,ir_rc6,ir_sirc,ir_biphase,ir_timing,ir_symbols,ir_tx_guard}.c`,
`components/akn_err`) unchanged; the main build never compiles `node/`. Node BLE (`node/components/akn_node/node_ble.c`,
ADR-0078) is the only NimBLE caller: lazy host init, passive observer scan and non-connectable
broadcaster advertising; central/peripheral/GATT are forbidden and the policy pins
`sdkconfig.defaults` (observer + broadcaster only). The C3 has one 2.4 GHz radio shared by
Wi-Fi and BLE, so Wi-Fi commands and BLE commands are mutually exclusive and the conflicting
request gets `ERROR(BUSY)`. Passive PMKID capture (`node/components/akn_node/node_pmkid.c`,
ADR-0079) uses the shared pure `eapol_core`/`wpa22000` cores over a bounded promiscuous RX
queue in `node_radio.c` (MGMT+DATA+CTRL filter, symmetric start/stop); it is passive only (no
802.11 TX), busy with every other node command, and relays ≤16 findings as ordered
`PMKID_RESULT` fragments plus `PMKID_DONE` counters. Optional C3 backup peripherals
(ADR-0084, AKN-0036) add protocol v3 types 21..25: `node_nfc.c` is the only SPI/GPIO caller
(SPI2 4 MHz RC522 via the pure `rc522`/`nfc_ident` cores, read-only UID/ATQA/SAK/type),
`node_ir.c` is the only RMT caller (capture with the pure IR codecs + bounded raw count, send
1..3 repeats through the pure tx gate), both open lazily (no boot GPIO) with pin numbers only
in `include/node_pins.h`; NFC/IR are serialised with radio commands (`ERROR(BUSY)`) because
the node command loop is single-threaded. In the main firmware the only `esp_now_*` caller is
`components/akn_node_link/port/node_link_port.c` (unassociated `WIFI_MODE_STA`, lazy
open/close, no boot start), driven by the **Node: Link** app (`apps/app_node`, including BLE
scan, BLE adv spam, passive PMKID capture with `.22000` save, and NFC read / IR capture /
IR send); ADR-0077/0078/0079/0084.

Every `components/*` and `apps/*` directory is a standard ESP-IDF component with its
own `CMakeLists.txt` declaring `REQUIRES`/`PRIV_REQUIRES` explicitly. `REQUIRES` is the
enforcement mechanism for §2: a component must not list a higher layer.

---

## 4. Naming & style contract

| Item | Convention | Example |
| --- | --- | --- |
| Component | `akn_<domain>` | `akn_input` |
| Public header | `components/X/include/<component>.h` | `akn_input.h` |
| Public symbol | `<component>_<verb>` | `akn_input_start()` |
| Type | `<component>_<noun>_t` | `akn_input_config_t` |
| Enum value | `AKN_<COMPONENT>_<NAME>` | `AKN_KEY_OK` |
| Private symbol | `static`, file-local, no prefix needed | |
| Core (pure) file | `<component>_core.c/.h` | `akn_input_core.c` |
| Port (IDF) file | `<component>_port.c` | `akn_input_port.c` |

C11, 4-space indent, 100-column soft limit, `snake_case`, braces always. Enforced by
`.clang-format`. No dynamic allocation after init in the render/input path (§8).

---

## 5. Error handling

```c
/* akn_err.h — L1, header-only, no dependencies */
typedef enum {
    AKN_OK = 0,
    AKN_ERR_INVALID_ARG,
    AKN_ERR_NO_MEM,
    AKN_ERR_TIMEOUT,
    AKN_ERR_NOT_FOUND,
    AKN_ERR_NOT_SUPPORTED,
    AKN_ERR_BUSY,
    AKN_ERR_IO,
    AKN_ERR_STATE,
    AKN_ERR_NO_SPACE,   /* storage full (AKN-0203); values are only ever appended */
} akn_err_t;

const char *akn_err_str(akn_err_t err);
```

* Every fallible function returns `akn_err_t`; outputs go through pointer arguments.
* `esp_err_t` never crosses a public AKN header. Ports translate at the boundary
  (`akn_err_from_esp()` lives in `akn_hal`).
* `AKN_CHECK(cond, err)` / `AKN_CHECK_RET(expr)` macros in `akn_err.h`; they log
  through `akn_log` at the *port* layer only.
* Boot-critical failures (display init, board init) call `akn_panic()` which logs,
  emits a buzzer error pattern if available, and reboots after 5 s. It lives in
  `akn_log` (L1) as `akn_panic(const char *what, akn_err_t err)`, logging
  `panic: <what> failed: <error>` (AKN-0015); the buzzer pattern needs a hook once
  `akn_buzzer` exists.

---

## 6. Component contracts

### 6.1 `akn_board` (L0)

Sole source of truth for hardware wiring. Selected by Kconfig:
`AKN_BOARD_DEVKITC1` (default, also used by Wokwi) | `AKN_BOARD_DEVKITC1_KIT` (the
breadboard kit, ADR-0045, HARDWARE §2.5) | `AKN_BOARD_PCB_R1` (later). Each variant is one pin
table (`board_devkitc1.c`, `board_devkitc1_kit.c`); `akn_board_init()` is shared
(`board_init.c`).

```c
typedef struct {
    int      sclk, mosi, miso;          /* shared SPI2 bus */
    int      tft_cs, tft_dc, tft_rst, tft_bl; /* tft_cs -1: panel without CS (mode 3, own bus) */
    int      tft_sclk, tft_mosi;        /* >= 0: the panel's own bus, SPI3_HOST; -1: shares SPI2 */
    int      nfc_spi_cs, nfc_spi_rst;   /* RC522 on the shared SPI2; -1 when absent (ADR-0045) */
    int      key[AKN_KEY_COUNT];      /* UP DOWN LEFT RIGHT OK BACK */
    int      buzzer, led_status;
    int      sd_cs;                     /* -1 when absent */
    int      i2c_sda, i2c_scl;          /* -1 when absent */
    int      ir_tx, ir_rx;              /* RMT TX -> IR LED, RX <- demodulator (V0.3); -1 when absent */
    int      lab_uart_tx, lab_uart_rx;  /* the lab UART pins, always offered to the lab tools (V0.7); -1 */
    int      lab_uart_level_mv;         /* 3300 (AKN_BOARD_LAB_UART_LEVEL_3V3) only: never 5 V (ADR-0055) */
    uint32_t tft_spi_hz;
    akn_board_module_slot_t module[AKN_BOARD_MODULE_SLOTS]; /* cs, irq0, irq1, en, eeprom_addr */
} akn_board_pins_t;

const akn_board_pins_t *akn_board_pins(void);
const char               *akn_board_name(void);
akn_err_t               akn_board_init(void);   /* clocks, SPI2 (+ SPI3 for an own panel bus) + I2C, common GPIO */
akn_err_t               akn_board_heartbeat_start(void); /* status LED, 1 Hz 10 % */
struct i2c_master_bus_t  *akn_board_i2c_bus(void); /* I2C_NUM_0 on I2C_SDA/SCL; NULL if absent (AKN-0402) */

/* pin safety (AKN-0701, ADR-0023 §3): pure, derived from the map above */
typedef enum { AKN_PIN_RESERVED, AKN_PIN_LAB, AKN_PIN_SLOT } akn_pin_class_t;
akn_pin_class_t akn_board_pin_class(int gpio, int *slot);   /* RESERVED for every number not offered */
size_t            akn_board_lab_pins(akn_board_lab_pin_t *out, size_t max); /* the offer table, <= 8 */
bool akn_board_module_has_eeprom(const akn_board_pins_t *pins, int slot); /* 0: no ID EEPROM (kit) */
bool akn_board_nfc_on_i2c(const akn_board_pins_t *pins); /* PN532 on I2C vs RC522 on SPI */
```

**Pin classes (AKN-0701).** `akn_board` is also the one place that says which GPIOs a lab
tool may touch (HARDWARE §2.4). The classification is *derived* from the map: the two
`lab_uart_*` pins are `LAB` (always offered), each module slot's `cs`, `irq0` and `irq1` are
`SLOT` (offered only while that slot reads empty), and every other number, including any number
below 0 or above 48, is `RESERVED`: never offered, in no mode, not even to read. The table is
built from the struct on every call (a changed pin moves its class and nothing else), so no number
is written twice; `akn_board_pin_class_of()` and `akn_board_lab_pins_of()` take a map so the host
tests can change it. `akn_board_validate()` counts the two lab pins for collisions and range.
Names are board-neutral (`LAB_UART_TX`, `MOD0_CS`, `MOD0_IRQ0`, …).

**Board facts for the lab guards (AKN-0019, ADR-0055).** `akn_board_validate()` rejects a map
whose `lab_uart_level_mv` is not `AKN_BOARD_LAB_UART_LEVEL_3V3` with `AKN_ERR_NOT_SUPPORTED`
(the pads are not 5 V tolerant), and the transport's `akn_lab_uart_pins_ok()` repeats the
level check. Two inline helpers, derived from the same map, let lab rules follow the board
without a kit branch: `akn_board_module_has_eeprom()` (false where `eeprom_addr == 0`: the kit
has no module connector, so 0x50/0x51 are ordinary devices) and `akn_board_nfc_on_i2c()` (true
only when I2C pins exist and `nfc_spi_cs < 0`: the default board's PN532; false on the kit,
whose RC522 is on SPI, so 0x24 is not refused). `module_core_tick()` skips probing a slot
wired to address 0.

A board *capability* structure (`has_sdcard`, `has_ir`, `has_nfc`, …) is deliberately
**absent in V0**: nothing would read it. It is introduced by the first milestone that
needs it — V0.2 for the SD card — and generalised into module capability bits at V0.5
(ADR-0009).

A pin value of `-1` means "not present on this board"; services must handle it by
degrading, not by failing the boot.

### 6.2 `akn_hal` (L1)

A deliberately *small* port layer — it exists so L2 cores and host tests can be built
without ESP-IDF, not to abstract all of ESP-IDF. (ADR-0025 generalises this seam into
a board-neutral interface so one firmware's features can follow the board and architecture, with
ESP32-S3 the first port; the seam and capability matrix as built are inventoried in docs/PLATFORM.md. No feature is compiled out per board or per target —
the capability matrix gates it at run time.)

```c
/* time */
uint64_t akn_hal_now_us(void);
void     akn_hal_delay_ms(uint32_t ms);

/* gpio */
akn_err_t akn_hal_gpio_config_input(int pin, bool pullup);
akn_err_t akn_hal_gpio_config_output(int pin, bool initial);
bool        akn_hal_gpio_read(int pin);
void        akn_hal_gpio_write(int pin, bool level);
/* lab pads (AKN-0701): range-checked only; which pins a lab tool may use is akn_board's call */
akn_err_t akn_hal_gpio_config_in(int pin, akn_hal_pull_t pull);   /* input, optional pull, irq off */
akn_err_t akn_hal_gpio_config_out_weak(int pin, bool initial);      /* GPIO_DRIVE_CAP_0, read-back on */
akn_err_t akn_hal_gpio_hiz(int pin);                                /* input, no pull, released */
akn_err_t akn_hal_gpio_drive_weak(int pin);                         /* a pad LEDC drives (AKN-0702) */
akn_err_t akn_hal_gpio_edges(int pin, uint32_t window_us, uint32_t *ts, size_t cap,
                                 size_t *n, uint32_t *seen, bool *first_level); /* timestamped edges (AKN-0703) */
void        akn_hal_gpio_edges_cancel(void);
uint32_t    akn_hal_tick_hz(void);                                    /* the clock the stamps count at */
void        akn_hal_delay_us(uint32_t us);                            /* busy wait, a pulse under 1 ms */

/* pwm (LEDC) */
akn_err_t akn_hal_pwm_init(int pin, uint32_t hz, uint8_t channel);
akn_err_t akn_hal_pwm_set_freq(uint8_t channel, uint32_t hz);
akn_err_t akn_hal_pwm_set_duty_pct(uint8_t channel, uint8_t pct);
akn_err_t akn_hal_pwm_stop(uint8_t channel);   /* idle low; channel 2 is the lab's (AKN-0702) */

/* spi bus ownership: akn_board initialises SPI2; devices attach via esp_lcd /
   spi_bus_add_device in their own port files. akn_hal does not wrap SPI. */
```

Host builds link `akn_hal_host.c`: a fake clock the tests advance explicitly, and a
GPIO array the tests read/write (with the pad calls' mode, pull and drive recorded for inspection). Determinism is the point — host tests never sleep.

### 6.3 `akn_event` (L2 core + L3 port)

The single nervous system of the firmware. One bus, one consumer loop, many producers.

```c
typedef enum {
    AKN_EVT_NONE = 0,
    AKN_EVT_KEY,             /* payload: key */
    AKN_EVT_TICK,            /* periodic, from UI loop */
    AKN_EVT_APP_REQUEST,     /* launch/exit requests */
    AKN_EVT_SYSTEM,          /* low battery, sd inserted, module attached … */
} akn_evt_type_t;

typedef struct {
    akn_evt_type_t type;
    uint64_t         ts_us;
    union {
        struct { uint8_t key; uint8_t action; uint8_t repeat; } key;
        struct { uint32_t id; int32_t arg; }                    app;
        struct { uint32_t id; int32_t arg; }                    system;
    };
} akn_event_t;
```

Core (`akn_event_core.c`, pure): a fixed-capacity SPSC/MPSC ring buffer plus a
subscriber table (`N ≤ 8` handlers, each with a type mask). No allocation, no locking
primitives — locking is injected:

```c
typedef struct { void (*lock)(void *); void (*unlock)(void *); void *ctx; } akn_lock_t;

akn_err_t akn_event_core_init(akn_event_core_t *bus, akn_event_t *storage,
                                  size_t capacity, akn_lock_t lock);
akn_err_t akn_event_core_publish(akn_event_core_t *bus, const akn_event_t *e);
size_t      akn_event_core_dispatch(akn_event_core_t *bus, uint32_t max_events);
akn_err_t akn_event_core_subscribe(akn_event_core_t *bus, uint32_t type_mask,
                                       akn_event_handler_t fn, void *ctx);

typedef void (*akn_event_handler_t)(const akn_event_t *e, void *ctx);
#define AKN_EVT_MASK(type) (UINT32_C(1) << (uint32_t)(type))  /* one bit per type */
typedef struct { uint32_t published, dropped, max_depth; } akn_event_stats_t;
```

Core semantics (AKN-0009; `akn_event_core.h` documents each call in full):

* The lock is never held while a handler runs, so a handler may publish or subscribe
  under a non-recursive mutex.
* `dispatch()` delivers only events queued before it started — a handler's publishes
  wait for the next call, even if they overflow the ring — and returns the number of
  events consumed (an event nobody subscribes to still counts). A nested `dispatch()`
  on the same bus returns 0. A subscriber added during `dispatch()` receives events
  from the next one dequeued. There is no unsubscribe: no V0 consumer needs one.
* `publish()` rejects `AKN_EVT_NONE` and unknown types with `AKN_ERR_INVALID_ARG`;
  a full ring still accepts the new event (`AKN_OK`) and drops the oldest.
* `akn_event_core_t` is caller-allocated; its `stats` field is the only one the owner
  may read (under its lock). `ts_us` is never touched by the core.

Port (`akn_event.c`): one global bus, a FreeRTOS mutex as the injected lock, a
binary semaphore so the UI task can block until something is published, and an ISR-safe
`akn_event_publish_from_isr()` added **only when a producer needs it** (not in V0).
AKN-0010 implements it with static storage and static FreeRTOS objects (no allocation
at all); the core's ring is the only event storage:

```c
akn_err_t akn_event_init(void);                       /* once, from app_main() */
akn_err_t akn_event_publish(const akn_event_t *e);  /* stamps ts_us if 0 */
akn_err_t akn_event_subscribe(uint32_t type_mask, akn_event_handler_t fn, void *ctx);
size_t      akn_event_dispatch(uint32_t max_events);
akn_err_t akn_event_wait(uint32_t timeout_ms);        /* AKN_OK | AKN_ERR_TIMEOUT */
akn_err_t akn_event_stats(akn_event_stats_t *out);  /* snapshot under the mutex */
```

The semaphore only wakes; the ring decides. `wait()` returns `AKN_OK` exactly when the
bus holds an undispatched event (checked before every take, so neither a lost wakeup nor
a stale token after a drained burst is possible) and `AKN_ERR_TIMEOUT` otherwise.
Binary rather than counting because a burst needs one wakeup, not one per event. Any
number of producer tasks; exactly one consumer task (the UI task) calls `wait()` and
`dispatch()`. Task context only — `esp_timer` callbacks qualify only with the default
`ESP_TIMER_TASK` dispatch. Every call returns `AKN_ERR_STATE` before `init()`.

`AKN_EVT_SYSTEM` ids (`system.id`), one table so no two components collide:

| id | Name | Owner | `system.arg` |
| --- | --- | --- | --- |
| 1 | `AKN_SYS_DIAG_SAMPLE` | `akn_diag` (AKN-0109) | — |
| 2 | `AKN_SYS_STORAGE` | `akn_storage` (AKN-0201) | the new `akn_storage_state_t` |
| 3 | `AKN_SYS_SETTING` | `akn_settings` (AKN-0204) | the `akn_setting_t` that changed |
| 4 | `AKN_SYS_IR` | `akn_ir` (AKN-0303) | `AKN_IR_EVT_RX` / `_TX_DONE` / `_TX_FAILED` |
| 5 | `AKN_SYS_NFC` | `akn_nfc` (AKN-0402) | `AKN_NFC_EVT_TAG` / `_LEFT` / `_MODULE` / `_WRITE_DONE` / `_WRITE_FAILED` / `_DUMP_DONE` / `_DUMP_FAILED` |
| 6 | `AKN_SYS_MODULE` | `akn_module` (AKN-0502) | 0: the module table or effective capabilities changed |
| 7 | `AKN_SYS_SUBGHZ` | `akn_subghz` (AKN-0601) | `AKN_SUBGHZ_EVT_MODULE` (AKN-0601), `_RSSI` / `_SCAN_DONE` (AKN-0602), `_CAPTURE` / `_CAPTURE_DONE` (AKN-0603), `_TX_DONE` (6) / `_TX_FAILED` (7) / `_TX_REFUSED` (8) (AKN-0605) |
| 8 | `AKN_SYS_LAB` | `akn_lab` (AKN-0701) | `AKN_LAB_EVT_PINS` (the offer changed or a held pin was withdrawn); later `_MEASURE_DONE` (AKN-0703); `_UART_DATA` (4) and `_UART_ERROR` (5), each at most ten times a second while the UART monitor runs (AKN-0705); `_SPI_DONE` (6), published after each SPI probe transaction that reached the bus (AKN-0706); `_SCAN_DONE` (3) stays reserved, the I²C sweep being a synchronous call (AKN-0704) |
| 9 | `AKN_SYS_SELFTEST` | `akn_diag` (AKN-0707) | `AKN_SELFTEST_EVT_STEP` (1) after each recorded result, `_DONE` (2) once no row is left `not run`; clearing a row publishes nothing |

Overflow policy: the ring drops the **oldest** event and increments
`akn_event_stats_t.dropped`, which diagnostics surfaces. Dropping input silently is
a bug we must be able to see.

### 6.4 `akn_gfx` (L2, pure)

No hardware knowledge whatsoever. Draws into a caller-provided RGB565 buffer.

```c
typedef struct { int16_t x, y, w, h; } gfx_rect_t;

typedef struct {
    uint16_t  *pixels;      /* RGB565, native-endian — the panel swap is akn_display's */
    int16_t    w, h;        /* buffer dimensions */
    int16_t    origin_x, origin_y;  /* where this buffer maps on the logical screen */
    gfx_rect_t clip;
} gfx_surface_t;

void gfx_surface_init(gfx_surface_t *s, uint16_t *pixels, int16_t w, int16_t h,
                      int16_t origin_x, int16_t origin_y);   /* clip = its own area */
void gfx_fill(gfx_surface_t *s, gfx_rect_t r, uint16_t colour);
void gfx_rect(gfx_surface_t *s, gfx_rect_t r, uint16_t colour);
void gfx_hline(gfx_surface_t *s, int16_t x, int16_t y, int16_t w, uint16_t colour);
void gfx_vline(gfx_surface_t *s, int16_t x, int16_t y, int16_t h, uint16_t colour);
void gfx_blit_1bpp(gfx_surface_t *s, int16_t x, int16_t y, const uint8_t *bits,
                   int16_t w, int16_t h, uint16_t fg, uint16_t bg, bool transparent);

int16_t gfx_text(gfx_surface_t *s, const gfx_font_t *f, int16_t x, int16_t y,
                 const char *utf8, uint16_t fg, uint16_t bg, bool transparent);
int16_t gfx_text_width(const gfx_font_t *f, const char *utf8);
```

Refinements fixed by AKN-0013: `clip` is in logical coordinates and drawing is limited to
`clip ∩ the buffer's logical area`, computed by one shared helper (`gfx_clip()`,
component-private) in 32-bit arithmetic; `w`/`h` ≤ 0 draws nothing; `gfx_rect` is a 1 px
outline; `gfx_blit_1bpp` bits are row-major, rows padded to a byte, MSB = leftmost pixel.

`origin_x/origin_y` is what makes band rendering transparent to callers: a screen draws
in *logical screen coordinates* and the surface translates. Drawing entirely outside the
band is a cheap clip-reject, not a special case in UI code.

Fonts: 1bpp bitmap fonts generated offline by `tools/fontconv.py` into `.c` arrays
(AKN-0014: `gfx_font.h` holds `gfx_font_t`, `gfx_text()` and `gfx_text_width()`;
`gfx_text()` returns the string's width; each malformed UTF-8 byte draws the fallback;
`gfx_font_mono16` is public-domain X.Org misc-fixed 8x13 in 8x16 cells —
`components/akn_gfx/fonts/README.md`).
Two fonts since AKN-0102, both public-domain X.Org misc-fixed covering U+0020..U+017F
(Latin-1 and Latin Extended-A, so every Turkish letter): `gfx_font_mono16` (8×16) and
`gfx_font_mono10` (6×10, for dense screens). Code points the sources lack (DEL, C1
controls) hold the fallback glyph, so `gfx_font_t` remains one contiguous range and
unmapped code points still draw `?`. Wrapping is pure and host-tested:
`gfx_text_line()` (first line that fits; breaks at spaces and `\n`, hard-breaks an
over-long word, never splits a UTF-8 sequence), `gfx_text_lines()` and
`gfx_text_box()` (top-aligned lines inside a box, clipped to it).

Colour: `GFX_RGB565(r,g,b)` macro. The panel byte order swap belongs to
`akn_display`, not here — `akn_gfx` always stores native-endian RGB565.

### 6.5 `akn_display` (L3)

Owns the panel, the band buffers and the flush pipeline.

```c
akn_err_t akn_display_init(void);
int16_t     akn_display_width(void);
int16_t     akn_display_height(void);

/* Render callback contract: called once per band, with a surface whose origin is set
   to the band's top-left. The callee draws in logical screen coordinates. */
typedef void (*akn_render_fn)(gfx_surface_t *surface, void *ctx);

akn_err_t akn_display_render(gfx_rect_t area, akn_render_fn fn, void *ctx);
akn_err_t akn_display_set_backlight(uint8_t pct);
```

Implementation: `esp_lcd_panel_io_spi` + `esp_lcd_ili9341` (registry component, pinned
`==2.1.0`, fallback `==2.0.2` — ADR-0004), or, with `AKN_DISPLAY_PANEL_ST7789_240` (the
breadboard kit, ADR-0045), ESP-IDF's built-in `esp_lcd_new_panel_st7789`;
SPI2_HOST, or SPI3_HOST when the board gives the panel its own bus (`tft_sclk >= 0`; a panel
without CS runs in SPI mode 3), `esp_lcd_panel_draw_bitmap` per band. The logical size comes
from the panel choice (`AKN_DISPLAY_WIDTH` × `_HEIGHT`: 320×240 default, 240×240 ST7789). Two
DMA-capable band buffers of `AKN_DISPLAY_WIDTH × AKN_DISPLAY_BAND_H` (default 320 × 40 →
25.6 kB each, 51.2 kB total) in internal RAM, ping-ponged so rendering overlaps the DMA
transfer. `akn_display_render()` walks
the requested area band by band; the UI never sees this.

AKN-0016 specifics: the band grid is fixed (rows `[k·BAND_H, (k+1)·BAND_H)`); for each
intersected band the callback's surface covers exactly *area ∩ band* (its origin is
that rectangle's corner) and only those pixels are transferred, so a partial render
touches nothing else. The walk is a pure, host-tested function (`display_bands.c`). The
call returns only after every transfer has completed; a full-screen render logs
`display: full refresh <N> ms` (informational — `docs/measurements.md`).

Constraints this satisfies: band buffers in internal DMA RAM, never PSRAM (ADR-0004/0014;
ADR-0031 enables PSRAM for the radio family only), no 150 kB framebuffer, partial updates
are naturally cheap, and the same code works on any panel size.

Wokwi note: the ILI9341 part ignores RST and backlight. The driver still drives them —
the sim simply does not model them, which is exactly the "no simulator conditionals"
outcome we want.

### 6.6 `akn_input` (L2 core + L3 service)

```c
typedef enum { AKN_KEY_UP, AKN_KEY_DOWN, AKN_KEY_LEFT, AKN_KEY_RIGHT,
               AKN_KEY_OK, AKN_KEY_BACK } akn_key_t;
/* The key count is akn_board.h's AKN_KEY_COUNT (a board fact), not an enum
   member: akn_input.h asserts AKN_KEY_COUNT == AKN_KEY_BACK + 1. */

typedef enum { AKN_KEY_PRESS, AKN_KEY_RELEASE, AKN_KEY_REPEAT,
               AKN_KEY_LONG,  AKN_KEY_SHORT } akn_key_action_t;

/* input_core.h (AKN-0011) */
typedef struct { akn_key_t key; akn_key_action_t action; uint8_t repeat; } input_action_t;
void   input_core_init(input_core_t *c);
size_t input_core_update(input_core_t *c, uint8_t raw_bitmap, uint32_t now_ms,
                         input_action_t *out, size_t max_out);   /* INPUT_CORE_MAX_ACTIONS */
```

Core: a per-key state machine fed by `(raw_bitmap, now_ms)`, emitting actions into a
caller-supplied output array. Fully deterministic, fully host-tested. Timings are
measured from the debounced edge (when `PRESS` is emitted); a gap between updates never
bursts missed repeats, and a release seen after 500 ms without `LONG` yields `LONG` then
`RELEASE`, never `SHORT`:

* debounce: 20 ms stable-state filter
* `SHORT` on release before 500 ms; `LONG` at 500 ms held (emitted once)
* `REPEAT` every 120 ms after a 400 ms hold, for UP/DOWN/LEFT/RIGHT only
* simultaneous keys are independent — except the OK+BACK **chord** (AKN-0106): when
  both are debounced-pressed the core emits one `AKN_KEY_CHORD` (key = OK) and
  suppresses SHORT and LONG for both keys until both are released. It is reserved for a
  future soft reset; `akn_ui` consumes it (`ui: chord reserved`).

The timings are injected (`input_core_init(c, &timing)`, NULL = the defaults above,
invalid combinations rejected), so the core stays Kconfig-free; the service passes
`AKN_INPUT_REPEAT_DELAY_MS` / `_INTERVAL_MS` (Kconfig, ranges 150–1000 / 40–500),
tuned on hardware at V1. Since AKN-0204 the repeat timing is also a setting:
`akn_input_set_timing(delay, interval)` (any task) validates with the core's rule and
hands it to the sampler, which applies it before its next sample through the pure
`input_core_set_timing()` — keys keep their state.

Service: a 5 ms `esp_timer` samples the six GPIOs (active-low, internal pull-up),
runs the core, publishes `AKN_EVT_KEY` events. No ISR, no per-pin interrupts —
polling at 5 ms is cheaper and immune to contact bounce storms.

### 6.6a `akn_buzzer` (L3)

```c
akn_err_t akn_buzzer_init(void);                     /* LEDC channel 0, silent */
akn_err_t akn_buzzer_tone(uint16_t hz, uint16_t ms);
akn_err_t akn_buzzer_play(const akn_buzzer_note_t *notes, size_t count); /* <= 16 */
void        akn_buzzer_stop(void);
void        akn_buzzer_click(void);   /* 20 ms, 2 kHz: menu selection change */
void        akn_buzzer_reject(void);  /* 60 ms, 300 Hz: BACK at root, nothing to select */
akn_err_t akn_buzzer_set_volume(uint8_t level); /* 0 Off .. 3 High = 0/5/15/50 % duty (AKN-0204) */
```

Non-blocking (AKN-0020): a request starts the first note and returns; a one-shot
`esp_timer` steps through the rest; a new request replaces the old. One mutex covers
the sequence, the PWM and the timer; a callback that fired for an older arming is
recognised by its deadline and ignored. Before `init()` every call is a no-op, so
`akn_ui` calls the feedback sounds unconditionally.

### 6.7 `akn_ui` (L4)

A screen stack plus a small widget set. Retained-mode-lite: screens keep their own
state and declare *damage*; the UI loop coalesces damage and issues one
`akn_display_render()` per frame.

```c
typedef struct akn_screen {
    const char *name;
    void (*on_enter)(struct akn_screen *self);
    void (*on_exit) (struct akn_screen *self);
    bool (*on_event)(struct akn_screen *self, const akn_event_t *e); /* true = consumed */
    void (*on_render)(struct akn_screen *self, gfx_surface_t *s);
    void       *state;
    ui_damage_t damage;      /* dirty areas (ui_damage.h); empty = nothing to redraw */
} akn_screen_t;

akn_err_t akn_ui_init(void);
akn_err_t akn_ui_push(akn_screen_t *screen);
akn_err_t akn_ui_pop(void);
void        akn_ui_invalidate(akn_screen_t *s, gfx_rect_t area);
void        akn_ui_tick(void);   /* called by the UI loop: dispatch + render */
```

AKN-0017 specifics: `akn_ui_init()` subscribes the UI to every event type on the
global bus and `akn_ui_tick()` dispatches it, so screens receive events through
`on_event`; an unconsumed BACK **short** press pops (a no-op at the root). A push or pop
redraws the new top screen and the status bar in full; otherwise each tick takes the top
screen's damage plus the status bar's, clears them, and renders each rectangle once.
Screens
draw with their clip limited to the area below the 16 px status bar. The loop body is
`akn_ui_task()` (created by `main`, §7). Since AKN-0103 every colour and layout
constant lives in the public `akn_theme.h`, and screens get their drawing area from
`akn_ui_content_rect()`: apps use theme names, never literal colours, the literal
320/240 or the status-bar height (a test pattern's own colours excepted). A constant
is added with its first user.

AKN-0101 specifics: damage is a set of at most four non-overlapping rectangles
(`ui_damage.h`, pure, host-tested). An invalidation merges with every stored rect it
overlaps or shares an edge with, cascading; a distant one is kept apart (a menu wrap
repaints two rows, not the list between them); a fifth distinct rect merges the pair
whose union adds the least area. `akn_ui_stats()` reports frames, render calls,
overruns (a rendering tick over `1 000 000 / AKN_UI_TARGET_FPS` µs, dispatch
included), render errors and the last/longest frame time; the UI task is the only
writer and every counter is a C11 atomic, so any task may read them. Overruns are
reported in simulation and gated only on hardware (ADR-0011).

AKN-0105 specifics: a screen may be an **overlay** (`akn_screen_t.overlay`): each band
renders the screen beneath it and then the overlay, both clipped to the content area;
the status bar keeps the beneath screen's title; events go to the overlay only; an
overlay is never pushed onto another overlay (BUSY) or as the root. The modal dialog
(`ui_dialog.h`: `akn_ui_dialog_confirm()` / `akn_ui_dialog_alert()`) is one static
overlay: a 280 px box centred in the content area (`ui_dialog_layout.c`, pure), title,
message wrapped to at most four lines, key hint; title and message are copied. OK
confirms, BACK cancels, other keys are consumed, and an OK/BACK counts only if its PRESS
arrived while the dialog was open — no timeout, no default-OK. `done` runs after the
pop, so it may open another dialog; a dialog removed any other way reports CANCEL. Logs
`dialog: open "<title>"`, `dialog: ok`, `dialog: cancel`. It is the transmit
confirmation of the radio milestones (docs/SECURITY_SCOPE.md §4.2).

Widgets in V0: **status bar** (title; since AKN-0202 an 8×10 storage glyph at the right
end, `akn_ui_status_set_storage()` — none, absent, mounted, error, ejected — set by the
composition root, repainting only its own rectangle; battery and clock arrive with their
tasks) and
**list menu** (`ui_menu_t` in `ui_menu.h`: items, scroll window, selection,
wrap-around; since AKN-0107 also category header rows (a generic widget feature; the
launcher itself moved to two levels in AKN-0026) and 16×16 icons; since AKN-0205 an
optional right-aligned value column (`value`) and LEFT/RIGHT `adjust` hook — menus without
them render exactly as before). The menu
*model* (selection movement, scroll window arithmetic, paging) lives in `ui_menu_model.c` as pure code with host tests; the
rendering lives beside it (`ui_menu.c`) and is verified visually in Wokwi.

AKN-0018 specifics: 24 px rows (nine below the status bar), the selection inverted,
disabled items dimmed and skipped, a 4 px scroll indicator at the right while the list
overflows, `(empty)` for a list with no items. UP/DOWN act on press and repeat with
wrap; LEFT/RIGHT page one window, clamped at the ends; OK (short) activates. A move
between visible rows invalidates exactly those two rows (adjacent rows merge into one
rect, distant ones stay two since AKN-0101); a move that scrolls the window or pages
invalidates the list.
Each change logs `menu: sel=<n> "<label>"` (INFO; the 0-based row index, header rows
included). With the two-level launcher the top list logs category rows such as
`sel=0 "WiFi (6)"` and the category list logs app rows such as `sel=4 "WiFi: Survey"`
(AKN-0026).

AKN-0107 specifics: an item may be a **header** (`ui_menu_item_t.header`): drawn in
`AKN_THEME_ACCENT`, never selected or activated, skipped by moves and paging like a
disabled item. When the selection lands on the window's first row and the row above
it is not selectable, the window scrolls up one more so that header stays in view (a
window of two rows or more; pure, in `ui_menu_model.c`). An item may carry a 16×16
1bpp **icon** (`gfx_blit_1bpp()` layout); when any item has one, icons sit at the text
inset and every label shifts right past them (`AKN_THEME_ICON_GAP`). `disabled`
stays a generic rendering state: nothing sets it from hardware before V0.5.
`akn_app_t.icon` feeds the launcher.

AKN-1602 specifics (the breadboard kit's 240x240 panel, ADR-0045): the height stays 240, so
the status bar, the nine-row list and every vertical layout are unchanged; only the width
narrows, from 40 to 30 cells of the 8-px font. Layouts take the width from
`akn_ui_content_rect()` / `akn_display_width()`, never 320, and a screen that sizes text
asks `akn_ui_text_cols(cell_w, list)`: the cells between the two `AKN_THEME_TEXT_X` insets,
less the scroll bar with `list` (mono16: 38/37 at 320 px, 28/27 at 240; mono10: 50 at 320, 37
at 240). The list menu gives the row to the value: a label that would run into its value, or
touch it, keeps its whole glyphs up to one cell before the value, and a value wider than the
row starts at the label inset. The dialog keeps its 280 px box where it fits with an 8 px
margin each side; on a narrower content area the box is inset by that margin and shows up to
seven message lines (`ui_dialog_layout_panel()`). Where a value would not fit 27 cells, an app
shortens its wording rather than lose a digit, with a `NOTE:` at the site (I2C hints, notes
and dumps of eight bytes a row; SPI and I2C result rows packed hex; GPIO's short measurement;
the UART monitor's 12-byte hex and 37-character ASCII rows; Sub-GHz decodes twelve digits a row;
an NFC record carried on into an indented second row; Self-Test's short summary and wrapped
questions; the Storage, Modules, Diagnostics, Display Test, About and HID texts). At 320 px
every screen draws exactly as before: the 320-px pins are unchanged. The host suites
`test_ui_narrow*.c` run the same screens on a 240-px fake panel (`ui_port_set_width()`,
`ui_port_narrow.h`): nothing is drawn right of the panel, each value-carrying text is compared
glyph for glyph where the layout puts it, and the lists keep their nine rows and selection.

Navigation contract, global and non-negotiable:

| Key | Meaning |
| --- | --- |
| UP / DOWN | Move selection / adjust value |
| LEFT / RIGHT | Page, or adjust coarse value; app-defined |
| OK | Activate / confirm / enter |
| BACK | Leave screen; at root, no-op with a short buzz |
| BACK long-press | Force-return to root menu from anywhere (`akn_ui_pop_to_root()`, AKN-0106); at the root a reject buzz |
| OK + BACK together | Reserved chord (future soft reset); no screen ever receives it |

### 6.8 `akn_app` (L4)

```c
typedef struct {
    const char *id;              /* "about", "i2c_scan" — stable, used in settings */
    const char *title;           /* menu label */
    const char *category;        /* "System", "Tools", "WiFi" — menu grouping */
    akn_err_t (*on_start)(void **state);
    void        (*on_stop)(void *state);
    akn_screen_t *(*screen)(void *state);
} akn_app_t;

const akn_app_t *akn_app_find(const char *id);
size_t             akn_app_list(const akn_app_t **out, size_t max);
akn_err_t        akn_app_launch(const char *id);
void               akn_app_stop_current(void);
```

**Registration is explicit and static** (ADR-0009), and the array lives at the
composition root (ADR-0016): each app component exposes one `extern const akn_app_t
app_<name>;`, declared in `main/app_registry.h`, and `main/app_registry.c` holds the
single array, which `app_main()` hands to `akn_app_init(akn_apps, akn_apps_count)`:

```c
const akn_app_t *const akn_apps[] = {
    &app_about, &app_inputtest, &app_displaytest, &app_buzzertest, &app_hello,
};
```

Adding an app is one new directory plus one declaration and one array line in
`main/app_registry.{h,c}` — nothing under `components/`. No linker sections, no
section walking, nothing that can silently vanish under `--gc-sections`. The registry is
the only shared file an app author touches, and it is logged at boot so the list is
always observable.

Link-time section registration remains a *documented future option* — the
`akn_app_find/list/launch` API is deliberately unchanged by such a migration — but it
is not V0's problem (ADR-0009 revisit trigger: ~15 apps, or apps living outside this
repository).

AKN-0019 specifics: `akn_app_init()` logs `app: registry n=<N> <id>,…` (registry
order), builds the launcher — the root `ui_menu_t`, "AKN ONE": since AKN-0026 a
two-level plain list. The top level has one row per category with at least one available
app, in the fixed V1 order **WiFi, Bluetooth, NFC/RFID, Infrared, Network, System, Tools,
Developer** (unknown categories follow in registry first-appearance order; AKN-0020),
labelled with the available-app count (`WiFi (6)`). OK pushes a reusable category
`ui_menu_t` titled with the category name; its rows are that category's apps in the fixed
id priority order: WiFi (deauth, beacon, eviltwin, pmkid, wifi), Bluetooth (ble), NFC/RFID
(nfc, lf), Infrared (ir), Network (nettool), System (storage, settings, diagnostics,
modules, hid, fwupdate, selftest, about), Tools (crypto, subghz, uart, i2c, spi, gpio) and
Developer (alphabetical: App Test, Buzzer Test, Display Test, Hello, Input Test). Unknown
ids follow known ones alphabetically; equal keys keep registry order
(`app_catalog_sort()`, `app_catalog_categories()`, `app_catalog_in_category()`, pure and
host-tested; AKN-0107, AKN-0026). Empty categories are hidden, unavailable apps are dimmed,
and only available apps count. BACK returns to the top list with that category selected;
leaving an app returns to the category list with that app selected (restored with
`ui_menu_select()`); BACK on the top list is the root no-op. The last used category is kept
in RAM and boot selects row 0. Pushes it. `akn_app_launch()`
runs `on_start`, pushes the app's screen and logs `app: start <id>`; popping that screen
(BACK) calls `on_stop` and logs `app: stop <id>` — the manager chains onto the screen's
`on_exit` for the duration. A failing `on_start` (or a NULL screen) logs
`app: start <id> failed: <err>` and the launcher stays; it never panics. One app at a
time, one screen per app in V0.

**Capability gating is not part of V0.** `caps_required`, capability bits and
disabled-because-hardware-is-absent menu items arrive at V0.5 together with
`akn_module` and the hardware they describe. V0 lists the apps that exist and
launches them.
They now exist: see §6.9f (AKN-0502, AKN-0505).

AKN-0108 specifics — **worker, join contract, fault containment.** An app may start one
background worker, `akn_app_worker_start(fn, ctx)`: a FreeRTOS task in a static slot
(`AKN_APP_WORKER_STACK` 4096 B, priority `AKN_APP_WORKER_PRIO` 4 — below the UI —
pinned to core 0), no allocation. It reports to its app through the bus
(`AKN_EVT_APP_REQUEST`, `app.id = AKN_APP_REQ_NOTIFY`) and polls
`akn_app_worker_should_stop()`. Stopping the app — BACK, long-BACK or a fault — sets
the stop flag and joins the worker **before** `on_stop` (`app: worker <id> joined`);
after `AKN_APP_WORKER_JOIN_MS` (1000) it is deleted anyway (`app: worker <id> join
timeout`, counted) and `on_stop` still runs. The wrapper suspends itself after `fn`
returns and the joiner deletes only a suspended (or, on timeout, a deleted-and-reaped)
task, so the static slot is never reused while FreeRTOS owns it. A worker that has
returned while its app still runs is reaped by the next `akn_app_worker_start()`, so an
app may run several workers in turn (AKN-0203). `akn_app_fail(err)`
(UI task or worker) records the error with the current launch generation and publishes
`AKN_APP_REQ_FAIL`; `akn_app` subscribes to `AKN_EVT_APP_REQUEST` and, on the UI
task, a report of the running generation logs `app: fault <id>: <err>`, unwinds with
`akn_ui_pop_to_root()` and shows an "App stopped" alert; a stale report is ignored
(pure `app_fault_accept()`). Containment covers reported errors, not CPU exceptions.

Execution model: **cooperative, single task**. Apps run inside the UI task through their
screen callbacks. An app that needs a worker (Sub-GHz receive loop, SD write) creates
its own FreeRTOS task in `on_start` and communicates via the event bus; `on_stop` must
join it. No preemptive app scheduling, no app sandbox — this is a single-user tool, and
the complexity is not earned.

### 6.9a `akn_diag` (L3, AKN-0109)

```c
akn_err_t akn_diag_init(akn_diag_ui_fn ui_source);       /* 1 s esp_timer sampler */
akn_err_t akn_diag_snapshot(akn_diag_snapshot_t *out);   /* any task */
size_t      akn_diag_tasks(akn_diag_task_t *out, size_t max);
```

Heap (free, minimum ever, largest block), FPS × 10 over the last window, the UI's frame
/ overrun / render-error counts and worker join timeouts, event published / dropped /
peak depth, uptime, every task's stack high-water mark
(`uxTaskGetSystemState`, `CONFIG_FREERTOS_USE_TRACE_FACILITY`), and since AKN-0018 CPU
load/idle over the 1 s window from FreeRTOS run-time statistics
(`CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS`, pure `diag_cpu_load_pct`), RAM/heap/PSRAM
totals, flash total and running-app size (via `akn_fwupdate_running_slot`, same-layer edge),
task count, log-ring lines/bytes/capacity (`akn_log_ring_info`) and the firmware version.
The monitor UI formats these in the pure `sysmon_view.c` (System/Tasks pages, limits/refresh
rows). L3 cannot read the L4
counters, so `main` injects a `ui_source` adapter over `akn_ui_stats()` and
`akn_app_worker_join_timeouts()`. `akn_diag_init()` takes a silent first sample (the
snapshot is valid at once, but it is taken inside `app_main`, before the main task has
freed its stack, so its heap figure is not logged). After each timer sample it publishes
`AKN_EVT_SYSTEM` `AKN_SYS_DIAG_SAMPLE` (the Diagnostics app refreshes on it) and, at
the first one and then every `AKN_DIAG_LOG_PERIOD_S` (10), logs `diag: heap=<n>
min=<n> fps=<n.n> drops=<n> overruns=<n>`. The arithmetic and formatting are pure (`diag_core.c`). The
scenario runners gate `drops=0` on every such line; FPS and overruns are reported, never
gated in simulation (ADR-0011). Local only.

**The self-test (AKN-0707, ADR-0023 §8 and its 0707 addendum).** `akn_diag.h` gains a check table, a runner and a result
table; the checks themselves are the composition root's, so `akn_diag` needs no new edge.

```c
typedef enum { ST_NOT_RUN, ST_PASS, ST_FAIL, ST_SKIP, ST_ATTESTED } akn_selftest_result_t;
typedef struct { const char *name; bool attested; akn_selftest_result_t (*run)(char *evidence, size_t cap); } akn_selftest_check_t;
akn_err_t akn_selftest_register(const akn_selftest_check_t *table, size_t n);   /* root, once */
akn_err_t akn_selftest_run(size_t index);       /* one check, on the caller (the app worker) */
void        akn_selftest_report(size_t index, akn_selftest_result_t r, const char *evidence);
size_t      akn_selftest_results(akn_selftest_row_t *out, size_t max);
void        akn_selftest_set_export(akn_selftest_export_fn fn);                   /* root installs the exporter */
akn_err_t akn_selftest_export(char *name, size_t cap, size_t *bytes);             /* the app calls it */
```

* **Files.** `selftest_core.c` (the runner, pure: ordering, a 10 s deadline judged on return, results, the summary, an unknown
  return value is `fail`, a run that never returned is `app_fault` next time, evidence capped at 48 characters without control
  characters) and `selftest_report.c` (the cursor formatter, pure: one line at a time into a sink, at most 16 384 bytes with a
  truncation marker, a log tail of at most 4 096, every control character a `.`) are pure over injected pieces. `selftest_svc.c`
  is the one instance behind the `akn_selftest_*()` calls, with the log lines (`selftest: ram pass 32768 B`, `selftest: summary 7
  pass  3 attested  0 fail  0 skip`) and `AKN_SYS_SELFTEST` events; it needs only the log and the event bus, so the host UI port
  runs it unchanged, and `akn_diag.c` hands it the clock and a mutex. No FreeRTOS task: a check runs on its caller.
* **The checks** (`main/selftest_checks.c`, pure over the table of calls in `main/selftest_env.h`): RAM, Flash, Settings, Storage,
  Module bus, Events and stacks, then Buttons, Display, Buzzer and Status LED, which have no `run`: the Self-Test app observes
  them and reports. The environment table is filled from the real services by `main/selftest_target.c`, called after
  `akn_diag_init()`. The flash group of the table has a size and a read and nothing else, and `scripts/check.sh`
  (`selftest-flash-readonly`) refuses any flash, partition, OTA or NVS write or erase call in a self-test file. The 6 kB of
  scratch the checks and the export need (a 27 kB RAM block at most, a 5.5 kB report) is heap, held only while one runs.
* **The report** (`main/selftest_export.c`): `logs/report_NNNN.txt`, streamed through the formatter into an atomic card file, read
  back and compared (length and CRC-32), never partial and never sent anywhere (SECURITY_SCOPE §2). `akn_log_ring_tail()` gives
  its log tail without consuming the ring the storage service drains.
* **The app** (`apps/app_selftest`, System, launcher row 20): Run all, a summary row, one row per check with its result, Export
  report; the walk screen (Buttons, Display, Buzzer, Status LED) is `selftest_views.c`, pure. Only the app, the root and the
  tests know the check order; the indices the app uses are compared with the root's in `test_selftest_checks`.

### 6.9b `akn_storage` (L3) and `akn_storage_medium` (L1) — AKN-0201, ADR-0018

```c
/* akn_storage.h */
akn_err_t           akn_storage_init(void);      /* starts the storage task, returns at once */
akn_storage_state_t akn_storage_state(void);     /* any task */
akn_err_t           akn_storage_space(akn_medium_space_t *out); /* cached at mount; any task */
akn_err_t           akn_storage_request_eject(void);  /* non-blocking, any task (AKN-0202) */
akn_err_t           akn_storage_request_mount(void);

/* akn_storage_medium.h — the hardware port; only akn_storage calls it, under its mutex */
akn_err_t akn_storage_medium_mount(const char *mount_point, size_t max_files);
void        akn_storage_medium_unmount(void);
akn_err_t akn_storage_medium_probe(void);
akn_err_t akn_storage_medium_present(void);  /* unmounted: card init only (AKN-0202) */
akn_err_t akn_storage_medium_space(akn_medium_space_t *out);
```

States: `NOT_FITTED` (board `sd_cs == -1`), `ABSENT`, `MOUNTED`, `UNUSABLE` (a card
answers but holds no FAT volume — never formatted), `REMOVED` (lost while mounted),
`EJECTED` (AKN-0202). The pure core `storage_core.c` (host-tested, 100 %) decides
every transition: a mount attempt every `AKN_STORAGE_RETRY_MS` while no usable card is
mounted, a CMD13 presence probe every `AKN_STORAGE_PROBE_MS` while mounted, an
immediate probe after an I/O error. There is no card-detect pin (ADR-0018 §5). The
storage task (`akn_storage`, core 0) performs the actions; each state change is
published as `AKN_SYS_STORAGE` and logged once (`storage: no card`, `storage: mounted
<medium> total=<kB> free=<kB>`, `storage: unusable card: <err>`, `storage: card
removed`, `storage: not fitted`); retries that change nothing are silent. The volume is
mounted at `AKN_STORAGE_ROOT` (`/sd`).

**Files (AKN-0203).** `akn_storage_open/read/write/close/discard/remove/list` work
in `/sd/akn/{captures,logs,apps,config,scripts}` (created at every mount, orphaned `*.tmp`
swept: `storage: swept <n> tmp`). Names are 1–32 of `[A-Za-z0-9._-]`, not starting with
`.`, not ending in `.tmp` — no traversal is expressible. At most 4 handles
(`STORAGE_FILE_SLOTS`); `WRITE_ATOMIC` writes `<name>.tmp` and on close fsyncs, removes
the old file and renames (FAT has no atomic rename — ADR-0007). Each call holds the
storage lock for its own duration only, so probes, eject and other writers interleave
with long streams; a handle belongs to one mount generation — removal or eject closes
its descriptor and every later call is `AKN_ERR_IO` (close frees the slot). Errors map
`ENOSPC`→`NO_SPACE`, `ENOENT`→`NOT_FOUND`, `EEXIST`→`STATE`, `EINVAL`→`INVALID_ARG`,
else `IO`; an `IO` while mounted asks the storage task for an immediate probe. They
block on the card: workers or the storage task only, never a UI-task callback. The
engine (`storage_file.c`, `storage_path.c`) takes its I/O table, lock and mount state
by injection: the firmware passes POSIX over VFS/FATFS, host tests the same POSIX table
over a temp directory or a fault-injecting wrapper. Eject is refused while a handle is
open.

**Log file (AKN-0206).** `akn_log_init()` installs an `esp_log_set_vprintf()` hook
that passes every console line through unchanged and copies it (truncated at 160
bytes) into a static ring of `AKN_LOG_RING_BYTES` (4096; 0 = off) under a spinlock —
no allocation, no blocking; whole oldest lines are dropped and counted when it is full
(pure `log_ring.c`). `akn_log_ring_take()` drains it. The storage task, outside its
lock, appends the ring to `logs/akn.log` every `AKN_STORAGE_LOG_FLUSH_MS` while a
card is mounted and before every eject, through the file helpers (open/append/close per
flush, so a removal loses at most one flush), marking losses with `--- <n> log lines
dropped ---`. Before an append would pass `AKN_STORAGE_LOG_FILE_KB` it rotates
(`akn.log` → `akn.1.log` …, at most `AKN_STORAGE_LOG_FILES` files; pure plan in
`log_rotate.c`; a failing step appends instead and retries next flush). The writer
(`storage_log.c`) logs nothing itself; the task announces `storage: logging to
logs/akn.log` once per mount and an eject reports `storage: ejected log=<bytes>`.
Boot lines logged before the mount wait in the ring, so they reach the file.

Eject and mount (AKN-0202) are requests the storage task carries out. Eject unmounts
(`storage: ejected`), bumping the mount generation; it is refused while a file is open
(`storage: eject refused: <n> open`, unchanged state re-published). An ejected card is
never remounted by itself: a presence check (card init, no mount) every retry period
notices it being pulled (→ `ABSENT`), so the next insertion mounts it; `request_mount`
mounts at once. The composition root (`main/storage_ui.c`) maps every state onto the
status-bar glyph and opens the "SD card removed" alert on `MOUNTED → REMOVED` only.

The production medium (`medium_sdspi.c`) attaches the card to `SPI2_HOST` **once** and
keeps it attached (its CS is driven high whenever it is not addressed; `akn_board`
pulls it up before that), and each mount attempt only re-initialises the card
(`sdmmc_card_init`) and mounts its FAT volume (`esp_vfs_fat_register` + `f_mount`). The
emulator storage test image substitutes the whole component (ADR-0018 §3). The emulator
radio test image is a separate image with its own nine substitutions: the Wi-Fi and BLE
transports (ADR-0032), the BLE advertising port (ADR-0053), the BLE GATT client port
(ADR-0062), the Network Toolkit station/socket port (ADR-0065), the raw-L2 net-attack port
(ADR-0071), the Node Link ESP-NOW port (ADR-0077), the WPS air port (ADR-0082) and this
medium substitute, built from the storage image's own source (ADR-0033). The emulator LF test image has three of its own: the LF module transport, and the
module EEPROM transport and this medium built from the storage image's directories (ADR-0035);
each image is checked against its own allowlist.

### 6.9c `akn_settings` (L3) — AKN-0204

```c
akn_err_t akn_settings_init(void);                       /* never fails the boot */
uint8_t     akn_settings_get(akn_setting_t key);         /* any task */
akn_err_t akn_settings_set(akn_setting_t key, uint8_t value); /* UI task */
akn_err_t akn_settings_commit(void);
akn_err_t akn_settings_restore_defaults(void);
```

Four u8 settings in the NVS namespace `akn` — brightness (10–100 step 10, default 100),
volume (0–3, 3), key repeat (Slow / Normal = Kconfig / Fast, 1), log level (Error … Debug,
Info) — plus `schema` = 1. The table, validation and load/commit logic are the pure
`settings_core.c` over an injected store (host-tested against a fake NVS with failure
switches); `akn_settings.c` maps NVS onto it. Load falls back to the default key by key,
rewrites invalid values at the next commit, erases and re-creates a full or outdated NVS
partition (IDF's recovery; NVS holds only settings) and drops to RAM only when the store is
unusable, logging one `settings: loaded … (nvs|defaults|ram)` line. `set` publishes
`AKN_SYS_SETTING` only on a change; nothing reaches flash until `commit` (the Settings
app commits on exit). The composition root (`main/settings_apply.c`) applies every value at
boot and on each change: backlight, buzzer volume, input repeat timing and log level (the
`key` tag stays DEBUG at Info/Debug), logging `settings: applied <name>=<v>`.

### 6.9d `akn_ir` (L3) — AKN-0301…0304, AKN-0015, ADR-0019/0064

```c
akn_err_t akn_ir_init(void);           /* RX/TX channels + IR task; RX stays off */
bool      akn_ir_fitted(void);         /* both directions came up */
bool      akn_ir_rx_available(void);   /* per-direction optional hardware */
bool      akn_ir_tx_available(void);
akn_err_t akn_ir_rx_start(void);       /* receive-first: an app turns RX on */
akn_err_t akn_ir_rx_stop(void);
akn_err_t akn_ir_take(ir_signal_t *out);
akn_err_t akn_ir_transmit(const ir_signal_t *s, uint8_t repeats); /* AKN-0304 */
akn_err_t akn_ir_transmit_stop(void);  /* AKN-0015: abort within one 20 ms slice */
akn_err_t akn_ir_stats(akn_ir_stats_t *out);
```

The pure core (`ir_codec.h`, `ir_raw.h`, `ir_profile.h`, `ir_symbols.c`, `ir_capture.c`;
host-tested) owns every decision; `akn_ir.c` is the RMT port. RX: `rmt_new_rx_channel`
on `IR_RX` at 1 MHz, a 1.25 µs glitch filter and 12 ms of idle ending a frame; the done
callback (ISR) only queues the symbol count; the IR task (`akn_ir`, prio 3, 3 kB,
core 0) converts symbols to timings (level-agnostic: the first level seen is the mark,
so an active-low TSOP output and the emulator's active-high loopback decode alike),
decodes, pushes into a 4-slot ring (drop-oldest, counted), publishes `AKN_SYS_IR` /
`AKN_IR_EVT_RX`, logs `ir: rx <proto> addr=… cmd=…` (or `ir: rx RAW n=…`) and
re-arms. Frames longer than 256 durations are counted as overflows and dropped.

TX (AKN-0304): `rmt_new_tx_channel` on `IR_TX` at 1 MHz with a copy encoder; the
carrier (frequency from the signal, 33 % duty) is applied per transmission. Every
transmission first passes the pure gate `ir_tx_guard.c` — 1…256 durations ending on a
mark, each ≥ 50 µs, 30–60 kHz, ≤ 3 repeats, ≤ 1 s of signal in all, and
`AKN_IR_TX_MIN_INTERVAL_MS` (≥ 1000) since the previous one ended — then is logged
(`ir: tx <proto> addr= cmd= carrier= dur= repeats=`) and sent by the IR task at the
protocol's frame period; `ir: tx done` / `ir: tx failed` and `AKN_SYS_IR`
`TX_DONE`/`TX_FAILED` follow. AKN-0015 adds independent RX/TX init (a missing half logs
`ir: receiver/transmitter not fitted` and leaves that direction `AKN_ERR_NOT_SUPPORTED`;
the module bridge confirms the two capability bits separately) and
`akn_ir_transmit_stop()`: the IR task waits in 20 ms slices, aborts the RMT channel on a
stop request, logs `ir: tx stopped` and publishes `AKN_IR_EVT_TX_STOPPED`. The API has no
repeat-forever and nothing transmits without an app's confirmed action (SECURITY_SCOPE §4).

IR app (AKN-0015): the learn view (`ir_view.c`) starts a listening session with a 15 s
timeout driven by `ir_tick.c` (200 ms `AKN_EVT_TICK`; host tests publish ticks by hand),
cancels/restarts from `Learn`, resets the deadline on every capture and renders protocol/
address/command or `unknown (raw)`; OK opens `ir_detail.c` (protocol/address/command/
carrier/durations and the selectable scrollable mark/space raw timing list). `ir_browse.c`
is the profile manager: valid `.ir` names listed with a Status row, action screen with
Send / Stop TX / Rename / Delete / TX status / Signal, worker-side atomic save-as and
case-insensitive conflict checks, `akn_storage_rename()`/remove, and clear storage
BUSY/exported refusals; `ir_edit.c` is the modal name editor; `ir_send.c` confirms,
guards, stops and reports the result on screen and in the log. The app has
`caps_required = 0` so absent optional hardware is reported inside the screen
(`IR receiver not detected`, `IR transmitter not detected`, `IR HW optional`,
`Flying Fish not IR RX`).

### 6.9e `akn_nfc` (L3) and `akn_nfc_transport` (L1) — AKN-0401…0405, ADR-0020

```c
/* akn_nfc.h */
akn_err_t        akn_nfc_init(void);   /* transport + detection; a missing module is not an error */
akn_nfc_module_t akn_nfc_module(void); /* NOT_FITTED / ABSENT / READY / LOST */
akn_err_t        akn_nfc_start(void);  /* field on, poll (AKN-0403) */
akn_err_t        akn_nfc_stop(void);   /* field off, tag forgotten */
akn_err_t        akn_nfc_take(akn_nfc_read_t *out); /* the present tag's snapshot */
akn_err_t        akn_nfc_write_ndef(const uint8_t *uid, uint8_t uid_len,
                                        const uint8_t *msg, size_t len); /* AKN-0404 */
/* AKN-0013/0014, ADR-0054/ADR-0063: MIFARE Classic on the RC522 path */
bool             akn_nfc_mifare_supported(void);
akn_err_t        akn_nfc_request_mifare_dump(mifare_dump_t *out);
akn_err_t        akn_nfc_mifare_read_block(uint8_t block, uint8_t out[16]);
akn_err_t        akn_nfc_mifare_write_block(uint8_t block, const uint8_t data[16],
                                            bool trailer_armed);
akn_err_t        akn_nfc_mifare_dump_result(void);
akn_err_t        akn_nfc_mifare_read_result(void);
akn_err_t        akn_nfc_mifare_write_result(void);

/* akn_nfc_transport.h — the only code on the bus for NFC */
akn_err_t akn_nfc_transport_open(void);  /* PN532 at 0x24 on akn_board_i2c_bus() */
akn_err_t akn_nfc_transport_write(const uint8_t *buf, size_t len, uint32_t timeout_ms);
akn_err_t akn_nfc_transport_read(uint8_t *buf, size_t len, uint32_t timeout_ms);
akn_err_t akn_nfc_transport_spi_open(void); /* RC522 on SPI2 at nfc_spi_cs (AKN-1603) */
akn_err_t akn_nfc_transport_spi_write(uint8_t reg, const uint8_t *buf, size_t len);
akn_err_t akn_nfc_transport_spi_read(uint8_t reg, uint8_t *buf, size_t len);
```

The pure core owns every decision: `ndef.c` (NDEF, AKN-0401), `pn532_frame.c` (frames,
LCS/DCS) and `pn532.c` (the protocol driver). The driver reaches the chip only through a
`pn532_io_t` it is given, the way the storage engine receives its I/O table. It polls the
I²C status byte, takes the ACK, repeats a command after a NACK, a bad ACK or no ACK
(`PN532_RETRIES`), sends a NACK to get a corrupt response again (`PN532_RESENDS`), aborts
a command whose response never comes with an ACK, and counts all of it in
`pn532_stats_t`. `pn532_detect()` checks for the PN532's IC byte 0x32 and initialises it
with SAMConfiguration normal mode, one passive activation retry, and the field off.

`akn_nfc.c` binds that driver to `akn_nfc_transport` and FreeRTOS time. The
transport maps an address NACK to `AKN_ERR_NOT_FOUND`, which is "no module", and a bus
timeout to `AKN_ERR_TIMEOUT`. Boot logs `nfc: pn532 fw <ver>.<rev>`,
`nfc: no module (<err>)`, `nfc: unexpected chip 0x<ic>` or `nfc: not fitted`, and
carries on either way.

**Polling (AKN-0403).** Init starts the NFC task (`akn_nfc`, prio 3,
4 kB, core 0); every PN532 command after init is the task's. Between `start` and `stop`
the field is on and the task polls every `AKN_NFC_POLL_MS` (250). Otherwise it checks
every `AKN_NFC_IDLE_MS` (2000) whether the reader answers, with the field off
(AKN-0504). The pure poll machine (`nfc_poll.c`) decides each poll's outcome:
- a new UID is a tag, so the pure reader (`nfc_reader.c`) identifies it (`nfc_ident.c`)
  and reads its Type 2 CC and NDEF TLV (`nfc_type2.c`) into the snapshot;
- two empty polls mean it left;
- three transport errors mean the module is lost, and detection is retried every
  second until it is back.

Each is logged (`nfc: tag <tech> uid= atqa= sak=`, `nfc: ndef <n> B` / `nfc: no ndef` /
`nfc: read stopped: <err>`, `nfc: tag left`, `nfc: module lost` / `back`,
`nfc: field on` / `off`) and published as `AKN_SYS_NFC`. A vanished tag never leaves a
half-read snapshot.

**Writing (AKN-0404).** `akn_nfc_write_ndef()` hands the NFC task a message for one
UID; the pure writer (`nfc_writer.c`) carries it out:
- it selects again and refuses another tag;
- it requires a CC with write access and a message that fits;
- it writes the NDEF TLV page by page from page 4, inside the data area only (never
  UID, lock, CC, OTP or configuration pages);
- it reads back and compares.

`WRITE_DONE` / `WRITE_FAILED` follow, then the tag is read again. The NFC app
(`apps/app_nfc`, NFC/RFID, row 9) only calls it after a confirmation that names the UID and
the content.

Host tests inject `test/fake/fake_pn532.c`; the emulator test
image substitutes `akn_nfc_transport` with one built on the same fake
(`check_emu_image.py` allows exactly that and the medium). No production file names the
fake.

**The RC522 frontend (AKN-1603, ADR-0045).** The reader, writer and dump talk to a
frontend (`nfc_frontend.h`, private): `detect`, `field`, `poll` (one 106 kbit/s type A
target → UID/ATQA/SAK), `exchange` (a frame to the selected tag), `release`, plus a `ctx`;
reselect stays generic (poll again, compare the UID). `nfc_frontend_pn532()` wraps the
PN532 driver with exactly the commands the reader issued before (InListPassiveTarget,
InDataExchange, InRelease). `nfc_frontend_rc522()` wraps `rc522.c`, a pure MFRC522 driver
over a register-level io: soft reset and VersionReg (0x91/0x92 genuine, 0x88/0x12/0xB2
clones), WUPA, bit-oriented anticollision and select over cascade levels 1..3 (BCC,
cascade tag 0x88), CRC_A computed in software both ways, the 4-bit ACK/NAK, HLTA, a 25 ms
chip timer for "no answer" and a 50 ms deadline for a chip that never finishes. RF trouble
during a poll is "no tag", as the PN532 reports a failed activation. For MIFARE Classic
(AKN-0013, ADR-0054) `rc522.c` adds `rc522_authenticate()` (MFAuthent 0x0E, 8-byte FIFO
frame, Crypto1 done by the chip; `rc522_auth_result_t` distinguishes OK / FAILED /
NO_ANSWER / ERROR from the transport error), `rc522_deauthenticate()`/`rc522_crypto_on()`
over `Status2Reg.MFCrypto1On`, `rc522_read_block()` (0x30, exactly 16 bytes) and
`rc522_write_block()` (0xA0 two-phase ACK + 16 data bytes). No software Crypto1 exists.
`mifare.c` (pure) owns Classic Mini/1K/4K geometry, block/sector/trailer/group mapping,
access-bit decoding and the datasheet permission tables, the default key dictionary,
dictionary auth/dump with re-selection after a rejected key and abort on removal/timeout,
the trailer-write gate (`trailer_armed`, refused by default) and the `akn-mifare 2` dump
text (`captures/mf_NNNN.mfd`: metadata with monotonic `date uptime`, found keys, per-sector
`ok|fail` and blocks) with its strict incremental parser (`mifare_dump_parse_feed/finish`,
used by the app's worker to read the saved file back and verify it). `akn_nfc` exposes
asynchronous `akn_nfc_request_mifare_dump()`, `akn_nfc_mifare_read_block()`,
`akn_nfc_mifare_write_block(..., trailer_armed)` plus `akn_nfc_mifare_supported()`
(RC522 only; the PN532 path says unsupported) and `MIFARE_DONE/FAILED` events. The NFC app
adds `MIFARE tools` for Classic tags: dictionary dump with storage save + read-back
verification, per-block reads and confirmed writes with a second explicit ARM confirmation
for sector trailers, and `No card emulation (MFRC522)` / `Nested/hardnested: PC only`
notice rows (also on the tag view, which shows inference labels and NDEF capacity/status). `akn_nfc_init()` detects the PN532 first, exactly as before;
only when that is `NOT_FOUND` (or the board has no I²C) and the board wires
`nfc_spi_cs` does it open the SPI port (4 MHz, mode 0, RST pulsed) and try the RC522,
logging `nfc: rc522 version=0x92`. The idle check then reads VersionReg instead of probing
an address. Host tests run the same catalogue, dump, write and vanish flows through it
against `test/fake/fake_rc522.c` (a register model with up to two tags; Type 2 suites
still assert MFAuthent is never sent on that path, and the Classic model counts
`mfauthent_ok/fail`, reads and writes for `test_mifare.c`).
NOTE: the PN532 remains the emulator-verified path — esp-emu models no RC522, and the test
image's substitute transport reports no SPI reader. The RC522 path is host-tested only and
UNVERIFIED on hardware until the kit's bring-up (timing, CollPos with RxAlign, clones,
MFAuthent timing on real Classic cards).

### 6.9f `akn_module` (L3) and `akn_module_transport` (L1) — AKN-0501…0505, ADR-0021

`module_desc.c` and `module_core.c` are pure and host-tested over an injected I/O table.
`akn_module_transport` is read-only by construction: an address-only probe and a
word-address read, with no write call. The `akn_module` task (prio 2, 2.5 kB static,
core 0) polls each slot once a second: at most one probe and one 32-byte read per slot,
each with a 20 ms timeout, so a round is bounded. The table lock is never held across a
bus call. Two failed probes remove a module; a descriptor is accepted after two
identical reads; a known entry survives read errors. Discovery settles at boot in two
synchronous rounds, then logs `module: slot <n> …` per slot.

A descriptor only declares. `akn_module_confirm()` is a driver's word, through the
composition root, and only confirmed, unconflicted, known bits are effective. Changes
publish `AKN_SYS_MODULE`; `main/module_bridge.c` passes them to
`akn_app_set_caps()`, and `akn_app_launch()` refuses an app whose `caps_required`
are missing. Capability bits are in `akn_caps.h`; the format in
[docs/module-format.md](docs/module-format.md).

**Arbitration (AKN-0503).** A driver reaches a slot's chip select and IRQ lines only
through a claim: one owner per slot, a known module that declares those lines, and lines
the board wires. A removal or replacement changes the slot's generation, so every old
lease, and every SPI transfer on it, returns `AKN_ERR_STATE` and nothing reaches the
bus. Module chip selects are pulled up from `akn_board_init()`. Whether two real modules
share SPI cleanly with the panel is ROADMAP V1 exit 11.

**IR and NFC (AKN-0504).** They appear in the table as providers: IR onboard, the PN532
on the bus, each with no EEPROM (ADR-0021 §3). `main/module_bridge.c` carries each
driver's word to `akn_module_confirm()`. The NFC task now always runs: with no app
polling it checks for an address ACK every 2 s, so the capability follows the reader
while idle, with the field off. Protocol, polling, read, write and dump flows are
unchanged. An app open on a lost reader keeps its own lost view and recovers as before.

**Launcher and inspector (AKN-0505).** `akn_app_set_caps()` dims rows whose
`caps_required` are missing and moves a selection off a dimmed row, without a click; with
an app open the move waits until the app leaves. The Modules app (Device) lists every entry and shows one's details read-only, following
`AKN_SYS_MODULE`, so a removed module never leaves stale data on screen.

### 6.9g `akn_subghz` (L3) and `akn_subghz_transport` — AKN-0601, ADR-0022

`cc1101_regs.c`, `cc1101_drv.c` and `subghz_svc.c` are pure and host-tested. The band and
the power cap are constants there, not options: `cc1101_freq_regs()` refuses any frequency
outside 433.05–434.79 MHz (`AKN_ERR_INVALID_ARG`, before a byte is sent), nothing takes a
`PATABLE` argument, and the image written with every configuration is `{0x00, 0x60, 0…}`:
index 0 is the OOK "off" level, index 1 the cap `CC1101_PA_CAP`. The driver runs over an
injected `xfer`, clock and delay; every wait ends at a deadline and after at most 16 polls,
so a chip that never answers gives `AKN_ERR_TIMEOUT`. `cc1101_detect()` reads `PARTNUM`
0x00 and `VERSION` 0x14 or 0x04 and returns what answered either way. `cc1101_strobe()`
refuses `STX` always (the one way into TX is `cc1101_tx_start()`, AKN-0605, below) and `SRX`
before a configuration; `cc1101_configure()` writes
the three frequency registers as one burst, so no half-updated word is ever on the chip, and
reads them back.

`akn_subghz_transport` is the only Sub-GHz code that touches SPI or RMT: `xfer` through
`akn_module_spi` on the claimed lease, and GDO2 → symbols through an RMT receive channel
written like `akn_ir`'s. Pin numbers come from the lease, never from this component.
`tx` (AKN-0605) puts a symbol list on GDO0 and enforces the transmit limits itself
(`akn_subghz_tx_ok()`: 1–2048 symbols, each 1 µs–1 s, at most 2 s in all, a timeout of at most
the signal plus 100 ms), whoever asks. The emulator test image substitutes the component (fourth substitution, ADR-0022 §3) with one
built on `test/fake/fake_cc1101.c`; like production it refuses a stale lease. The component
is class L3 in `check_layers.py`, not L1: it uses `akn_module`'s lease and SPI device,
which sit at L3.

The service (`subghz_svc.c`, task `akn_subghz`, prio 2, 4 kB static stack, core 0) checks
the module table every 250 ms. A known slot that declares `SUBGHZ | MOD_SPI | MOD_IRQ` is
claimed (the claim names the two wiring bits; the radio bit was checked in the table), the
transport is opened on the lease, the chip is reset and identified by its own answer, the
433.92 MHz OOK receive profile is written, and only then does the service report ready and
publish `AKN_SUBGHZ_EVT_MODULE`. `main/module_bridge.c` turns that into
`akn_module_confirm(AKN_CAP_SUBGHZ)`, so a descriptor alone never sets bit 5 and the bit
is exclusive and withheld on a conflict like `NFC`. A ready module is identified again on every round; two
failed checks in a row, a stale lease or a transfer error drop it: transport closed, slot
released, `subghz: module lost` or `subghz: not a cc1101 (…)`, capability withdrawn. A
rejected module is identified again after 2 s, then 4 s, then every 8 s while the same
rejection repeats, and a repeat is not logged again. Logs: `subghz: no module` (once, at the start), `subghz: cc1101 version 0x14`,
`subghz: not a cc1101 (partnum 0x.. version 0x..)`, `subghz: module lost`, `subghz: module
not usable: <error>`. Nothing is allocated after init, and the chip is left in IDLE until an
app asks it to listen or to send one confirmed capture (below).

**RSSI meter and band scan (AKN-0602).** `subghz_rssi.c` (public header, pure) converts the
chip's RSSI byte (dBm = (raw ≥ 128 ? (raw − 256) / 2 : raw / 2) − 74, carried as twice the dBm),
formats levels and frequencies, and holds the scan state machine over an injected probe
(tune, read, delay): 69 channels, 25 kHz apart from 433.075 to 434.775 MHz, one retune, a 1 ms
settle and the maximum of four reads each; the strongest channel wins and a tie goes to the
lowest. `cc1101_tune_rx()` retunes a configured chip (SIDLE, `MARCSTATE` IDLE, the three
frequency registers in one burst, SRX, `MARCSTATE` RX, each wait bounded) and `cc1101_idle()` is
SIDLE plus the wait. The service takes requests — `akn_subghz_meter_start(hz)`,
`akn_subghz_scan_start()`, `akn_subghz_stop()` — that only change state under one mutex
(held by a service step for at most one scan channel or one identification); the task does the
radio's work and sleeps for whatever its step asks (50 ms while metering, 1 ms between scan
channels, 250 ms otherwise). The meter samples every 50 ms and publishes
`AKN_SUBGHZ_EVT_RSSI` only when the level changed; a sweep takes about 70 channels × 2–3 ms
and publishes `AKN_SUBGHZ_EVT_SCAN_DONE` with the peak in `akn_subghz_status()`, after
putting the radio back in IDLE. The radio listens only between a start and the stop, which the
app issues on BACK from a view and on leaving. A measurement that fails is tried again once;
the second failure in a row drops the module like a failed check (transport closed, capability
withdrawn, re-identified with a reset), so a chip that cannot reach IDLE is never trusted
again without a reset. Logs: `subghz: meter 433.920 MHz`, `subghz: rssi -40 dBm` (the meter
logs a level only when it moved by 3 dB or more since the last logged one),
`subghz: peak 433.925 MHz -40 dBm`, `subghz: idle` (once the chip reports IDLE after a
stop). The Sub-GHz app (`apps/app_subghz`, Tools, row 29) is a home list with the two views;
LEFT/RIGHT step the meter 25 kHz inside the band; with no module it shows
`No Sub-GHz module`, and a module lost while open returns it to the home list showing
`Sub-GHz module lost`.

**Raw capture (AKN-0603).** `subghz_raw.c` (public header, pure, no allocation) holds the
capture rules, the `rf` v1 file (docs/subghz-format.md) and the timing histogram.
`subghz_cap_feed()` keeps the symbols GDO2 produced (`subghz_sym_t`, int32 µs, sign = level):
leading silence dropped, same-level neighbours merged, a symbol cut to 1 s, the capture full at
2048 symbols or when the kept symbols span 2 s. The file is written by a cursor-driven
streaming formatter (`subghz_raw_format()`, whole lines into any chunk of at least 200 bytes,
and only for a capture that would read back identically) and read by a byte-fed strict parser
(`subghz_raw_parser_*`, one 160-byte line buffer, any split of the input): no whole-file buffer
exists on either side. The service gained a `CAPTURE` mode over three transport calls
(`rx_start`, `rx_take`, `rx_stop`): `akn_subghz_capture_start(mod, hz, buf, cap)` writes the
OOK or 2-FSK receive profile at 4800 Bd, tunes, starts the receiver, and each round takes at
most 128 symbols (waiting at most 20 ms) into the caller's buffer; `AKN_SUBGHZ_EVT_CAPTURE`
reports progress at most ten times a second and `AKN_SUBGHZ_EVT_CAPTURE_DONE` the end — the
caller's `akn_subghz_capture_finish()`, 2048 symbols or 2 s — after the receiver is stopped
and the radio is back in IDLE (a 2-FSK capture also restores the OOK profile the meter and the
scan expect). The service writes into the buffer only between a start and the end or a stop; the
buffer is the app's (`apps/app_subghz/subghz_files.c` allocates its 8 kB when a capture starts
or a file is opened and frees it when the app stops, so nothing is held while the app is
closed), and the receiver is stopped by any other request, a lost module or a failure (two in a
row drop the module, as for the meter). Save and Saved run on the app worker through a 256-byte
chunk (`captures/rf_NNNN.rf`, atomic), and the capture view shows setup (frequency,
modulation), progress and the histogram (up to eight bins, count and mean µs). Logs:
`subghz: capture start 433.920 MHz ook`, `subghz: capture 192 sym hash 0x78a82ac5`,
`subghzapp: capture <n> sym <µs> us`, `subghzapp: hist 400x92 1200x96 12400x4`,
`subghzapp: saved rf_0001.rf (192 sym) hash 0x…`, `subghzapp: opened rf_0001.rf …`.

**Generic decoders and the analysis view (AKN-0604).** `subghz_decode.c` (public header, pure,
no allocation, no static state) reads a capture as bits by generic PWM, PPM or Manchester
timing and nothing else (ADR-0022 §7): bursts are cut at a low longer than four shortest
clusters, each burst is read by the three demodulators, and it decodes only when exactly one
accepts it with 8–128 bits and every symbol within ±25 % of its cluster; anything else is
"unknown". The result (`subghz_dec_result_t`, 232 bytes, the caller's) holds up to eight distinct
decodes with their repeat counts and measured clusters, and counts of bursts that decoded, did
not, or did not fit. It is display only: it names no protocol, has no device database, and there
is no path from decoded bits back to symbols. The rules, limits and what it cannot read are in
docs/subghz-decode.md; its vectors and the independent Python reference are
`scripts/gen_subghz_vectors.py` (host tests only, `test/fake/fake_subghz_decode_vectors.h`).
The app's Decode row (the finished capture, and the first row of a saved file's view) runs it
once and opens a read-only list: bursts decoded/total, then for each of the first four distinct
decodes its kind, bits, repeats, hex and `short/long µs`. Every row is selectable and none acts
(a menu scrolls only to rows it can select); BACK returns to the capture or the file. Logs:
`subghzapp: decode 4 bursts, 4 decoded, 0 unknown`, `subghzapp: ppm short=400 long=1200 bits=24
hex=5a3cc3 x4` (Manchester `manchester t=500 long=1000 …`, one line per distinct decode).

**Gated replay (AKN-0605, ADR-0022 §6 and its AKN-0605 addendum).** A saved capture can be sent
once, after a confirmation, and only inside limits that are constants in `subghz_txpolicy.c` (pure,
injected clock, 100 % line coverage) — there is no setter, no Kconfig option and no UI path past
them: tune 433.05–434.79 MHz; `PATABLE` `{0x00, 0x60, 0…}`; at most 2048 symbols and 2 s of
signal; at most 360 s on air in any rolling 3600 s and, after a transmission of *d*, an off-time of
9 *d*; one transmission per confirmation. The source is a capture parsed from a saved `rf` file and
nothing else: there is no encoder, no editing, no decoded bits to send, no repeat, loop, sweep or
queue. The checks run four times. (1) The app asks `akn_subghz_tx_check()` when Replay is chosen
and shows the file, frequency, duration, symbols and the duty left; a refusal is an alert. (2) The
dialog's OK calls `akn_subghz_tx_start(raw, name, hash)`, which checks again and refuses unless the
symbols still hash to what was shown (`subghz_raw_hash`), so what is sent is what was confirmed.
(3) The service task checks a third time when it carries the request out; the numbers (span,
count) are recomputed from the symbols each time, never taken from the caller. (4) `cc1101_tx_start()`
re-checks the band from the frequency registers *read back from the chip* and the power table
from `PATABLE` read back (`AKN_ERR_IO` on any difference, so a bit flipped or a chip retuned since
the configuration never reaches STX), and `akn_subghz_transport_tx()` enforces the symbol, duration
and timeout limits itself. Refusal order: no module, busy, band, length, duration, budget, off-time,
then file (not OOK, or not a valid capture).

One request is one attempt: the pending request is consumed before the radio is touched, so no
failure retries it; `akn_subghz_stop()`, any other request or a lost module drops one that has not
started. The attempt is `OOK_TX` profile (the file's rate), the chip read-back, STX, the symbols on
GDO0 with a timeout, then SIDLE and the receive profile back on every outcome; a chip that cannot be
shown to be IDLE again is dropped like any failed module (re-identified with a reset). OOK sends no
carrier while GDO0 is low (`PATABLE[0]` = 0, and the RMT channel ends low and is deleted), so even a
bus that dies mid-send leaves nothing on air once the symbols end. Every attempt that reached the
radio is charged in full (planned ms rounded up; its end is the later of the planned and the real
end), success or failure; refusals are not charged. The ledger holds 192 entries (180 × 2 s fill
the budget), exact up to that many transmissions an hour and conservative beyond it (the two oldest
merge, charged the sum for as long as the later lives); an entry leaves the window exactly 3600 s
after it ended. The ledger is RAM; a boot starts with the longest off-time (18 s) already running,
so a reboot never reopens more than a fresh window and the 10 % bound holds across reboots; it
outlives a lost and returned module (it lives in the service, not the module). Time is a wrapping
`uint32` ms clock: every comparison is a difference and the policy forgets finished waits and old
entries each round. A transmission holds the service mutex for its whole length (at most 2.1 s), so
the app swallows keys while one runs and `stop()` simply waits; the buffer therefore cannot be freed
under it. Logs: `subghz: tx rf_0001.rf 433920000 Hz 192 sym 202 ms`, `subghz: tx failed rf_0001.rf:
<error>`, `subghz: tx refused: <band|length|duration|budget|offtime|file|no module|busy>`,
`subghzapp: confirm …`, `subghzapp: tx cancelled`, `subghzapp: tx confirmed rf_0001.rf`,
`subghzapp: sent rf_0001.rf` (to the console and the log file). The production RMT path (an RMT
transmit channel with a streaming simple encoder, created per transmission on GDO0) is exercised
only on hardware at V1; the host and the test image run the same service and policy over the fake.

### 6.9h `akn_lab` (L3) and `akn_lab_transport` — AKN-0701, ADR-0023

The lab service is the one place that decides which pins a lab tool may touch (SECURITY_SCOPE
§4.6, HARDWARE §2.4). `lab_pins.c` is pure, over an injected I/O table (the module table, the
four pad calls, a microsecond delay, a log): no lock, no allocation, no ESP-IDF header, 100 %
line coverage. `akn_lab.c` binds it to `akn_module_list()`, `akn_lab_transport`, the log and
the event bus under one mutex; it creates no task and subscribes to nothing, so every call runs on
its caller's task and the production firmware gains no FreeRTOS task. The composition root calls
`akn_lab_init()` after `akn_module_init()` (`lab: pins 38 39`) and `akn_lab_refresh()` from
`module_bridge.c` on `AKN_SYS_MODULE`.

**The offer.** A `LAB` pin is always offered; a `SLOT` pin only while its slot reads `ABSENT` (no ID
EEPROM answered: a `GENERIC`, `KNOWN` or `CONFLICT` slot withdraws its pins, and a lease can only
exist on a `KNOWN` slot); everything else never. *Every* call checks the **live** offer first (the
module table as it is, not a cached flag) and then the hold, so a pin is never used in the gap
before a refresh runs: a number the board does not offer returns `AKN_ERR_NOT_SUPPORTED` before
any hardware is touched, an offered pin that is not held `AKN_ERR_STATE`. A held pin that has
stopped being offered is withdrawn by the call that finds it, or by the refresh: driven to hi-Z at
once (releasing is allowed on any classified pin), its owner and arm cleared, and logged as `lab:
pin 40 withdrawn (slot 0)`; the offer is logged again as `lab: pins …` when it changed, and
`AKN_SYS_LAB` / `AKN_LAB_EVT_PINS` is published.

**Drive.** `acquire(pin, owner)` releases the pad to hi-Z before it is held. A write, a PWM or a
pulse needs the **arm**, set by the app after the user pressed OK on a dialog naming the pin and
"connected hardware may be damaged": it is per pin, in RAM, and cleared by release, release-all,
withdrawal and by any failed drive. The pad is driven at the weakest strength and read back after
1 ms: a mismatch (contention) puts the pin in hi-Z, clears the arm, logs `lab: contention pin <n>`
and returns `AKN_ERR_IO`; so does any transport error. `state` finds what a pad is doing by
applying each pull for 2 ms and leaves it an input with no pull.

**The transport** (`akn_lab_transport.h`) is the seam and the fifth and last test-image
substitution: today the pad group (`pad_in`, `pad_out`, `pad_read`, `pad_hiz`) and the PWM and
pulse outputs (`pwm_start`, `pwm_stop`, `pulse`, `pulse_cancel`; AKN-0702); later V0.7 tasks
append edge capture, the shared I²C bus (AKN-0704), the lab UART (AKN-0705) and, later, SPI on a leased slot. It re-checks
the pin on every call (`akn_lab_pad_ok()`: akn_board's class and, for a slot line, the module
table), so no caller can reach a pin the board does not offer even by bypassing the service; the
policy is an inline function in the header, shared by the production transport
(`lab_transport_hal.c`, a thin wrapper over `akn_hal_gpio_*`) and the test one
(`test/emu/storage_image/components/akn_lab_transport`, built on `test/fake/fake_lab.c`: pads with
an external source, wires between pads and faults), so neither can touch what the policy refuses.
Production has no fake mode and no simulator branch.

**PWM, pulse and the GPIO app (AKN-0702).** The service tracks what it did to each held pin
(`akn_lab_info()`: hi-Z, input with a pull, output at a level, PWM at hz and duty) and
`akn_lab_toggle()`, `akn_lab_hiz()`, `akn_lab_pwm_start()/stop()`, `akn_lab_pulse()` and
`akn_lab_pulse_cancel()` join the pad calls. `lab_pwm.c` is the second pure file: the limits
(100 to 40 000 Hz, 0 to 100 %, the six pulse widths), the frequency ladder and the LEDC arithmetic
(10-bit duty on the 80 MHz APB clock, a Q8 divider), swept over every frequency on the host. One
PWM at a time on LEDC channel 2 (the buzzer's channel 0 and the backlight's channel 1 are never
named by the lab); the arm is required; any other mode of the pin, release, withdrawal and failure
stop it first and leave the pad in hi-Z. A pulse drives the idle level (read back), the level for
the width, the idle level again, and restores the mode the pad had; it runs on the app worker, and
its wait is cut short by `akn_lab_pulse_cancel()` (BACK, the screen's `on_exit`, the hot-plug
refresh). `apps/app_gpio` (Tools, row 26; no capability required) is a home
list of the offered pins and a pin view per mode; `gpio_views.c` is its pure row logic (100 %
lines), `app_gpio.c` binds it to the service. Before the first drive of a pin in a session a
confirmation shows the pin, its name and what the pad reads; OK arms the pin, BACK touches nothing.
BACK from a pin, BACK at home and leaving the app release every pin (`lab: released all`). The
test image's transport has the pokes `emu_lab_ext_*`, `emu_lab_wire` and `emu_lab_fault`
(`lab_transport_fake.c`, ADR-0023 addendum 0702).

**Frequency and duty (AKN-0703).** No PCNT and no MCPWM (ADR-0023 §4): the any-edge interrupt of an
input pad stamps every edge with the CPU cycle counter, and `lab_meas.c` (the third pure file,
100 % lines) turns the stamps into a frequency and a duty. `akn_lab_measure(pin, ring, cap, out)`
runs a 20 ms gate that only counts edges (no ring: `cap` 0), sizes the capture window from that
count (`lab_meas_plan()`: about 768 of the 1024 stamps, 10 ms to 4 s, 4 s when nothing came, and
"too fast" at once above 50 kHz + 0.1 %, so a signal far past the range costs 20 ms and no
capture), captures it, and calls `lab_meas_compute()`. The result carries a status and a number
only for `OK`: `TOO_FAST`, `TOO_SLOW` (below 1 Hz or fewer than two rising edges), `NO_SIGNAL` (a
steady line, with its level), `OVERFLOW` (the ring filled: reported, never guessed), `GLITCH` (a
pulse under 1 µs, a zero step included) and `INVALID` (a stamp that goes backwards, a zero clock, a
ring too long). Frequency is `(rising edges − 1)` over the span of the first to the last, duty the
complete high intervals over the complete periods they sit in; steps are unsigned 32-bit
differences, so the counter wrapping inside a window is harmless. The ring belongs to the caller:
the app allocates its 4 kB on the worker for one measurement and frees it before the result is
announced. The interrupt exists for the two windows only, in IRAM, and switches itself off once the
ring is known to have overflowed (or the gate has counted 4 096), so a fast signal cannot hold the
CPU; `akn_hal_gpio_edges()` returns `seen` (counted to cap + 1) instead of a flag. The transport
carries `pad_edges`, `edges_cancel` and `tick_hz` (the guard is the same `akn_lab_pad_ok()`); the
service requires the pin held and in mode IN, publishes `AKN_LAB_EVT_MEASURE_DONE` and logs
`lab: measure 1000.0 Hz duty 25.0 %`. A measurement holds the service's lock like a pulse and is cut
short the same way (BACK, the screen's `on_exit`, the hot-plug refresh: `akn_lab_measure_cancel()`,
no lock). The Measure row of the GPIO app is on the Input view (Mode, Pull, Read, Measure, Pad); its
value is the result line (`1.000 kHz duty 25.0 %`) or the reason there is none. The pad model
(`fake_lab_pad_edges()`) synthesises the stamps of an external source or a wire at 240 MHz, with
optional seeded jitter, glitches and a counter epoch; the vectors are
`scripts/gen_lab_vectors.py`, an independent Python implementation (`test/fake/fake_lab_vectors.h`,
`--check` in the lint job).

**The I²C scanner (AKN-0704).** The shared I²C bus (`akn_board_i2c_bus()`, the one the NFC and module
tasks use) gets a bench tool with four rules (ADR-0023 §5 and its 0704 addendum). *Pure core:*
`lab_i2c.c` (the fourth pure file, with `lab_i2c_hints.c`, 100 % lines) runs over an injected bus
(`probe`, `xfer`, "is NFC confirmed", a clock): the **sweep** (a probe of 0x08 to 0x77, 5 ms each, a NACK
is an empty address, three errors in a row end it with the list so far, 112 probes at most whatever the bus
does), register **read** (1 to 16 bytes, a one- or two-byte register), **dump** (16 transactions of 16 from
register 0) and **write** (1 to 8 bytes in one transaction). *Writes and dumps need an arm* tied to a 32-bit
fingerprint of what the dialog showed, spent by the next call whatever it returns and stale after 30 s;
nothing loops. *Refusals* are one table: a **module ID EEPROM** takes a one-byte pointer and a read and
nothing else (so a write, and a 16-bit register read, are refused), and the **PN532** (0x24) takes nothing
while NFC is confirmed, its driver owning the protocol. The service checks it (the reason is the log line,
`lab: i2c write refused: module eeprom`) and the transport checks it again before the bus is touched
(`akn_lab_i2c_allowed()`, an inline function in the header shared by the production file, the test image's
transport and the host shim, so none can do what another refuses). *Service and transport:* the I²C group of
`akn_lab_transport` is `i2c_probe` and `i2c_xfer` (a write then a read after a repeated start, one handle
attached for the transaction and removed after it, so it never interleaves with the NFC and module tasks,
which the bus's own lock guarantees); the production file `lab_transport_i2c.c` is target-only, the host
builds a shim over `test/fake/fake_lab.c`'s bus of five known devices, and the test image's substituted
transport (still the fifth and last) routes the module EEPROMs and the PN532 to their own fakes, so one scan
shows one consistent bus. The service has its own mutex (a dump never holds up a pin) and no task: the sweep
is a synchronous call, at most 112 x 5 ms. *App:* `apps/app_i2c` (Tools category, title "I2C", launcher row 27; no capability required): Scan, Speed
(100 or 400 kHz), the list of what answered with a "may be ..." hint beside each address (a lookup in a
table of at most 48 generic phrases; nothing is probed to confirm it), and per device Read, Dump and Write
editors made of rows (register, width, nibble, length or byte count, bytes) with the confirmations of §5. The
rows are `i2c_views.c` (pure, 100 % lines).

**The UART tool (AKN-0705).** UART1 on the two lab pins (`LAB_UART_TX` 38, `LAB_UART_RX` 39; 3.3 V TTL only) gets a
monitor, bounded sends, a loopback "bridge", auto-baud and a card log (ADR-0023 §7 and its 0705 addendum). *Pure
files* (100 % lines): `lab_uart.c` (the baud list 1 200 to 921 600 and the formats 8N1, 8E1, 8O1, 8N2, 7E1, the 4 kB byte ring
that counts what it overwrites, the 64-byte pattern `00..3f` and its judgement, the strict grammar of the send file, the
log names, CRC-32, hex and ASCII rows), `lab_autobaud.c` (timestamped edges in, a listed baud or a status out: the
shortest pulse picks the bit time, which is refined over the whole stream and snapped within 3 %) and `lab_uart_svc.c`
(the session over an injected I/O table: it holds both pins through the same pin hold as the GPIO app, so the two exclude
each other, opens **receive-only** so a monitor drives nothing, routes TX only after the app's confirmation armed the pin,
and gives the driver and both pins back on close and on every failure). `akn_lab.c` binds it to the transport, the log, two
locks (one operation at a time; a short one around the ring and counters) and the event bus. *Transport:* the UART group of
`akn_lab_transport` (`uart_open` with a `tx` flag, `_read` with a timeout and error counts, `_write`, `_set_baud`,
`_close`) is `lab_transport_uart.c` on ESP-IDF's UART driver (interrupt driven, no task, a 32-event queue that is the only
place the driver reports framing, parity and overrun errors) and returns both pads to hi-Z on close; the host builds a shim
over `test/fake/fake_lab.c`'s UART peer, the test image's transport carries the same group (still the fifth and last
substitution), and the pin guard (`akn_lab_uart_pins_ok()`) is one inline function all three share. *Threading:* the
monitor, the loopback test, a send from the file and the auto-baud capture run on the app's worker (no task is added); the
UI task reads the ring and counters under the short lock and closes the session when the monitor screen leaves. The log
(`logs/uart_NNNN.log`, 2 kB buffer, synced every 4 kB, 1 MiB at most) is written on that worker. *App:* `apps/app_uart` (Tools
category, title "UART", launcher row 30; no capability required): Monitor, Send,
Loopback test, Auto-baud, Log, Baud, Format; the monitor is a screen of its own over the 4 kB ring, hex (16 per row) or ASCII
(48); rows and texts are `uart_views.c` (pure, 100 % lines), the card log is `uart_log.c` (host-tested over an in-memory
`akn_storage`).

> Status: superseded for AKN ONE V1 (see SECURITY_SCOPE.md §3, ADR superseded note in DECISIONS.md)

**The SPI probe (AKN-0706).** One bounded, confirmed SPI transaction on a module slot, and nothing else (ADR-0023 §6 and its 0706
addendum). *The rule* is a table entry's, stated once in `akn_lab_transport.h` (`akn_lab_spi_entry_ok()`): a slot that reads
`KNOWN` and whose descriptor declares `MOD_SPI` and no function bit (`MOD_IRQ` may come with it). A slot declaring Sub-GHz, NFC,
IR or any bit this firmware does not know is a driver's and is refused (`owned by Sub-GHz`), because a raw write to a CC1101
could set `PATABLE` or strobe `STX` and walk around the transmit policy (ADR-0022 §6). *Pure file* `lab_spi.c` (100 % lines): the
judgement with its reason (`no module`, `generic module`, `owned by Sub-GHz`, `no chip select`, ...), the request and its FNV-1a
fingerprint over slot, clock, mode, bytes and the module's identity, the single-use arm, the claim-use-release of the lease, and
the log text, over an injected table, lease and bus. `akn_lab.c` binds it to `akn_module_list()`, `akn_module_claim()`
(owner `spiprobe`, `MOD_SPI` only), the transport and the event bus, under a mutex of its own (a probe never holds up a pin).
*The arm* is the request: `akn_lab_spi_request()` records what the dialog will show and `akn_lab_spi_send()` takes it exactly
once (spent before the bus is touched, stale after 30 s, refused if any field or the slot's module changed), judges the slot
again, claims the lease, judges it again, transfers, and releases the lease, so no lease outlives a transaction and a driver is
never starved (`BUSY` is "slot busy"). *Transport:* the SPI group of `akn_lab_transport` is one call,
`akn_lab_transport_spi_xfer(lease, hz, mode, tx, rx, n)`: the guard again (arguments, then the entry rule on the live table),
then `akn_module_spi_attach`, `_xfer` and `_detach` (`lab_transport_spi.c`, which calls no SPI driver: ARCHITECTURE §8 and
`check_layers.py` are unchanged). The chip select is the lease's, so the panel's and the card's devices on the same SPI2 bus cannot
be addressed; ESP-IDF's bus lock keeps the transaction from interleaving with theirs. The host builds a shim over `test/fake/fake_lab.c`'s
SPI devices (none, a JEDEC flash, an echo, with `SPI_ERROR` and `NO_ANSWER` faults), the test image's transport carries the same
group (still the fifth and last substitution). *App:* `apps/app_spi` (Tools category, title "SPI", launcher row 28; no capability required): home lists both slots with the module's name or the reason there is no probe, Setup has
Clock, Mode, three presets (JEDEC ID, Read status, Dummy read) and a byte editor of rows, Send asks the confirmation and shows
MISO as hex and ASCII; rows and texts are `spi_views.c` (pure, 100 % lines). The module catalogue gains entry 34, the SPI
breakout (`0x0B01`, `0x00000008`).
**Kit acceptance (AKN-0019, ADR-0055).** The same services run unchanged on the breadboard
kit's map: `akn_board_lab_pins()` offers only 38/39 (the RC522's 40/41 and unwired 42 are
`RESERVED`, so no lab tool can acquire, drive, measure or probe them), the UART guard requires
the 3.3 V level and refuses a 5 V map with `AKN_ERR_NOT_SUPPORTED` before opening a driver,
and the I2C guard refuses neither 0x50/0x51 (kit slots have `eeprom_addr 0`) nor 0x24 (the
kit's NFC is an RC522 on SPI; `akn_board_nfc_on_i2c()` is false). The self-test export writes
`logs/report_NNNN.txt` to the active V1 storage volume (card or internal FAT; AKN-0002/0003),
returning `AKN_ERR_BUSY` while the volume is exported over USB MSC and `AKN_ERR_STATE` when no
storage is mounted; the Self-Test app names those cases in its dialog and log, and the
`selftest-flash-readonly` check still forbids any flash write in the self-test files.

### 6.9 Deferred components (contracts only, no V0 code)

| Component | Milestone | One-line contract |
| --- | --- | --- |
| `akn_storage` | V0.2 | Implemented (§6.9b, AKN-0201…0203, 0206): mount state machine, task, medium port, removal, eject, file helpers, log file |
| `akn_settings` | V0.2 | Implemented (§6.9c, AKN-0204); edited in the Settings app (AKN-0205), which commits on exit |
| `akn_ir` | V0.3 | Codec core, RX and gated TX implemented (§6.9d, AKN-0301…0304); the IR app (Infrared category, receive + save, AKN-0305); browse/replay per AKN-0306; AKN-0015 (ADR-0064) completes learn timeout/raw detail, TX stop/status, the `.ir` profile manager (`ir_profile.c`, save-as/rename/delete), per-direction optional hardware and host tests |
| `akn_nfc` + `akn_nfc_transport` | V0.4 | NDEF, PN532 framing and driver, transport and detection implemented (§6.9e, AKN-0401/0402); the rest planned (ADR-0020, TASKS AKN-0403…0405). Pure L2 cores in `akn_nfc` — NDEF, PN532 framing and protocol driver over an **injected** transport, Type 2 operations, identification, poll state machine, reader, writer, dump format — and the L3 NFC task (polling only while an app asks; RF field off otherwise). `akn_nfc_transport` (L1) is the only code on the I²C bus: ESP-IDF `i2c_master` to the PN532 at 0x24 on `akn_board_i2c_bus()`. Tests inject `test/fake/fake_pn532.c`; the emulator test image substitutes the transport component with one built on it. AKN-1603: a frontend seam (`nfc_frontend.h`) and a pure MFRC522 driver (`rc522.c`, host-tested against `test/fake/fake_rc522.c`) behind the same reader/writer/dump, tried only when no PN532 answers; `akn_nfc_transport` gains the RC522's SPI2 port (`nfc_transport_spi.c`). AKN-0013/0014 (ADR-0054/0063) add MFRC522 MFAuthent (hardware Crypto1), dictionary auth, block read/write, trailer gating, the `akn-mifare 2` dump + strict parser and the type/action/status tag view; UNVERIFIED on hardware; the emulator keeps the PN532 path. No raw-command passthrough, no emulation or UID writes. *Status: superseded for AKN ONE V1 (see SECURITY_SCOPE.md §3, ADR superseded note in DECISIONS.md).* |
| `akn_module` + `akn_module_transport` | V0.5 | Descriptor, discovery, capabilities, arbitration and the IR/NFC retrofit implemented (§6.9f, AKN-0501…0504); the inspector and gated launcher implemented (AKN-0505); ADR-0009 revisit per AKN-0506 (ADR-0021). Enumerates expansion modules (I²C ID EEPROM), introduces capability bits and `caps_required`, arbitrates bus/CS. A capability is effective only once a driver confirms it. Tests inject `test/fake/fake_24c02.c`; the emulator test image substitutes the transport. **Nothing of this exists before V0.5** — no bits, no fields, no stubs |
| `akn_subghz` + `akn_subghz_transport` | V0.6 | Chip detection, the 433 MHz register profiles and the capability implemented (§6.9g, AKN-0601); RSSI meter, band scan and the Sub-GHz app implemented (§6.9g, AKN-0602); raw capture, the `rf` file, save and the saved view implemented (§6.9g, AKN-0603); the generic PWM/PPM/Manchester decoders and the read-only analysis view implemented (§6.9g, AKN-0604); the fixed transmit policy and the gated replay of a saved capture implemented (§6.9g, AKN-0605). Tests inject `test/fake/fake_cc1101.c`; the emulator test image substitutes the transport |
| `akn_lab` + `akn_lab_transport` | V0.7 | Pin safety, the pad calls and the fifth and last test-image substitution implemented (§6.9h, AKN-0701); the GPIO app with PWM and pulse outputs implemented (§6.9h, AKN-0702); frequency and duty measurement from timestamped edges implemented (§6.9h, AKN-0703); the I²C scanner implemented (§6.9h, AKN-0704); the UART tool implemented (§6.9h, AKN-0705); the SPI probe implemented (§6.9h, AKN-0706); the self-test is implemented in `akn_diag` and the root (§6.9a, AKN-0707). Tests inject `test/fake/fake_lab.c`; the emulator test image substitutes the transport. **V0.7 software/lab-protocol checks are HOST_VERIFIED and EMU_VERIFIED (AKN-0708); physical checks remain HIL_OPEN:** the soak, the measurements and the restated budget are in docs/measurements.md and ADR-0023's 0708 addendum, the physical half is ROADMAP V1 exit 13 (`docs/archive/legacy-bringup/v1-labtools.md`) |
| `akn_power` | V1/V2 | Battery voltage/SoC, charge state, backlight dimming, light-sleep policy |
| `akn_fwupdate` | V2 | USB firmware update (ADR-0040). The pure core is implemented (AKN-1502): `fw_image` verifies a staged ESP-IDF app image as a stream (image and descriptor magic, segment walk, chip id, project name, anti-rollback against the running secure version, slot fit, XOR checksum, the appended SHA-256 recomputed by `fw_sha256`, nothing trailing) and refuses with exactly one reason; `fw_update` is the state machine `IDLE → RECEIVING → VERIFYING → READY → APPLYING → PENDING_VERIFY → CONFIRMED \| ROLLED_BACK`, where PENDING_VERIFY holds against every event but its own boot's verdict. No ESP-IDF header. AKN-1503 (ADR-0041): `fw_apply` runs verify-then-write over a port (the whole file verified with no slot call, then read, verified again and written, finished and selected only for the confirmed image), host-tested with a fake port; `akn_fwupdate.c` is the L3 service and the only `esp_ota` includer, and confirms a pending image once the UI task runs. AKN-1504 (ADR-0042): arming exports the `fwstage` volume over USB through `akn_usb_msc` (its only caller); `check` takes it back (USB uninstalled, FAT mounted at `/fwstage`) before reading `AKN_FWUPDATE_STAGED`, and a refusal, a decline, an apply or a disarm closes it. AKN-1505 (ADR-0043): `apps/app_fwupdate` arms, checks on its worker, shows the image's project, version, size and SHA-256, and applies only after a confirm dialog; a check or an apply polls a stop callback between 4 KB chunks (`AKN_ERR_CANCELLED`), the state is readable without the lock, and `akn_fwupdate_restart` reboots only a PENDING_VERIFY image |
| `akn_diag` | V0.7 | v1 is implemented (§6.9a, AKN-0109); the self-test runner, report formatter and Self-Test app are implemented (§6.9a, AKN-0707); the V0.7 exit (AKN-0708) adds no component code |

---

## 7. Boot sequence

```
app_main()
 ├─ akn_log_init()                       – early, UART0 console
 ├─ akn_board_init()                     – clocks, GPIO defaults, SPI2 bus
 ├─ akn_event_init()                     – bus + lock + semaphore
 ├─ akn_settings_init()                  – NVS load, defaults on any failure (AKN-0204)
 ├─ akn_display_init()                   – panel, band buffers, backlight on
 │    └─ on failure: akn_panic()         – nothing else is meaningful without it
 ├─ akn_buzzer_init()                    – LEDC channel
 ├─ akn_input_start()                    – 5 ms sampling timer
 ├─ settings_apply_init()                  – apply settings to display/buzzer/input/log
 ├─ akn_ui_init()                        – status bar + root menu screen
 ├─ akn_app_init(akn_apps, n)          – log the registry, push the launcher
 ├─ xTaskCreate(akn_ui_task, prio 5, 6 kB stack, core 1)
 │      loop: wait-for-event(≤33 ms) → akn_ui_tick() → render damaged bands
 ├─ akn_diag_init(ui adapter)            – 1 s diagnostics sampler (AKN-0109)
 ├─ selftest_target_init()                 – registers the ten self-test checks and the report export (AKN-0707)
 ├─ akn_storage_init()                   – storage task; mounts in the background (AKN-0201)
 ├─ akn_ir_init()                        – RMT RX channel + IR task, RX off (AKN-0303)
 ├─ akn_nfc_init()                       – PN532 detection on I2C, else an RC522 on SPI2, field off (AKN-0402/1603)
 ├─ akn_module_init()                    – slots read twice, then a 1 s polling task (AKN-0502)
 ├─ akn_lab_init()                       – opens the lab transport, logs the pins on offer; no task (AKN-0701)
 └─ akn_subghz_init()                    – the Sub-GHz task: claims a slot that declares a radio (AKN-0601)
```

Since AKN-0017 the UI task (`akn_ui_task`, created by `main`) is the event bus's one
consumer; before that, `app_main` drained the bus itself. `main` also
enables the `key` log tag at DEBUG (with `CONFIG_LOG_MAXIMUM_LEVEL_DEBUG` compiled in),
because `key:` lines are DEBUG by contract yet asserted by scenarios (TESTING.md §4).

Boot budget **target** (a hardware goal, not a simulation gate — ADR-0011): first pixel
within 400 ms of reset, root menu interactive within 600 ms, measured on the physical
prototype at V1. Firmware logs `boot: ui_ready in NNN ms` at every boot; Wokwi CI
asserts on the **presence and ordering** of that line, never on the number in it.

## 8. Concurrency & memory model

**Tasks (V0):**

| Task / context | Prio | Stack | Role |
| --- | --- | --- | --- |
| `akn_ui` | 5 | 6 kB | Event dispatch, app ticks, rendering. Owns SPI2 and the band buffers. |
| `app_worker` | 4 | 4 kB (static) | The running app's optional background worker, core 0 (AKN-0108); joined before the app's `on_stop` |
| `akn_ir` | 3 | 3 kB (static) | IR captures: symbols → timings → decode → ring → event (AKN-0303), core 0 |
| `akn_storage` | 2 | 4 kB (static) | Card mount/probe/retry (AKN-0201), core 0. The only caller of the storage medium |
| `akn_module` | 2 | 2.5 kB (static) | Module slot polling (AKN-0502), core 0. The only caller of the module transport |
| `akn_subghz` | 2 | 4 kB (static) | Sub-GHz module service, measurements, capture and the gated replay (AKN-0601…0605), core 0. The only caller of the Sub-GHz transport |
| `esp_timer` (input) | high | – | 5 ms key sample → publish events. Never blocks. |
| `esp_timer` (led/buzzer) | high | – | Heartbeat blink, tone sequence steps. |
| IDLE/main | – | – | Standard IDF. |

**Rules:**

* SPI2 has three users (ADR-0008/0018/0021): `akn_display` (panel transactions, UI
  task), `akn_storage_medium` (the microSD, called only from `akn_storage` under
  its mutex — the storage task or an app worker) and `akn_module_spi.c` (a claimed
  module's driver, AKN-0503; the CC1101's, through `akn_subghz_transport`, AKN-0601; the lab's SPI probe, through
  `akn_lab_transport` and a lease on a function-less slot, AKN-0706), plus the kit's RC522 NFC reader
  (`nfc_transport_spi.c`, called only from the NFC task, AKN-1603). ESP-IDF's `spi_master` bus lock keeps their transactions
  apart; `check_layers.py` fails any other direct SPI2 use (the probe calls `akn_module_spi_*`, never the driver).
* Only the event bus crosses task boundaries. No shared mutable globals between tasks.
* All allocation happens during init. The render and input paths are allocation-free.
* Static memory budget V0: band buffers 51.2 kB + event ring 2 kB + UI/app state < 8 kB.
  Target: ≥ 200 kB internal heap free at the root menu, asserted by a diagnostics log
  line at boot.
* Wi-Fi full-frame capture budget (AKN-0004, ADR-0052; AKN-0005, ADR-0056): the `akn_wifi`
  capture ring is 8 × `wifi_capture_frame_t` (≤ 20 KiB, static-asserted) inside the PSRAM
  `extram_bss` `wifi_svc_t` (≤ 32 KiB incl. survey with its 32-entry AP detail/security
  table, summaries and 32-window channel/RSSI history); the service RX frame (2.3 KiB) is
  also `extram_bss`. The transport's 4-frame RX queue (≤ 10 KiB) tries PSRAM through the
  caps allocator and falls back to internal heap; one static callback staging frame (~2.3
  KiB) stays in internal BSS. No large frame is ever put on a task stack. The pure
  security-audit core (`sec_audit.c`) parses RSN/WPA/WPS elements from the frame's IE view
  without copying or allocating. The deauth app's survey snapshot and bounded target table
  (`s_survey`, `s_targets`, AKN-0006/ADR-0057) also live in PSRAM `extram_bss`; its controller
  state is a small static value and its tick source runs only during a confirmed attack. The
  PMKID/handshake app's survey snapshot, target table, capture/export job and RX staging
  frame live in PSRAM `extram_bss` (AKN-0009/ADR-0060); the `akn_wifi_attack` port's bounded
  monitor RX queue (4 frames) allocates from PSRAM with an internal fallback and keeps one
  ~2.3 KiB callback staging frame in internal BSS. The BLE scanner/spam app's device list,
  detail snapshot and pending spam config live in PSRAM `extram_bss` (`apps/app_ble/linker.lf`,
  AKN-0011/ADR-0061); the pure spam controller state is a small static value and its 20 ms
  tick source runs only during a confirmed run; the AKN-0024 connection-flood controller
  state is a small static value and its tick source runs only during a confirmed run.
  The BLE scan table's raw AD snapshot is 31 octets per entry and never logged.

## 9. Configuration (Kconfig)

Each component owns its options in `components/<name>/Kconfig.akn`; `main/Kconfig.projbuild`
assembles them into the single top-level `AKN` menu with one explicit `rsource` line per
component (AKN-0100 — ESP-IDF renders every component `Kconfig` as a menu of its own, so
per-component `menu "AKN"` blocks would give one AKN menu each). A component that
gains options adds its line there in the same change:

| Symbol | Default | Purpose |
| --- | --- | --- |
| `AKN_BOARD_*` | `DEVKITC1` | Board variant → pin map (`DEVKITC1_KIT`: the breadboard kit, ADR-0045) |
| `AKN_DISPLAY_PANEL_*` | `ILI9341` (`ST7789_240` on the kit) | Panel controller → `AKN_DISPLAY_WIDTH` × `_HEIGHT` (320×240 / 240×240) |
| `AKN_DISPLAY_BAND_H` | 40 | Band height in lines |
| `AKN_DISPLAY_SPI_HZ` | 40000000 | 20 MHz recommended on breadboard |
| `AKN_DISPLAY_SWAP_XY` / `_MIRROR_X` / `_MIRROR_Y` | y / n / n (n / n / n on the ST7789) | Rotation: default = landscape 320×240 (MADCTL MV, "rotation 1"); replaces a single `ROTATION` symbol (AKN-0015) |
| `AKN_DISPLAY_BGR` / `_INVERT` | y / n (n / y on the ST7789) | Panel colour order / inversion — fix colours here, never in `akn_gfx` |
| `AKN_DISPLAY_X_GAP` / `_Y_GAP` | 0 / 0 | Panel RAM offset (`esp_lcd_panel_set_gap`), applied only when non-zero; a mirrored 240×240 ST7789 needs 80 |
| `AKN_INPUT_POLL_MS` | 5 | Key sampling period |
| `AKN_EVENT_QUEUE_LEN` | 32 | Ring capacity |
| `AKN_UI_TARGET_FPS` | 30 | Render cap |
| `AKN_INPUT_REPEAT_DELAY_MS` / `_INTERVAL_MS` | 400 / 120 | Key repeat timing (AKN-0106) |
| `AKN_APP_WORKER_STACK` / `_PRIO` / `_JOIN_MS` | 4096 / 4 / 1000 | App worker slot (AKN-0108) |
| `AKN_STORAGE_RETRY_MS` / `_PROBE_MS` | 3000 / 1000 | Mount retry and presence probe periods (AKN-0201) |
| `AKN_STORAGE_TASK_PRIO` / `_TASK_STACK` | 2 / 4096 | Storage task (AKN-0201); at most 4 files open at once (`STORAGE_FILE_SLOTS`, AKN-0203) |
| `AKN_STORAGE_SD_KHZ` | 20000 | microSD clock ceiling on SPI2 (`akn_storage_medium`) |
| `AKN_IR_TASK_PRIO` / `_TASK_STACK` | 3 / 3072 | IR task (AKN-0303) |
| `AKN_IR_TX_MIN_INTERVAL_MS` | 1000 (range 1000–60000) | Minimum gap between IR transmissions (AKN-0304) |
| `AKN_LOG_RING_BYTES` | 4096 | Console capture ring for the log file; 0 = off (AKN-0206) |
| `AKN_WIFI_POLL_MS` / `AKN_WIFI_HOP_MS` | 200 / 250 | Wi-Fi receive poll timeout and channel-hop dwell (ms) (AKN-1005/0004, ADR-0052) |
| `AKN_WIFI_TASK_PRIO` / `_TASK_STACK` | 2 / 4096 | Wi-Fi service task (large capture state is off-stack in `extram_bss`) |
| `AKN_STORAGE_LOG_FLUSH_MS` / `_LOG_FILE_KB` / `_LOG_FILES` | 1000 / 64 / 4 | Log file flush period, rotation size, files kept (AKN-0206) |
| `AKN_LOG_LEVEL` | INFO | Maps to esp_log level |

No runtime behaviour may depend on a Kconfig symbol that Wokwi and hardware would need
to set differently (ADR-0010).

## 10. Dependency enforcement

* Each component's `CMakeLists.txt` lists `REQUIRES` explicitly; nothing relies on
  transitive visibility.
* `scripts/check_layers.py` (AKN-0100; `lint` job and `scripts/check.sh`) parses every
  `REQUIRES`/`PRIV_REQUIRES` list against the component layer table below and fails on
  an upward dependency, a same-layer dependency not on the allowlist, a platform
  dependency of a pure component, any component but `main` requiring an app, or an
  unclassified `akn_*` component.

  | Layer | Components |
  | --- | --- |
  | universal | `akn_err` (any layer may require it; it requires nothing) |
  | L0 | `akn_board` |
  | L1 | `akn_hal`, `akn_log`, `akn_storage_medium` (the SD port, ADR-0018), `akn_nfc_transport` (the PN532's I²C port, ADR-0020, and the RC522's SPI port, ADR-0045), `akn_module_transport` (ID EEPROMs' I²C port, ADR-0021), `akn_wifi_transport` (the esp_wifi promiscuous port, receive-only, full frames up to 2346 octets with truncation/timestamp metadata, ADR-0027/0028/0052), `akn_ble_transport` (the NimBLE observer port, receive-only, ADR-0029), `akn_usb_transport` (the native USB port as one HID keyboard, esp_tinyusb, installed only from the HID app, ADR-0036/0037), `akn_usb_msc` (a FAT volume — `fwstage` or the internal-flash `storage` partition — as one USB MSC interface, installed only when the Firmware Update or Storage app arms it; ADR-0042, ADR-0051), `akn_node_proto` (all-pure ESP-NOW helper-node protocol v1/v2/v3 codec — Wi-Fi types 1..12 v1, BLE/PMKID types 13..20 v2, NFC/IR types 21..25 v3 — shared by the separate ESP32-C3 node firmware and the AKN-0030/0031/0036 Node Link; no platform component, ADR-0076/0078/0084); *Status: superseded for AKN ONE V1 (see SECURITY_SCOPE.md §3, ADR superseded note in DECISIONS.md)* |
  | (L3, a port) | `akn_subghz_transport` (the CC1101's SPI and GDO port, ADR-0022), `akn_lf_transport` (the LF module's carrier, envelope and 1-Wire port, read-only, ADR-0034/0035) and `akn_lab_transport` (the lab's pad, I²C, SPI and UART port, ADR-0023): hardware ports like the three above, but they use `akn_module`'s lease, SPI device or table, so they are classed L3 and reach `akn_module` over a same-layer edge |
  | L2 | `akn_gfx` (surfaces, primitives, text) `akn_onewire` (CRC-8, ROM search, DS18B20, the read-only command table, AKN-1103, ADR-0034) — the all-pure components |
  | L3 | `akn_event`, `akn_input` (each an L2 core plus an L3 port), `akn_display`, `akn_buzzer`, `akn_diag`, `akn_storage` (L2 core + L3 task), `akn_settings` (L2 core + L3 NVS port), `akn_ir` (L2 codec core + L3 RMT port), `akn_nfc` (L2 NFC core + L3 PN532/RC522 task), `akn_module` (L2 descriptor and discovery core + L3 task), `akn_subghz` (L2 register, driver and service cores + L3 task), `akn_lab` (L2 pad cores + L3 service, AKN-0701), `akn_wifi` (L2 dissector/sec_audit/survey/wifi_svc/capture_core/history_core/pcap_writer/eapol_core/wpa22000 cores + L3 service task, AKN-1001…1005/0004/0005/0009/ADR-0028/0052/0056/0060), `akn_wifi_attack` (L2 pure management-frame builders dot11_mgmt.c incl. beacon/probe, IE append helper, hidden/32-byte/UTF-8 SSID, RSN-IE look and mixed probe variants (AKN-0024) + pure deauth/disassoc controller deauth_ctrl.c + pure beacon/probe flood controller flood_ctrl.c with BEACON_RSN_LOOK/BEACON_HIDDEN/BEACON_UTF8/PROBE_MIX presets + pure portal template/form core portal_core.c, pure captive DNS core captive_dns_core.c, pure portal controller portal_ctrl.c and pure bounded trigger wrapper trigger_ctrl.c + the esp_wifi TX/monitor port wifi_attack_port.c with lazy open/close (unassociated `WIFI_MODE_STA` interface for the `esp_wifi_80211_tx` precondition, no connect/config; ADR-0069), channel, monitor toggle/RX capture queue and TX counters and the evil-twin AP/HTTP/DNS port wifi_ap_port.c (softAP `WIFI_MODE_AP`, esp_http_server, lwIP UDP/53 bound to the AP address, symmetric teardown), plus pure WPS/WSC cores `wps_core.c`/`wps_pin.c` (AKN-0027: codec, checksum, split-PIN scanner) and the AKN-0028 on-air engine `wps_crypto.c` (SHA-256/HMAC-SHA256/AES-128-CBC/KDF/PSK/E-Hash/Auth/KWA/Encrypted Settings), `wps_dh.c` (RFC 3526 group 5 fixed-width Montgomery modexp), `wps_air_core.c` + `wps_air_sm.c` (802.11 auth/assoc/data, EAPOL/EAP-Expanded, M1–M8 builders/parsers, credential codec, bounded ≤5 s/attempt state machine with 3 retries, RNG/TX/clock callbacks, stop/wipe, success-only report and `wps_pin` scan feedback) and the ESP-IDF port `port/wps_air_port.c` (unassociated `WIFI_MODE_STA`, RAM storage, promiscuous RX, raw TX with ≥100 ms spacing, scanner integration/backoff/lockout, single-PIN start and live stage/progress fields for the UI, stop closes radio, no boot start, no PIN/key logs; AKN-0028/ADR-0081), plus the **`WiFi: WPS PIN`** app `apps/app_wps` (warning → survey/manual target → split or single PIN mode → confirmation → live stage/attempt/split progress/lockout countdown → result → explicit-confirmed plain-text `captures/wps_result_NNNN.txt`; AKN-0034/ADR-0082), AKN-0001/0006/0007/0008/0009/0025/0024/0027/0028/0034/ADR-0057/0058/0059/0060/0069/0073/0075/0081/0082), `akn_ble` (L2 ble_adv/ble_svc cores with 16/128-bit UUID, Service Data and iBeacon/Eddystone parsing + last-seen/count/latest-AD scan table + L3 service task, AKN-1002…1006/0011/ADR-0029/0061), `akn_ble_attack` (L2 pure BLE advertising builders adv_build.c, policy/arbiter adv_policy.c, spam controller/mode presets ble_spam_ctrl.c and bounded one-owned-device connection-flood controller conn_flood_ctrl.c (AKN-0024) + the NimBLE non-connectable advertising port, AKN-0010/0011/0024/ADR-0053/0061/0073), `akn_ble_gatt` (L2 pure GATT UUID/property/model/line core gatt_core.c with the connection state machine + the NimBLE GATT client port: connect, service/characteristic discovery, explicit read, clean disconnect and the lightweight conn_attempt/cancel/status seam for AKN-0024 using the same allowlisted NimBLE calls, AKN-0012/0024/ADR-0062/0073), `akn_net_toolkit` (L2 pure IPv4 subnet/sweep and port-scan plans, DNS A/AAAA/PTR codec, STA connection and operation state machines, formatting and `akn-net 1` report cores, bounded HTTP/1.1 request/response/framing core and TLS certificate metadata/chain formatter + the L3 station/lwIP/mbedTLS port: `WIFI_MODE_STA` lazy open, `esp_ping` ICMP, lwIP ARP table, non-blocking TCP connect, own UDP/53 DNS, plain HTTP + HTTPS GET/HEAD and inspection-mode TLS (SNI, verification off, no trust changes, kept peer certificate) with bounded connect/read/DNS timeouts and 100 ms cancellable I/O, idle on close, AKN-0016/AKN-0017/ADR-0065/ADR-0066), `akn_net_attack` (L2 pure raw-L2 codecs net_l2.c for the 802.11 data-frame builder/parser with LLC/SNAP and QoS/HT/WDS offsets, net_arp.c for the 28-octet ARP request/reply codec and ARP poisoning/restore/forward controller, net_ip_udp.c for the IPv4 header and UDP checksum codec, net_dns_spoof.c for the DNS query parser/exact A-rule answer builder and ARP-spoof wrapper controller, and net_dhcp_flood.c for the DHCPDISCOVER builder, randomized local-admin MAC generator and bounded starvation controller + the L3 unassociated-`WIFI_MODE_STA` raw-TX/promiscuous-RX port `port/net_attack_port.c` with bounded interval/duration, restore on stop/exit, counters, symmetric close and no boot start, AKN-0022/0023/ADR-0071/0072), `akn_node_link` (L2 pure Node Link core `node_link.c`: node table <=8, tx queue/seq/retry matching, late/duplicate reply rejection, discovery, STATUS, SCAN chunk assembly, bounded DEAUTH/BEACON state machines, BLE scan chunk assembly (<=24 devices, 6 s window), BLE adv start/stop/duration/auto-stop/busy state machines, passive PMKID capture START/STOP with ordered PMKID_RESULT fragment assembly (<=16 findings), PMKID_DONE counters and duration timeout, optional v3 NFC read chunk assembly (<=1 record), IR capture result and IR send ACK states, ERROR mapping + the L3 ESP-NOW port `port/node_link_port.c`, the only `esp_now_*` caller in the main firmware: unassociated `WIFI_MODE_STA`, broadcast/unicast peers <=20, RX queue, symmetric close, lazy open/never at boot, AKN-0030/0031/0036/ADR-0077/0078/0084), `akn_webui` (L2 pure HTTP/1.1 core `web_http_core.c`: bounded parser 8 KB/16 headers/1 KB body with decoded-NUL rejection, fixed routes (`/`, `/login`, `/logout`, `/files`, `/file`, `/api/status`, `/app.js`), query/form decoding, session cookie, CSRF, 5-fail/60 s lockout, HTML/JSON escaping, security headers with CSP `script-src 'self'; connect-src 'self'`, read-only dashboard with saved-survey card/System/Storage sections, records page and whitelisted 256 KB attachment download via services hooks, plus the pure 4-client 8 s connection loop `web_server_core.c`; and the L3 target-only WPA2-PSK softAP + lwIP TCP/80 port `port/webui_port.c`: 192.168.4.1/24 default AP netif DHCP server, 8-char unambiguous passphrase generated on first open and stored in NVS `akn_webui/ap_pass`, PSRAM request/response buffers incl. 256 KB+header response, separate server task, symmetric close and no boot start, single-radio ownership; `port/webui_services.c`: read-only diag/storage summary, last-saved-survey parsing and whitelisted storage file read; AKN-0037/0038/ADR-0085/0086; app `apps/app_webui`), `akn_records` (pure shared read-only record helpers `record_names.c`/`record_survey.c` with `akn_records.h`: whitelisted `captures/`/`logs/` name rules and the bounded saved-survey parser over `akn_wifi`'s pure survey log/security parsers; reused by the Web UI and the Serial CLI; AKN-0039/ADR-0087), `akn_cli` (L2 pure line-based Serial CLI core `cli_core.c`: 256-byte line buffer with CR/LF/backspace/Ctrl-U, quote tokenizer, fixed 11-command table with argument rules, bounded ≤256-byte UTF-8-safe output frames, services hooks and poll step `cli_io_step`, plus the L3 target-only USB-Serial/JTAG port `port/cli_port.c` — the only `usb_serial_jtag_*` caller, boot-automatic low-priority task, UART0 console untouched — and read-only `port/cli_services.c` hooks over `akn_diag`/`akn_storage`/`akn_board`: `help/info/status/ls/cat/survey/selftest/version/uptime/echo/reboot confirm`, no radio/TX/write, whitelisted 4 KB `cat`, shared survey parser; AKN-0039/ADR-0087), `akn_lf` (L2 Manchester/EM4100/HID decoders and the module-owner decision + the L3 binding that holds the LF module's lease, AKN-1101…1104/ADR-0034/0035), `akn_hid` (L2 key map, reports, parser, policy, runner and session + the L3 binding that owns the USB stack, AKN-1201…1205/ADR-0036), `akn_power` (the L2 idle policy + the L3 service that owns the backlight level and filters the waking key through `akn_ui`'s hooks, AKN-1301/1302, ADR-0038), `akn_fwupdate` (the L2 staged-image verifier, its SHA-256, the update state machine and verify-then-write, AKN-1502/1503; the L3 service and OTA adapter `akn_fwupdate.c`, the only `esp_ota` includer, ADR-0040/0041) |
  | L4 | `akn_ui`, `akn_app` |
  | L5 | every `apps/app_*` |
  | root | `main` — the composition root, may require anything |

  Same-layer allowlist: `akn_input → akn_event` (the input service publishes key
  events), `akn_app → akn_ui` (the launcher is a `akn_ui` menu) and
  `akn_diag → akn_event` (event-drop counters and the sample event, AKN-0109), `akn_diag → akn_fwupdate` (the running app slot/size for the system monitor, AKN-0018), and
  `akn_storage → akn_event` (state-change events, AKN-0201) and
  `akn_settings → akn_event` (change events, AKN-0204) and
  `akn_ir → akn_event` (capture and transmit events, AKN-0303) and
  `akn_nfc → akn_event` (tag and module events, AKN-0403) and
  `akn_module → akn_event` (table and capability changes, AKN-0502) and
  `akn_subghz → akn_event`, `akn_subghz → akn_module` (the claim) and
  `akn_subghz → akn_subghz_transport` (the chip's wires), and
  `akn_subghz_transport → akn_module` (the lease and SPI device), all AKN-0601, and
  `akn_lab → akn_event` (offer-change events), `akn_lab → akn_module` (the table that
  decides which slot pins are offered), `akn_lab → akn_lab_transport` (the pads' wires) and
  `akn_lab_transport → akn_module` (its pin guard reads the table), all AKN-0701;
  `akn_wifi → akn_event` (radio up/down events, AKN-1005) and `akn_wifi → akn_wifi_transport`
  (the esp_wifi port, a downward L3→L1 edge, needs no allowlist entry),
  `akn_ble → akn_event` (controller up/down events, AKN-1006) and `akn_ble → akn_ble_transport`
  (the NimBLE port, a downward L3→L1 edge), and `akn_ble_gatt` adds no same-layer edge (L2
  pure core + L3 NimBLE client port; the app owns the shared radio arbiter, AKN-0012,
  ADR-0062); the I²C group adds none
  (`esp_driver_i2c` is a platform component), the SPI group adds none (it uses `akn_module`'s lease and SPI device, an edge
  the transport already has), and `apps/app_spi → akn_module` follows `AKN_SYS_MODULE` like `app_modules` (AKN-0706);
  `akn_records → akn_wifi` (the pure survey log/security parsers), `akn_webui → akn_records`
  (shared whitelist/survey helper) and `akn_cli → akn_records`, `akn_cli → akn_storage`,
  `akn_cli → akn_wifi`, `akn_cli → akn_diag` (read-only CLI hooks), AKN-0039/ADR-0087. Pure
  components (`akn_err`, `akn_gfx`, `akn_onewire`, `akn_node_proto`) require no platform
  component. A new component,
  or a new sideways edge, updates the script and this table in the same change.
* Our own components (everything under `components/`, `apps/`, `main/`) build with
  `-Wshadow -Wconversion -Wdouble-promotion` on top of ESP-IDF's warnings-as-errors,
  applied by the root `CMakeLists.txt` and never to vendor components (TESTING.md §3).
* L2 cores additionally build in the host test project *without* ESP-IDF on the include
  path — so an accidental `#include "esp_log.h"` in a core fails the host build. That
  is the cheapest possible enforcement and it is why cores are host-built at all.

## 11. Extension recipe: adding a new app

1. `apps/app_<name>/` with `CMakeLists.txt` (`REQUIRES akn_app akn_ui akn_gfx …`,
   registered `WHOLE_ARCHIVE` so the registry's reference links without any core
   build edit — `apps/README.md`). The root `CMakeLists.txt` lists `apps` in
   `EXTRA_COMPONENT_DIRS` once.
2. Implement `akn_screen_t` callbacks and a `const akn_app_t app_<name>` descriptor.
3. Declare it in `main/app_registry.h` and add one line to the `akn_apps[]` array in
   `main/app_registry.c` (ADR-0016).
4. Add host tests for any pure logic (protocol codec, parser, formatter).
5. Add a Wokwi scenario if the app is reachable in simulation.
6. From V0.5 onward: declare `caps_required` if it depends on a hardware module.

Step 3 touches the composition root, never `components/`; `apps/app_hello` (AKN-0104,
96 lines) is the reference, added in a commit that touched nothing else. If a new app
forces any core edit, the abstraction is wrong — fix the abstraction in a separate
task.

## 12. Extension recipe: adding a hardware module (V0.5+)

1. Give the module an ID EEPROM ([docs/module-format.md](docs/module-format.md)) and, for
   a new kind of capability, a documented bit in `akn_caps.h`. Pin changes go through
   `akn_board` and HARDWARE §6.
2. Implement a driver component at L3. It reaches SPI and IRQ lines only through a
   `akn_module_claim()`, and detaches when `AKN_SYS_MODULE` shows its lease is stale.
3. Have the driver confirm its capability through `main/module_bridge.c`, and declare
   `caps_required` on dependent apps; the launcher enables them automatically.
4. Model it in `diagram.json` if Wokwi has a compatible part; otherwise document the
   gap in [WOKWI.md](WOKWI.md) §Limitations and rely on host tests + hardware tests.

## 13. Known architectural risks

| Risk | Mitigation |
| --- | --- |
| The module connector has no presence pin, `MOD_EN` has no GPIO, and a second wired slot has no CS/IRQ pins (all 25 usable GPIOs are allocated) | Slot 1 is identification only; the arbitration core takes an injected pin table and is tested with two wired slots. **Open until the V1 board:** the pin allocation, and whether to add a presence pin (ADR-0021, ROADMAP V1 exit 11) |
| Band rendering complicates apps that want a framebuffer | Provide `akn_display_render()` region API only; if a real need appears, add an opt-in PSRAM framebuffer path behind the same interface |
| Single UI task blocks on a slow app | Apps must not block > 16 ms in a callback; `akn_diag` reports frame overruns; long work goes to a worker task |
| The static app array is a shared file (merge conflicts) | Accepted knowingly (ADR-0009); one line per app, and `akn_app_list()` is dumped at boot at INFO level |
| Event bus becomes a dumping ground | Only 4 event families; new families require an ADR |
| Display and microSD share SPI2: an SD command (card busy time) can stall a band flush; a card that does not release MISO breaks the panel bus | ESP-IDF bus lock per transaction, SD I/O only from the storage task or a worker (ADR-0008/0018). **Open until V1:** stall and signal integrity are measured on the breadboard (ROADMAP V1 exit 8); the emulator proves only that the UI keeps rendering while the same code writes |
| LVGL adoption later invalidates `akn_ui` | Screens are the only UI abstraction apps see; an LVGL backend would implement the same `akn_screen_t` contract (ADR-0005) |
