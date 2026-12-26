#!/bin/bash
# Runs a command in the Emscripten image with this folder as /work, HomeTiles,
# the folder above, as /work/hometiles, and Docker's own volume
# hometiles-web-build as /build (HOMETILES_WEB_BUILD names a folder instead).
here="$(cd "$(dirname "$0")/.." && (pwd -W 2>/dev/null || pwd))"
MSYS_NO_PATHCONV=1 exec docker run --rm -w /work -v "$here:/work" -v "$here/..:/work/hometiles" -v "${HOMETILES_WEB_BUILD:-hometiles-web-build}:/build" -e EM_CACHE=/build/emcache "${HOMETILES_WEB_IMAGE:-emscripten/emsdk:7.0.5}" "$@"
