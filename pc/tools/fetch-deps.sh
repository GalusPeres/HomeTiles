#!/bin/bash
# Fetches what the builds need beside this folder, each at a fixed version and
# checked: LVGL and ArduinoJson (the versions of sketch.yaml) by their commit,
# the archives of mbedTLS, SDL3 and libjpeg-turbo by their SHA-256. What is
# there already stays.
#   tools/fetch-deps.sh
set -eo pipefail
cd "$(dirname "$0")/.."

repository() {
  local folder=$1 url=$2 tag=$3 commit=$4
  if [ "$(git -C "$folder" rev-parse HEAD 2>/dev/null)" != "$commit" ]; then
    rm -rf "$folder"
    git -c advice.detachedHead=false -c core.autocrlf=false clone -q --depth 1 --branch "$tag" "$url" "$folder"
  fi
  [ "$(git -C "$folder" rev-parse HEAD)" = "$commit" ] || { echo "$folder: $tag is not $commit"; exit 1; }
  echo "$folder: $tag"
}
archive() {
  local file=build/downloads/$1 url=$2 sum=$3
  mkdir -p "$(dirname "$file")"
  [ -f "$file" ] || { curl -fsSL --retry 5 --retry-all-errors -o "$file.part" "$url" && mv "$file.part" "$file"; }
  echo "$sum  $file" | sha256sum -c - || { rm -f "$file"; exit 1; }
}

repository third_party/lvgl https://github.com/lvgl/lvgl.git v9.6.0 80ca777e37a2b176770726a02e07a6fb79ef0b39
repository third_party/ArduinoJson https://github.com/bblanchon/ArduinoJson.git v7.4.3 77771d3c07668e01d8f52acb03910c1110bb373f
archive mbedtls/mbedtls-4.1.2.tar.bz2 \
  https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-4.1.2/mbedtls-4.1.2.tar.bz2 \
  392215e5e4846df04e2f4c4516079303bd73edde837d8f3e68fb4d4d7ddf0126
archive sdl3/SDL3-3.4.22.tar.gz \
  https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz \
  60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
archive libjpeg-turbo/libjpeg-turbo-3.1.3.tar.gz \
  https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.1.3/libjpeg-turbo-3.1.3.tar.gz \
  075920b826834ac4ddf97661cc73491047855859affd671d52079c6867c1c6c0
