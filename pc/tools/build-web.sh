#!/bin/bash
# Builds HomeTiles for the browser inside the Emscripten image.
#   tools/in-docker-web.sh bash tools/build-web.sh [width] [height]
# Like tools/build.sh, the sources are copied to Docker's own volume (/build)
# and compiled there; the page comes back to build/web-<width>x<height>.
# mbedTLS (the version of the Linux build image) is built once from
# build/downloads/mbedtls/mbedtls-*.tar.bz2.
set -eo pipefail
cd /work
w=${1:-1280}; h=${2:-800}; name=web-${w}x${h}; out=/build/$name
mkdir -p "$out" "build/$name"
jobs=$(nproc)

mb=/build/mbedtls-web
if [ ! -f "$mb/lib/libmbedcrypto.a" ]; then
  archive=$(ls build/downloads/mbedtls/mbedtls-*.tar.bz2 | tail -1)
  rm -rf /build/mbedtls-src /build/mbedtls-build && mkdir -p /build/mbedtls-src
  tar -xjf "$archive" -C /build/mbedtls-src --strip-components=1
  # Several tasks use the crypto library at once, like on the panels.
  (cd /build/mbedtls-src/tf-psa-crypto && python3 scripts/config.py set MBEDTLS_THREADING_C && python3 scripts/config.py set MBEDTLS_THREADING_PTHREAD)
  emcmake cmake -S /build/mbedtls-src -B /build/mbedtls-build -DCMAKE_BUILD_TYPE=Release \
    -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF -DCMAKE_C_FLAGS=-pthread -DCMAKE_INSTALL_PREFIX="$mb" > build/$name.mbedtls.log 2>&1
  cmake --build /build/mbedtls-build -j "$jobs" >> build/$name.mbedtls.log 2>&1
  cmake --install /build/mbedtls-build >> build/$name.mbedtls.log 2>&1 || { tail -30 build/$name.mbedtls.log; exit 1; }
  echo "mbedTLS: $(ls "$mb/lib")"
fi

python3 tools/sync-sources.py /build/src-web

generator=(); command -v ninja > /dev/null && generator=(-G Ninja)
emcmake cmake -S /build/src-web -B "$out" "${generator[@]}" -DCMAKE_BUILD_TYPE=Release \
  -DHOMETILES_WIDTH="$w" -DHOMETILES_HEIGHT="$h" -DHOMETILES_TEST_BUILD="${HOMETILES_TEST_BUILD:-OFF}" -DHOMETILES_MBEDTLS="$mb" > "build/$name.cmake.log" 2>&1 || { tail -30 "build/$name.cmake.log"; exit 1; }
start=$(date +%s)
cmake --build "$out" -j "$jobs" -- $([ ${#generator[@]} -gt 0 ] && echo "-k 0" || echo "-k") > "build/$name.log" 2>&1 && status=0 || status=$?
echo "build: $(( $(date +%s) - start )) s, exit $status"
grep -E 'error:|undefined symbol|multiple definition' "build/$name.log" | sed -E 's/^.*: (error|undefined|multiple)/\1/' | sort | uniq -c | sort -rn | head -80 || true
if [ $status = 0 ]; then
  cp "$out"/hometiles.js "$out"/hometiles.wasm "build/$name/"
  [ -f "$out/hometiles.worker.js" ] && cp "$out/hometiles.worker.js" "build/$name/"
  [ -f "$out/hometiles.data" ] && cp "$out/hometiles.data" "build/$name/"
  cp web/* "build/$name/"
  ls -la "build/$name/"
fi
exit $status
