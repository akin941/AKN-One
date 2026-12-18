#!/usr/bin/env bash
#
# scripts/build_node.sh — build the ESP32-C3 ESP-NOW helper-node firmware (AKN-0029,
# ADR-0076). The node is a separate ESP-IDF project in node/ (target esp32c3); it is
# not part of the AKN main firmware build.
#
# Output: node/build/akn-node.bin, node/build/flash_args and node/build/akn-node.elf.
# Flash (from node/build, replacing the port with the board's):
#   esptool.py --chip esp32c3 -p /dev/ttyUSB0 -b 460800 write_flash @flash_args
#
# Usage:  scripts/build_node.sh [--docker | --local] [--clean]
#
#   --docker   Build inside the pinned espressif/idf Docker image (default when docker
#              is available; node/ is mounted at /p/node).
#   --local    Build with a local ESP-IDF installation (idf.py on PATH).
#   --clean    Delete node/build before building.
#
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

USE_DOCKER=auto
CLEAN=false

for arg in "$@"; do
    case "$arg" in
        --docker) USE_DOCKER=true ;;
        --local)  USE_DOCKER=false ;;
        --clean)  CLEAN=true ;;
        *)
            echo "Usage: scripts/build_node.sh [--docker | --local] [--clean]" >&2
            exit 2
            ;;
    esac
done

cd "$PROJECT_ROOT"

if [[ ! -f .idf-version ]]; then
    echo "ERROR: .idf-version not found" >&2
    exit 1
fi
IDF_TAG="$(tr -d '[:space:]' < .idf-version)"

if [[ "$CLEAN" == "true" ]]; then
    rm -rf "$PROJECT_ROOT/node/build"
fi

TARGET=esp32c3

if [[ "$USE_DOCKER" == "auto" ]]; then
    if command -v docker >/dev/null 2>&1; then
        USE_DOCKER=true
    else
        USE_DOCKER=false
    fi
fi

if [[ "$USE_DOCKER" == "true" ]]; then
    echo "Building akn-node (${TARGET}) with Docker: espressif/idf:${IDF_TAG}"
    if ! command -v docker >/dev/null 2>&1; then
        echo "ERROR: docker not found in PATH" >&2
        exit 1
    fi
    # Same layout as scripts/build.sh: the repository is /p, the node project is
    # /p/node; its default build directory is node/build.
    docker run --rm \
        -v "$PROJECT_ROOT:/p" \
        -w /p/node \
        -e "HOST_UID=$(id -u)" \
        -e "HOST_GID=$(id -g)" \
        "espressif/idf:${IDF_TAG}" \
        bash -lc "idf.py -DIDF_TARGET=${TARGET} build"
else
    echo "Building akn-node (${TARGET}) with local ESP-IDF (IDF_TAG=${IDF_TAG})"
    if ! command -v idf.py >/dev/null 2>&1; then
        echo "ERROR: idf.py not found.  Run scripts/setup.sh first or use --docker." >&2
        exit 1
    fi
    (cd "$PROJECT_ROOT/node" && idf.py -DIDF_TARGET="$TARGET" build)
fi

BIN="$PROJECT_ROOT/node/build/akn-node.bin"
if [[ ! -f "$BIN" ]]; then
    echo "ERROR: expected $BIN was not produced" >&2
    exit 1
fi

echo "Build complete: node/build/akn-node.bin"
echo "  also: node/build/akn-node.elf, node/build/flash_args"
echo "  flash: esptool.py --chip ${TARGET} -p <PORT> -b 460800 write_flash @node/build/flash_args"
