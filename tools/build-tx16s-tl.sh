#!/bin/bash
# Build TX16S firmware with JR-bay power always on (EXTMODULE_PWR_ALWAYS_ON)
# and Sitronix ST1633 touch fallback (TOUCH_ST1633), in the official CI image.
# Usage: tools/build-tx16s-tl.sh   (run from the repository root)
set -euo pipefail

IMAGE=ghcr.io/edgetx/edgetx-dev:2.12
SRC="$(cd "$(dirname "$0")/.." && pwd)"

docker run --rm -v "$SRC":/src -w /src \
  -e EDGETX_VERSION_PREFIX= \
  -e EDGETX_VERSION_SUFFIX=TL \
  "$IMAGE" bash -c '
    set -e
    rm -rf build-tx16s-tl && mkdir build-tx16s-tl && cd build-tx16s-tl
    cmake -DPCB=X10 -DPCBREV=TX16S -DEXTMODULE_PWR_ALWAYS_ON=ON \
          -DTOUCH_ST1633=ON -DCMAKE_BUILD_TYPE=Release \
          -DCMAKE_RULE_MESSAGES=OFF .. | tee cmake.log
    make -j"$(nproc)" arm-none-eabi 2>&1 | tee build.log
    make -C arm-none-eabi -j"$(nproc)" firmware 2>&1 | tee -a build.log
  '

LOG="$SRC/build-tx16s-tl/build.log"
for def in EXTMODULE_PWR_ALWAYS_ON TP_ST1633; do
  grep -q -- "-D$def" "$SRC/build-tx16s-tl/arm-none-eabi/CMakeCache.txt" \
    "$SRC"/build-tx16s-tl/arm-none-eabi/radio/src/CMakeFiles/*/flags.make 2>/dev/null \
    && echo "OK: $def active" || echo "WARNING: $def not found in build flags"
done
ls -l "$SRC"/build-tx16s-tl/arm-none-eabi/firmware.bin 2>/dev/null || echo "firmware.bin not found; check $LOG"
