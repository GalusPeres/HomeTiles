#!/bin/bash
# tests/tls_probe.cpp as a Windows program: HTTPS with the port's Arduino
# classes over HomeTiles' Windows sockets (platform/windows), run on this
# Windows PC. Needs the Windows libraries of tools/build-windows.sh. From Git
# Bash on Windows:
#   bash tests/tls_probe_windows.sh [host] [path]
set -eo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/windows/tests
bash tools/in-docker-windows.sh bash -c '
A=third_party/arduino-esp32; D=/build/win-deps
I="-Iplatform/windows/include -Iplatform/include -Ithird_party/http_parser -I$D/include"
for d in core FS Network Preferences NetworkClientSecure; do I="$I -I$A/$d"; done; I="$I -I$A/core/libb64"
x86_64-w64-mingw32-g++ -std=gnu++2b -O1 -w -static -include ht_win_compat.h -include esp_attr.h \
  -DHOMETILES_ARDUINO_LOG=1 -DHOMETILES_DESKTOP=1 -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DESP32=1 -DARDUINO=10819 $I \
  tests/tls_probe.cpp platform/src/{freertos,system,network,nvs,libc_extra,tls}.cpp \
  platform/windows/{sockets_posix,sockets_win,mbedtls_net_win,os_win,tz_win,network_win,dirent_win}.cpp \
  $A/core/*.cpp $A/Network/*.cpp $A/NetworkClientSecure/*.cpp -x c $A/core/stdlib_noniso.c $A/core/libb64/*.c -x none \
  $D/lib/libmbedtls.a $D/lib/libmbedx509.a $D/lib/libtfpsacrypto.a $D/lib/libmbedtls.a $D/lib/libmbedx509.a $D/lib/libtfpsacrypto.a \
  -lws2_32 -liphlpapi -lbcrypt -lwinmm -Wl,--wrap=mbedtls_ssl_read -o build/windows/tests/tls_probe.exe'
HOMETILES_DATA="$PWD/build/windows/tests/tls-data" ./build/windows/tests/tls_probe.exe "$@"
