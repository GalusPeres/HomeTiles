// Starts the sketch like the Arduino core does.
#include <signal.h>
#include <stdio.h>

#include <Arduino.h>

#include "ht_linux.h"
#include <psa/crypto.h>

#ifdef __EMSCRIPTEN__
// platform/web/demo_bridge.cpp: the demo panel starts paired.
extern "C" void ht_web_prepare();
#endif

int main() {
  setvbuf(stdout, nullptr, _IOLBF, 0);
  // A peer that closes its socket must be an error code, not the end.
  signal(SIGPIPE, SIG_IGN);
  // ESP-IDF starts the crypto library before the sketch.
  if (psa_crypto_init() != PSA_SUCCESS) {
    fprintf(stderr, "[Linux] The crypto library did not start\n");
    return 1;
  }
  ht_linux_mark("HomeTiles starts");
#ifdef __EMSCRIPTEN__
  ht_web_prepare();
#endif
  setup();
  ht_linux_mark("HomeTiles is ready");
  for (;;) loop();
}
