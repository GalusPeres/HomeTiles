#!/bin/bash
# Runs a command in the Alpine build image with this folder as /work and
# HomeTiles, the folder above, as /work/hometiles.
# HOMETILES_IMAGE picks another one (hometiles-linux-arm64, hometiles-linux-armhf).
here="$(cd "$(dirname "$0")/.." && (pwd -W 2>/dev/null || pwd))"
MSYS_NO_PATHCONV=1 exec docker run --rm -v "$here:/work" -v "$here/..:/work/hometiles" -v hometiles-linux-build:/build -e CCACHE_DIR=/build/ccache "${HOMETILES_IMAGE:-hometiles-linux-build}" "$@"
