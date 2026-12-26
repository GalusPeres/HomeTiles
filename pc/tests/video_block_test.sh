#!/bin/bash
# tests/video_block_test.sh: builds and runs tests/video_block_test.cpp, with
# the checks for memory errors when the compiler has them.
here="$(cd "$(dirname "$0")/.." && (pwd -W 2>/dev/null || pwd))"
MSYS_NO_PATHCONV=1 docker run --rm -v "$here:/work" hometiles-linux-build sh -c '
cd /work; apk add -q --no-cache compiler-rt >/dev/null 2>&1
build() { clang++ -std=c++23 -O1 -g -w "$@" -Iplatform/include -Iplatform/overlay tests/video_block_test.cpp -ljpeg -o /tmp/t; }
if build -fsanitize=address,undefined 2>/dev/null; then echo "with memory checks"; else echo "without memory checks"; build || exit 1; fi
for m in good tinted silent damaged missing dies; do /tmp/t $m || bad=1; done; exit ${bad:-0}'
