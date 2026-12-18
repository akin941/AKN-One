#!/usr/bin/env bash
#
# scripts/check.sh — repository-level static checks for AKN ONE.
#
# Runs every check that can succeed at the current milestone.
# Later tasks register additional checks (check_layers.py, check_pins.py,
# gitleaks, …) — see AGENTS.md and TESTING.md.
#
# Usage:  scripts/check.sh
#
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$PROJECT_ROOT"

PASS=0
FAIL=0

check() {
    local name="$1"; shift
    if "$@"; then
        echo "  PASS: $name"
        PASS=$((PASS + 1))
    else
        echo "  FAIL: $name"
        FAIL=$((FAIL + 1))
    fi
}

echo "Running repository checks..."

# --- Shell syntax --------------------------------------------------------
check "shell-syntax-setup"  bash -n scripts/setup.sh
check "shell-syntax-build"  bash -n scripts/build.sh
check "shell-syntax-fmt"    bash -n scripts/fmt.sh
check "shell-syntax-check"  bash -n scripts/check.sh
check "shell-syntax-test-host"  bash -n scripts/test_host.sh
check "shell-syntax-test-wokwi" bash -n scripts/test_wokwi.sh
check "shell-syntax-test-emu"   bash -n scripts/test_emu.sh
check "shell-syntax-install-esp-emu" bash -n scripts/install_esp_emu.sh

# --- Layer rules (ARCHITECTURE.md §2, §10; AKN-0100) --------------------
check "layers" python3 scripts/check_layers.py

# --- Script unit tests: emulator harness, Wokwi gate ----------------------
check "script-unit-tests" python3 -m unittest discover -s scripts -p 'test_*.py' -q

# --- Required files ------------------------------------------------------
for f in CMakeLists.txt sdkconfig.defaults partitions.csv .idf-version \
         main/CMakeLists.txt main/akn_main.c; do
    check "exists-$f" test -f "$f"
done

# --- .idf-version non-empty ---------------------------------------------
check "idf-version-set" bash -c '[[ -s .idf-version ]]'

# --- No simulator conditionals (ADR-0010) --------------------------------
# grep for #ifdef / #ifdef WOKWI / #ifdef SIM in source files only.
check "no-wokwi-ifdef" \
    bash -c '! grep -rnE "#if.*(WOKWI|SIM|QEMU|ESP_EMU)" main/ components/ apps/ 2>/dev/null'

# --- No simulator references in firmware code (AGENTS.md, AKN-0021 AC 3) --
check "no-wokwi-mention" \
    bash -c '! grep -rqi wokwi main/ components/ apps/ 2>/dev/null'

# --- GPIO centralization (AKN-0006 AC 1, AKN-0007) --------------------
# Nothing outside components/akn_board or components/akn_hal may name a
# GPIO or touch ESP-IDF's driver layer. Grepping for a specific set of
# "GPIO-looking" identifiers is easy to bypass by accident; the robust,
# structural version of this check is: you cannot reference a raw pin at
# all without first including the driver header that lets you touch one.
# akn_board owns the pin *numbers* (gpio.h, spi_master.h — it owns SPI2
# init); akn_hal owns the pin *mechanism* (gpio.h, ledc.h — TASKS.md
# AKN-0007: "No SPI wrapper", so spi_master.h/i2c.h stay board-only too).
# shellcheck disable=SC2016 # single-quoted on purpose: variables are set
# and used inside this bash -c script, not by the outer shell.
check "gpio-centralized" bash -c '
    violations=$(grep -rlE "driver/(gpio|spi_master|ledc|i2c)\.h" main/ components/ apps/ 2>/dev/null \
        | grep -v "^components/akn_board/" | grep -v "^components/akn_hal/" \
        | grep -vx "components/akn_module/akn_module_spi.c" \
        | grep -vx "components/akn_nfc_transport/nfc_transport_spi.c")
    # NOTE: akn_module_spi.c is the third sanctioned SPI2 user (AKN-0503 AC 3, ARCHITECTURE
    # section 8), and the RC522 port nfc_transport_spi.c another (AKN-1603, ADR-0045); each
    # may include spi_master.h, and only that driver header.
    for f in components/akn_module/akn_module_spi.c components/akn_nfc_transport/nfc_transport_spi.c; do
        if grep -qE "driver/(gpio|ledc|i2c)\.h" "$f" 2>/dev/null; then
            violations="$violations $f"
        fi
    done
    hal_violations=$(grep -rlE "driver/(spi_master|i2c)\.h" components/akn_hal/ 2>/dev/null || true)
    if [[ -n "$violations" || -n "$hal_violations" ]]; then
        if [[ -n "$violations" ]]; then
            echo "Raw ESP-IDF pin driver header included outside akn_board/akn_hal:" >&2
            echo "$violations" >&2
        fi
        if [[ -n "$hal_violations" ]]; then
            echo "akn_hal must not wrap SPI/I2C (TASKS.md AKN-0007: \"No SPI wrapper\"):" >&2
            echo "$hal_violations" >&2
        fi
        exit 1
    fi
    exit 0
'

# --- The self-test never writes or erases flash (AKN-0707 AC 4) -----------
# The flash check reads the running image and nothing else: no file of the self-test may name a
# flash, partition, OTA or NVS write or erase call. (The host tests give the check an environment
# with no such call to make; this is the same rule on the target side.)
check "selftest-flash-readonly" bash -c '
    ! grep -nE "(esp_flash|esp_partition|spi_flash|nvs|esp_ota)_(write|erase|set|begin|end|commit|mmap)" \
        main/selftest_*.c main/selftest_*.h components/akn_diag/selftest_*.c \
        components/akn_diag/include/selftest_*.h 2>/dev/null
'

# --- One OTA adapter (AKN-1503 AC 3, ADR-0041) -----------------------------------------------
# Only components/akn_fwupdate/akn_fwupdate.c includes an esp_ota header; everything else that
# needs the running slot or an update goes through akn_fwupdate.h.
check "ota-adapter-only" bash -c '
    test "$(grep -rlE "#include [<\"]esp_ota" components apps main test/emu 2>/dev/null)" \
        = "components/akn_fwupdate/akn_fwupdate.c"
'

# --- Radio policy: receive-only transports, TX only in attack ports (AKN-0001 AC 4) ----
# Receive transports stay receive-only (only the receive call set, BLE discovery passive,
# Wi-Fi in WIFI_MODE_NULL); transmit primitives (esp_wifi_80211_tx, BLE advertising/data,
# ...) are allowed only inside components/akn_wifi_attack and components/akn_ble_attack;
# their pure cores carry no ESP-IDF header and no radio call (ADR-0049, ADR-0053,
# SECURITY_SCOPE §3).
check "radio-policy" python3 scripts/check_radio_policy.py

# --- Node radio policy: separate ESP32-C3 ESP-NOW helper firmware (AKN-0029, ADR-0076) ------
# node/ is a separate ESP-IDF project, outside check_radio_policy.py's scope. esp_wifi_* only
# in node_radio.c (WIFI_MODE_STA only, never connects), esp_now_* only in node_espnow.c,
# no IP stack, akn_node_proto pure, node/CMakeLists.txt guards IDF_TARGET=esp32c3.
check "node-policy" python3 scripts/check_node_policy.py

# --- RFID / 1-Wire read-only by construction (V2 RFID/1-Wire exit 4, AKN-1107) --------------
# No emulation, cloning or tag-write identifier in the family; the transport called only by its
# owner (akn_lf.c) and its 1-Wire bit writer only by the bus adapter; the carrier only in the
# transport; akn_onewire's byte writer static and its command table exactly the six read and
# convert commands (ADR-0034 §4, ADR-0035 §2).
check "lf-read-only" python3 scripts/check_lf_ro.py

# --- USB policy by construction (V2 USB-HID exit 4, AKN-1207; AKN-1504) ------------------
# The USB stack called only in akn_usb_transport (by akn_hid.c alone) and akn_usb_msc (by
# akn_fwupdate.c alone); each armed only from its app, nothing in main/; one boot-keyboard or
# one MSC interface, Espressif's VID, no serial number, no other class in sdkconfig.defaults;
# ADR-0036 §4's limits; five script commands (ADR-0036 §8); a 512 B MSC buffer (ADR-0042).
check "hid-policy" python3 scripts/check_hid_policy.py

# --- Font tables reproducible (AKN-0014 AC 4, AKN-0102 AC 2) ----------
# tools/fontconv.py must regenerate both committed subset BDFs (each a fixed
# point of the subset step) and both C tables byte-for-byte (commands:
# components/akn_gfx/fonts/README.md).
# shellcheck disable=SC2016 # single-quoted on purpose (see gpio-centralized)
check "font-reproducible" bash -c '
    set -e
    tmp=$(mktemp -d); trap "rm -rf \"\$tmp\"" EXIT
    fonts=components/akn_gfx/fonts
    for spec in "8x13 mono16 8x16 13" "6x10 mono10 6x10 8"; do
        set -- $spec
        bdf="$fonts/misc-fixed-$1-latin.bdf"
        python3 tools/fontconv.py subset "$bdf" "$tmp/subset.bdf" \
            --first 0x20 --last 0x17F --allow-missing
        cmp -s "$bdf" "$tmp/subset.bdf"
        python3 tools/fontconv.py generate "$bdf" "$tmp/font_$2.c" \
            --name "gfx_font_$2" --cell "$3" --baseline "$4" \
            --first 0x20 --last 0x17F --fallback 0x3F --fill-missing
        sed "s|$tmp/font_$2.c|font_$2.c|" "$tmp/font_$2.c" | cmp -s - "$fonts/font_$2.c"
    done
'

# --- Kit assembly guides reproducible (AKN-1606, AKN-1608) -------------
# scripts/gen_kit_assembly.py (route A) and gen_kit_assembly_b.py (route B) check their GPIOs
# against board_devkitc1_kit.c and must regenerate the committed assembly.html and
# assembly-b.html byte-for-byte.
# shellcheck disable=SC2016 # single-quoted on purpose (see gpio-centralized)
check "kit-assembly-reproducible" bash -c '
    set -e
    tmp=$(mktemp -d); trap "rm -rf \"\$tmp\"" EXIT
    python3 scripts/gen_kit_assembly.py --out "$tmp/assembly.html" >/dev/null
    cmp -s "$tmp/assembly.html" docs/archive/legacy-bringup/kit/assembly.html
    python3 scripts/gen_kit_assembly_b.py --out "$tmp/assembly-b.html" >/dev/null
    cmp -s "$tmp/assembly-b.html" docs/archive/legacy-bringup/kit/assembly-b.html
'

# --- Git status after build (no tracked generated files) -----------------
# This check is also run manually; here we verify .gitignore covers the
# standard ESP-IDF build outputs.
check "gitignore-has-build"   grep -q '^build/'        .gitignore
check "gitignore-has-sdkcfg"  grep -q '^sdkconfig$'    .gitignore
check "gitignore-has-mgd"     grep -q '^managed_components/' .gitignore

echo ""
echo "Checks: $PASS passed, $FAIL failed."
if [[ "$FAIL" -gt 0 ]]; then
    exit 1
fi
echo "All checks passed."
