#pragma once

#include <sdkconfig.h>

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <stdint.h>

#include "src/devices/common/p4_dsi_camera_presenter.h"
#include "src/ui/navigation/card_grow.h"

// A smaller copy of a card for the pictures in which it opens or closes, made
// by the picture engine (PPA) that also turns the UI's bands. One at a time,
// the loop's task.
namespace p4_card_zoom {

struct Job {
  const uint16_t* from = nullptr;  // a framebuffer with the whole card
  int32_t width = 0;               // pixels in a row, of both pictures
  int32_t rows = 0;                // of the framebuffer
  card_grow::Rect source;          // the whole card on the panel
  uint16_t* to = nullptr;          // the smaller picture's memory, on a cache line
  int32_t first_row = 0;           // the panel's row it begins with
  int32_t to_rows = 0;
  uint32_t to_bytes = 0;           // whole cache lines
  card_grow::Rect at;              // the smaller card's place on the panel
  int32_t of16 = 16;
};

enum class State : uint8_t { Idle, Busy, Done, Hung };

// False: not now (the engine rests after a fault, a cover is being decoded).
bool start(const Job& job, const p4_dsi_camera_presenter::PpaRuntime& runtime);
// Without waiting. Hung: the engine never answered; nothing but a restart
// helps, and it keeps its memory.
State state();
State wait();
uint32_t took_us();

}  // namespace p4_card_zoom

#endif  // CONFIG_IDF_TARGET_ESP32P4
