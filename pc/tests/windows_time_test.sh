#!/bin/bash
# Builds tests/windows_time_test.cpp for Windows, runs it on this Windows PC and
# compares every line with the time zone database (Python's zoneinfo in the
# Windows build image). Run from Git Bash on Windows:
#   bash tests/windows_time_test.sh
set -eo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/windows/tests
bash tools/in-docker-windows.sh x86_64-w64-mingw32-g++ -std=gnu++23 -O2 -static -Iplatform/windows/include \
  -include ht_win_compat.h tests/windows_time_test.cpp platform/windows/tz_win.cpp -o build/windows/tests/windows_time_test.exe
./build/windows/tests/windows_time_test.exe > build/windows/tests/windows_time_test.txt
bash tools/in-docker-windows.sh sh -c 'apk add -q --no-cache tzdata >/dev/null 2>&1; python3 tests/windows_time_check.py build/windows/tests/windows_time_test.txt'
