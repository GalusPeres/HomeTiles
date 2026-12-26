// The I/O page's drivers on a computer: there are no pins, so nothing opens and
// the page says so. HomeTiles' own ones talk to the ESP32's counters and its
// remote control unit.
#include "src/io/dht_reader.h"
#include "src/io/hardware_inputs.h"
#include "src/io/led_strip.h"

namespace dht_reader {
int8_t open(int8_t, bool) { return -1; }
void close(int8_t) {}
bool start(int8_t) { return false; }
Result take(int8_t, dht_frame::Values&) { return Result::Failed; }
}  // namespace dht_reader

namespace led_strip {
int8_t open(int8_t, led_effects::Model, uint16_t, uint16_t) { return -1; }
void close(int8_t) {}
void set(int8_t, const led_effects::Light&) {}
}  // namespace led_strip

namespace hardware_inputs {
int8_t openButton(int8_t, bool) { return -1; }
int8_t openEncoder(int8_t, int8_t, int8_t) { return -1; }
void setEncoder(int8_t, bool, uint8_t) {}
void close(int8_t) {}
bool next(int8_t, uint32_t, Event&) { return false; }
}  // namespace hardware_inputs
