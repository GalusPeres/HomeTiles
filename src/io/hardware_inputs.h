#pragma once

#include <stdint.h>

#include "src/io/input_gestures.h"

// Push buttons and rotary encoders on free GPIOs. A timer reads the contacts
// every 5 ms and the chip's pulse counter follows the encoders, so nothing is
// lost while the loop draws a frame (up to 170 ms on the ESP32-S3). The loop
// task opens, closes and reads them.
namespace hardware_inputs {

// One slot per channel of the I/O page. The chips have four pulse counters,
// so at most four of them can be encoders.
constexpr uint8_t kMaxSlots = 8;
constexpr uint8_t kMaxEncoders = 4;
constexpr int8_t kNoSlot = -1;

struct Event {
  input_gestures::Event type = input_gestures::Event::None;
  // Clicks of a turn since the last event, 0 for a press.
  uint16_t steps = 0;
};

// A push button to ground (`to_ground`, with the chip's pull-up) or to 3.3 V
// (pull-down). Returns its slot, kNoSlot when none is free.
int8_t openButton(int8_t gpio, bool to_ground);
// An encoder on two pins with its common pin at ground; `gpio_key` is its
// push button to ground, below 0 without one.
int8_t openEncoder(int8_t gpio_a, int8_t gpio_b, int8_t gpio_key);
// How the encoder's counts are read; may change while it runs.
void setEncoder(int8_t slot, bool reversed, uint8_t counts_per_click);
// Frees the slot and leaves its pins as floating inputs.
void close(int8_t slot);

// The slot's next event up to `now_ms`; false without one.
bool next(int8_t slot, uint32_t now_ms, Event& out);

}  // namespace hardware_inputs
