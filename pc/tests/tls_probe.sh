#!/bin/bash
# Inside the build image: tools/in-docker.sh tests/tls_probe.sh [host] [path]
set -e
A=third_party/arduino-esp32
I="-Iplatform/include -Ithird_party/http_parser"
for d in core FS Network Preferences NetworkClientSecure; do I="$I -I$A/$d"; done; I="$I -I$A/core/libb64"
g++ -std=gnu++2b -O1 -g -w -include esp_attr.h -DHOMETILES_ARDUINO_LOG=1 -DESP32=1 -DARDUINO=10819 $I tests/tls_probe.cpp \
  platform/src/{freertos,system,network,nvs,libc_extra,tls}.cpp $A/core/*.cpp $A/Network/*.cpp $A/NetworkClientSecure/*.cpp \
  -x c $A/core/stdlib_noniso.c $A/core/libb64/*.c -x none -lmbedtls -lmbedx509 -lmbedcrypto -Wl,--wrap=mbedtls_ssl_read -o /tmp/tls_probe
HOMETILES_DATA=/tmp/data /tmp/tls_probe "$@"
