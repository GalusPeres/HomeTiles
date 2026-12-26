#!/bin/bash
# Puts the Windows programs built by tools/build-windows.sh into one folder and
# a ZIP file: HomeTiles.exe asks for the screen size and starts
# formats/hometiles-<width>x<height>.exe. Nothing is installed; settings live
# in %LOCALAPPDATA%\HomeTiles\<width>x<height>.
#   tools/in-docker-windows.sh bash tools/package-windows.sh
set -eo pipefail
cd /work
sizes="1280x800 1280x720 1024x600 800x480 720x720 480x800 480x480"
out=build/windows/package; dir=$out/HomeTiles
rm -rf "$out"; mkdir -p "$dir/formats"
cp build/windows/HomeTiles.exe "$dir/"
for size in $sizes; do
  [ -f "build/windows/$size/hometiles.exe" ] || { echo "missing: $size (tools/build-windows.sh ${size%x*} ${size#*x})"; exit 1; }
  cp "build/windows/$size/hometiles.exe" "$dir/formats/hometiles-$size.exe"
done
# The terms of everything in the programs.
licenses=$dir/licenses; mkdir -p "$licenses"
cp hometiles/LICENSE "$licenses/HomeTiles.txt"
cp hometiles/website/LGPL-2.1.txt "$licenses/arduino-esp32-LGPL-2.1.txt"
cp hometiles/src/audio/helix_mp3/RPSL.txt "$licenses/Helix-MP3-RPSL.txt"
cp hometiles/src/audio/helix_mp3/LICENSE.txt "$licenses/Helix-MP3.txt"
cp third_party/lvgl/LICENCE.txt "$licenses/LVGL.txt"
cp third_party/ArduinoJson/LICENSE.txt "$licenses/ArduinoJson.txt"
of_archive() { local archive; archive=$(ls build/downloads/$1 | tail -1); tar -xOf "$archive" "$(tar -tf "$archive" | head -1 | cut -d/ -f1)/$2" > "$licenses/$3"; }
of_archive 'sdl3/SDL3-*.tar.gz' LICENSE.txt SDL3.txt
of_archive 'mbedtls/mbedtls-*.tar.bz2' LICENSE mbedTLS.txt
of_archive 'libjpeg-turbo/libjpeg-turbo-*.tar.gz' LICENSE.md libjpeg-turbo.md
cat > "$licenses/README.txt" <<'END'
HomeTiles for Windows: the same firmware as on the panels, built from
https://github.com/GalusPeres/HomeTiles. Its folder pc holds what stands between
it and Windows, with the parts of arduino-esp32 it uses (LGPL 2.1), and builds
these programs: pc/README.md.
END
version=$(sed -n 's/^#define FW_VERSION "\(.*\)"/\1/p' hometiles/version.txt | head -1)
if [ -n "$HOMETILES_TEST_BUILD" ]; then
  version=$(sed -n 's/^#define HOMETILES_BETA_VERSION "\(.*\)"/\1/p' hometiles/src/core/firmware/firmware_version.h)
fi
zip="build/windows/HomeTiles-Windows${version:+-$version}.zip"
rm -f "$zip"
(cd "$out" && zip -q -r -9 "/work/$zip" HomeTiles)
ls -la "$zip"; sha256sum "$zip"
(cd "$dir" && find . -type f -exec ls -la {} \; | awk '{print $5, $9}')
