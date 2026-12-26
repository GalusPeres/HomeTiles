#!/bin/bash
# Runs a command in the Windows build image with this folder as /work, HomeTiles,
# the folder above, as /work/hometiles, and Docker's own volume
# hometiles-windows-build as /build (sources, objects and the libraries built
# for Windows; HOMETILES_WINDOWS_BUILD names a folder instead).
here="$(cd "$(dirname "$0")/.." && (pwd -W 2>/dev/null || pwd))"
docker image inspect hometiles-windows-build >/dev/null 2>&1 ||
  docker build -q -t hometiles-windows-build -f "$here/docker/Dockerfile.windows" "$here/docker" >/dev/null
MSYS_NO_PATHCONV=1 exec docker run --rm -v "$here:/work" -v "$here/..:/work/hometiles" -v "${HOMETILES_WINDOWS_BUILD:-hometiles-windows-build}:/build" -e CCACHE_DIR=/build/ccache hometiles-windows-build "$@"
