HomeTiles in the browser: the same firmware, built with Emscripten from
https://github.com/GalusPeres/HomeTiles at commit 0bc2301aae364da2cf9c5ed70559bc9a37b8c99e.
Its folder pc/ holds what stands between it and a browser, with the parts of
arduino-esp32 it uses (LGPL 2.1), and builds it: pc/README.md. LVGL,
ArduinoJson and mbedTLS come at the versions named in pc/tools/fetch-deps.sh.
