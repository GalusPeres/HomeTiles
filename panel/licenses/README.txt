HomeTiles in the browser: the same firmware, built with Emscripten from
https://github.com/GalusPeres/HomeTiles at commit 695609b794a64b19b5404e5e859774f829a0fa32.
Its folder pc/ holds what stands between it and a browser, with the parts of
arduino-esp32 it uses (LGPL 2.1), and builds it: pc/README.md. LVGL,
ArduinoJson and mbedTLS come at the versions named in pc/tools/fetch-deps.sh.
