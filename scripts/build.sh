#!/usr/bin/env bash
#
# scripts/build.sh — build the STARK ONE firmware.
#
# Also writes build/merged-binary.bin (idf.py merge-bin): the single flash
# image the esp-emulator tier runs (scripts/test_emu.sh, docs/VALIDATION.md).
#
# Usage:  scripts/build.sh [--docker] [--kit | --emu-storage | --emu-radio | --emu-lf | --emu-usb
#                                      | --emu-fwupdate]
#
#   --docker       Build inside the pinned espressif/idf Docker image.
#   --kit          Build the production firmware for the breadboard kit
#                  (ADR-0045, HARDWARE.md §2.5) into build/kit/: the project's
#                  sdkconfig defaults plus boards/devkitc1-kit/sdkconfig.defaults,
#                  with its own build/kit/sdkconfig (the root sdkconfig is not
#                  touched). Flash it with esptool from build/kit (docs/DEVELOPMENT.md).
#   --emu-storage  Build the emulator storage test image instead
#                  (test/emu/storage_image, ADR-0018) into build/emu-storage/.
#   --emu-radio    Build the emulator radio test image instead
#                  (test/emu/radio_image, ADR-0032) into build/emu-radio/.
#   --emu-lf       Build the emulator LF test image instead
#                  (test/emu/lf_image, ADR-0035) into build/emu-lf/.
#   --emu-usb      Build the emulator USB test image instead
#                  (test/emu/usb_image, ADR-0037) into build/emu-usb/.
#   --emu-fwupdate Build the emulator firmware-update test image instead
#                  (test/emu/fwupdate_image, ADR-0044) into build/emu-fwupdate/.
#
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

USE_DOCKER=false
EMU_STORAGE=false
EMU_RADIO=false
EMU_LF=false
EMU_USB=false
EMU_FWUPDATE=false
KIT=false

for arg in "$@"; do
    case "$arg" in
        --docker)
            USE_DOCKER=true
            ;;
        --emu-storage)
            EMU_STORAGE=true
            ;;
        --emu-radio)
            EMU_RADIO=true
            ;;
        --emu-lf)
            EMU_LF=true
            ;;
        --emu-usb)
            EMU_USB=true
            ;;
        --emu-fwupdate)
            EMU_FWUPDATE=true
            ;;
        --kit)
            KIT=true
            ;;
        *)
            echo "Usage: scripts/build.sh [--docker] [--kit | --emu-storage | --emu-radio | --emu-lf | --emu-usb | --emu-fwupdate]" >&2
            exit 2
            ;;
    esac
done

cd "$PROJECT_ROOT"

picked=0
for f in "$KIT" "$EMU_STORAGE" "$EMU_RADIO" "$EMU_LF" "$EMU_USB" "$EMU_FWUPDATE"; do
    [[ "$f" == "true" ]] && picked=$((picked + 1))
done
if [[ "$picked" -gt 1 ]]; then
    echo "ERROR: --kit, --emu-storage, --emu-radio, --emu-lf, --emu-usb and --emu-fwupdate build different images; pick one" >&2
    exit 2
fi

# Read the pinned IDF version.
if [[ ! -f .idf-version ]]; then
    echo "ERROR: .idf-version not found" >&2
    exit 1
fi
IDF_TAG="$(tr -d '[:space:]' < .idf-version)"

# The production image builds from the repository root; the storage test
# image from its own project directory, with its sdkconfig kept in its build
# directory. Absolute paths: the repository is /p inside the container.
ROOT_IN="$PROJECT_ROOT"
[[ "$USE_DOCKER" == "true" ]] && ROOT_IN=/p
IDF_ARGS=()
OUT="build/stark-one.elf, build/merged-binary.bin"
if [[ "$KIT" == "true" ]]; then
    # The production project with one more defaults file; ESP-IDF still adds each
    # file's .esp32s3 companion (sdkconfig.defaults.esp32s3) on its own.
    IDF_ARGS=(-B "$ROOT_IN/build/kit"
              -D "SDKCONFIG=$ROOT_IN/build/kit/sdkconfig"
              -D "SDKCONFIG_DEFAULTS=$ROOT_IN/sdkconfig.defaults;$ROOT_IN/boards/devkitc1-kit/sdkconfig.defaults")
    OUT="build/kit/stark-one.elf, build/kit/flash_args, build/kit/merged-binary.bin"
fi
if [[ "$EMU_STORAGE" == "true" ]]; then
    IDF_ARGS=(-C "$ROOT_IN/test/emu/storage_image" -B "$ROOT_IN/build/emu-storage"
              -D "SDKCONFIG=$ROOT_IN/build/emu-storage/sdkconfig")
    OUT="build/emu-storage/stark-one-emu-storage.elf, build/emu-storage/merged-binary.bin"
fi
if [[ "$EMU_RADIO" == "true" ]]; then
    IDF_ARGS=(-C "$ROOT_IN/test/emu/radio_image" -B "$ROOT_IN/build/emu-radio"
              -D "SDKCONFIG=$ROOT_IN/build/emu-radio/sdkconfig")
    OUT="build/emu-radio/stark-one-emu-radio.elf, build/emu-radio/merged-binary.bin"
fi
if [[ "$EMU_LF" == "true" ]]; then
    IDF_ARGS=(-C "$ROOT_IN/test/emu/lf_image" -B "$ROOT_IN/build/emu-lf"
              -D "SDKCONFIG=$ROOT_IN/build/emu-lf/sdkconfig")
    OUT="build/emu-lf/stark-one-emu-lf.elf, build/emu-lf/merged-binary.bin"
fi
if [[ "$EMU_USB" == "true" ]]; then
    IDF_ARGS=(-C "$ROOT_IN/test/emu/usb_image" -B "$ROOT_IN/build/emu-usb"
              -D "SDKCONFIG=$ROOT_IN/build/emu-usb/sdkconfig")
    OUT="build/emu-usb/stark-one-emu-usb.elf, build/emu-usb/merged-binary.bin"
fi
if [[ "$EMU_FWUPDATE" == "true" ]]; then
    IDF_ARGS=(-C "$ROOT_IN/test/emu/fwupdate_image" -B "$ROOT_IN/build/emu-fwupdate"
              -D "SDKCONFIG=$ROOT_IN/build/emu-fwupdate/sdkconfig")
    OUT="build/emu-fwupdate/stark-one-emu-fwupdate.elf, build/emu-fwupdate/merged-binary.bin"
fi

if [[ "$USE_DOCKER" == "true" ]]; then
    echo "Building with Docker: espressif/idf:${IDF_TAG}"
    if ! command -v docker >/dev/null 2>&1; then
        echo "ERROR: docker not found in PATH" >&2
        exit 1
    fi
    # Mount the project read-write at /p and build inside the container.
    # -e preserves the host user so output files are not owned by root.
    docker run --rm \
        -v "$PROJECT_ROOT:/p" \
        -w /p \
        -e "HOST_UID=$(id -u)" \
        -e "HOST_GID=$(id -g)" \
        "espressif/idf:${IDF_TAG}" \
        idf.py ${IDF_ARGS[@]+"${IDF_ARGS[@]}"} build merge-bin
else
    echo "Building with local ESP-IDF (IDF_TAG=${IDF_TAG})"
    if ! command -v idf.py >/dev/null 2>&1; then
        echo "ERROR: idf.py not found.  Run scripts/setup.sh first or use --docker." >&2
        exit 1
    fi
    idf.py ${IDF_ARGS[@]+"${IDF_ARGS[@]}"} build merge-bin
fi

echo "Build complete: $OUT"
