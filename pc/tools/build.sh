#!/bin/bash
# Builds one screen size inside the build image.
#   tools/in-docker.sh tools/build.sh [width] [height] [arm64|armhf|-] [measure]
# Sources are copied to Docker's own volume (/build) and compiled there: every
# read and write through the Windows folder costs several times as much. The
# program and the log come back to build/.
set -eo pipefail
cd /work
w=${1:-1280}; h=${2:-800}; arch=${3#-}; name=${w}x${h}${arch:+-$arch}; out=/build/$name
mkdir -p "$out" "build/$name"
python3 tools/sync-sources.py /build/src
cmake -S /build/src -B "$out" -G Ninja ${arch:+-DCMAKE_TOOLCHAIN_FILE=/build/src/tools/$arch.cmake} -DHOMETILES_WIDTH="$w" -DHOMETILES_HEIGHT="$h" -DHOMETILES_MEASURE=$([ "$4" = measure ] && echo ON || echo OFF) \
  -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache > "build/$name.cmake.log" 2>&1 || { tail -30 "build/$name.cmake.log"; exit 1; }
start=$(date +%s)
ninja -C "$out" -k 0 > "build/$name.log" 2>&1 && status=0 || status=$?
echo "ninja: $(( $(date +%s) - start )) s, $(grep -oE '^\[[0-9]+/[0-9]+\]' "build/$name.log" | tail -1)"
grep -E 'error:|undefined reference|multiple definition' "build/$name.log" | sed -E 's/^.*: (error|undefined|multiple)/\1/' | sort | uniq -c | sort -rn | head -80 || true
# Moved into place: a panel that runs the old file keeps it.
if [ $status = 0 ]; then cp "$out/hometiles" "build/$name/hometiles.new"; mv -f "build/$name/hometiles.new" "build/$name/hometiles"; ls -la "build/$name/hometiles"; fi
exit $status
