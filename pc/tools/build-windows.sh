#!/bin/bash
# Builds the Windows program of one screen size inside the Windows image.
#   tools/in-docker-windows.sh bash tools/build-windows.sh [width] [height]
# Like tools/build.sh, the sources are copied to Docker's own volume (/build)
# and compiled there. The first run builds SDL3, mbedTLS (the version of the
# Linux build) and libjpeg-turbo (the same) for Windows from build/downloads;
# they stay in /build/win-deps. The program comes back to
# build/windows/<width>x<height>/hometiles.exe.
set -eo pipefail
cd /work
w=${1:-1280}; h=${2:-800}; name=${w}x${h}; out=/build/win-$name
deps=/build/win-deps; jobs=$(nproc)
mkdir -p "$out" "build/windows/$name" "$deps"
toolchain=(-DCMAKE_TOOLCHAIN_FILE=/work/tools/windows.cmake -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$deps)

# A library's own settings, changed in its sources before it is built.
configure_mbedtls() {
  python3 tf-psa-crypto/scripts/config.py set MBEDTLS_THREADING_C
  python3 tf-psa-crypto/scripts/config.py set MBEDTLS_THREADING_PTHREAD
  # Its Windows network layer would hand HomeTiles' socket numbers to Winsock
  # as handles: platform/windows/mbedtls_net_win.cpp takes its place.
  python3 scripts/config.py unset MBEDTLS_NET_C
}

# One library from its archive in build/downloads: name, archive pattern, CMake options.
# The stamp holds the library's settings: changed settings build it again.
library() {
  local lib=$1 pattern=$2; shift 2
  local settings; settings=$(declare -f "configure_$lib" || true)
  [ -f "$deps/.done-$lib" ] && [ "$(cat "$deps/.done-$lib")" = "$settings" ] && return 0
  local archive; archive=$(ls build/downloads/$pattern | tail -1)
  echo "Building $lib for Windows from ${archive##*/}"
  rm -rf "/build/$lib-src" "/build/$lib-build"; mkdir -p "/build/$lib-src"
  tar -xf "$archive" -C "/build/$lib-src" --strip-components=1
  if [ -n "$settings" ]; then (cd "/build/$lib-src" && "configure_$lib") > /dev/null; fi
  { cmake -S "/build/$lib-src" -B "/build/$lib-build" -G Ninja "${toolchain[@]}" "$@" &&
    cmake --build "/build/$lib-build" -j "$jobs" && cmake --install "/build/$lib-build"; } > "build/windows/$lib.log" 2>&1 ||
    { tail -30 "build/windows/$lib.log"; exit 1; }
  printf '%s' "$settings" > "$deps/.done-$lib"
}
library sdl3 'sdl3/SDL3-*.tar.gz' -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF -DSDL_EXAMPLES=OFF -DSDL_TESTS=OFF
library mbedtls 'mbedtls/mbedtls-*.tar.bz2' -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF \
  -DUSE_SHARED_MBEDTLS_LIBRARY=OFF -DUSE_STATIC_MBEDTLS_LIBRARY=ON
library libjpeg-turbo 'libjpeg-turbo/libjpeg-turbo-*.tar.gz' -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DWITH_TURBOJPEG=OFF
# The programs' icon in every size Windows asks for, from HomeTiles' favicon.
if [ ! -f $deps/hometiles.ico ] || [ hometiles/docs/images/favicon.svg -nt $deps/hometiles.ico ]; then
  rm -rf /build/win-icon; mkdir -p /build/win-icon
  for px in 16 20 24 32 40 48 64 96 128 256; do rsvg-convert -w $px -h $px hometiles/docs/images/favicon.svg -o /build/win-icon/$px.png; done
  magick /build/win-icon/{16,20,24,32,40,48,64,96,128,256}.png $deps/hometiles.ico
fi

python3 tools/sync-sources.py /build/src-win
cmake -S /build/src-win -B "$out" -G Ninja -DCMAKE_TOOLCHAIN_FILE=/build/src-win/tools/windows.cmake \
  -DHOMETILES_WIDTH="$w" -DHOMETILES_HEIGHT="$h" -DHOMETILES_TEST_BUILD="${HOMETILES_TEST_BUILD:-OFF}" -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
  > "build/windows/$name.cmake.log" 2>&1 || { tail -30 "build/windows/$name.cmake.log"; exit 1; }
start=$(date +%s)
ninja -C "$out" -k 0 > "build/windows/$name.log" 2>&1 && status=0 || status=$?
echo "ninja: $(( $(date +%s) - start )) s, $(grep -oE '^\[[0-9]+/[0-9]+\]' "build/windows/$name.log" | tail -1)"
grep -E 'error:|undefined reference|multiple definition' "build/windows/$name.log" | sed -E 's/^.*: (error|undefined|multiple)/\1/' | sort | uniq -c | sort -rn | head -80 || true
if [ $status = 0 ]; then
  x86_64-w64-mingw32-strip -o "build/windows/$name/hometiles.exe.new" "$out/hometiles.exe"
  mv -f "build/windows/$name/hometiles.exe.new" "build/windows/$name/hometiles.exe"
  x86_64-w64-mingw32-strip -o build/windows/HomeTiles.exe.new "$out/launcher.exe" && mv -f build/windows/HomeTiles.exe.new build/windows/HomeTiles.exe
  ls -la "build/windows/$name/hometiles.exe"
fi
exit $status
