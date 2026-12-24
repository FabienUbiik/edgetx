#!/bin/bash
# Build TX16S firmware with JR-bay power always on (EXTMODULE_PWR_ALWAYS_ON)
# and Sitronix ST1633 touch fallback (TOUCH_ST1633), in the official CI image.
# The version is <EdgeTX version>-TL<n>, see VERSION_TL in CMakeLists.txt.
# Usage: tools/build-tx16s-tl.sh
set -euo pipefail

IMAGE=ghcr.io/edgetx/edgetx-dev:2.12
SRC="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$SRC/build-tx16s-tl"

docker run --rm -v "$SRC":/src -w /src "$IMAGE" bash -c '
    set -eo pipefail
    rm -rf build-tx16s-tl && mkdir build-tx16s-tl && cd build-tx16s-tl
    cmake -DPCB=X10 -DPCBREV=TX16S -DEXTMODULE_PWR_ALWAYS_ON=ON \
          -DTOUCH_ST1633=ON -DCMAKE_BUILD_TYPE=Release \
          -DCMAKE_RULE_MESSAGES=OFF .. 2>&1 | tee cmake.log
    make -j"$(nproc)" arm-none-eabi 2>&1 | tee build.log
    make -C arm-none-eabi -j"$(nproc)" firmware 2>&1 | tee -a build.log
  '

for def in EXTMODULE_PWR_ALWAYS_ON TP_ST1633; do
  if ! grep -q -- "-D$def" \
      "$OUT"/arm-none-eabi/radio/src/CMakeFiles/*/flags.make; then
    echo "ERROR: $def not found in build flags" >&2
    exit 1
  fi
  echo "OK: $def active"
done

ls -l "$OUT/arm-none-eabi/firmware.bin"
