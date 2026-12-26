// The PC program's start. The window and its events stay on the main thread,
// which SDL wants; HomeTiles' setup() and loop() run in a task of their own,
// as the ESP32's Arduino core runs them (loopTask). Closing the window is
// pulling the plug: every setting is already saved when it changes.
#include <stdio.h>
#include <stdlib.h>

#include <Arduino.h>
#include <psa/crypto.h>

#include "ht_desktop.h"
#include "ht_linux.h"
#ifdef _WIN32
#include "ht_windows.h"
#endif

namespace {

void loop_task(void*) {
  setup();
  ht_linux_mark("HomeTiles is ready");
  for (;;) loop();
}

}  // namespace

int main() {
  char title[64];
  snprintf(title, sizeof(title), "HomeTiles %dx%d", HOMETILES_LINUX_WIDTH, HOMETILES_LINUX_HEIGHT);
#ifdef _WIN32
  ht_win_init();
  // The data folder, the log file and one program per size.
  ht_win_prepare(HOMETILES_LINUX_WIDTH, HOMETILES_LINUX_HEIGHT, title);
#endif
  // ESP-IDF starts the crypto library before the sketch.
  if (psa_crypto_init() != PSA_SUCCESS) {
    fprintf(stderr, "[Linux] The crypto library did not start\n");
    return 1;
  }
  ht_linux_mark("HomeTiles starts");
  printf("[Desktop] Data folder: %s\n", ht_linux_data_dir().c_str());
  if (!ht_window_open(HOMETILES_LINUX_WIDTH, HOMETILES_LINUX_HEIGHT, title)) return 1;
  xTaskCreate(loop_task, "loopTask", 16384, nullptr, 1, nullptr);
  ht_window_run();
  printf("[Desktop] The window was closed\n");
  fflush(stdout);
  fflush(stderr);
  // Other threads still run: no static destructors.
  _exit(0);
}
