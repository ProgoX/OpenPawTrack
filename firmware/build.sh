#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the tracker firmware locally (Linux x86_64). Sets up a Zephyr workspace
# in ./.zephyr-ws on first run (~1.5 GB). Result: build/zephyr/zephyr.uf2
set -euo pipefail
ZEPHYR_VERSION=v4.5.0
SDK_VERSION=1.0.1
HERE="$(cd "$(dirname "$0")" && pwd)"
WS="${ZEPHYR_WS:-$HERE/.zephyr-ws}"
mkdir -p "$WS" && cd "$WS"
[ -d .venv ] || python3 -m venv .venv
. .venv/bin/activate
pip install -q west
if [ ! -d zephyr ]; then
  west init --clone-opt=--depth=1 -m https://github.com/zephyrproject-rtos/zephyr --mr "$ZEPHYR_VERSION" .
fi
# only the modules the tracker needs (loramac-node provides the SX126x Kconfig)
west config manifest.project-filter -- '-.*,+cmsis.*,+hal_nordic,+segger,+picolibc,+loramac-node'
west update --narrow -o=--depth=1
pip install -q -r zephyr/scripts/requirements-base.txt
SDK="$WS/zephyr-sdk-$SDK_VERSION"
if [ ! -d "$SDK/gnu/arm-zephyr-eabi" ]; then
  B=https://github.com/zephyrproject-rtos/sdk-ng/releases/download/v$SDK_VERSION
  curl -sSfL "$B/zephyr-sdk-${SDK_VERSION}_linux-x86_64_minimal.tar.xz" | tar xJ
  mkdir -p "$SDK/gnu"
  curl -sSfL "$B/toolchain_gnu_linux-x86_64_arm-zephyr-eabi.tar.xz" | tar xJ -C "$SDK/gnu"
fi
export ZEPHYR_BASE="$WS/zephyr" ZEPHYR_SDK_INSTALL_DIR="$SDK"
west build -p auto -b rak4631 -d "$HERE/build" "$HERE/tracker"
echo "UF2: $HERE/build/zephyr/zephyr.uf2"
