#pragma once

#include <stdint.h>

#include "src/io/dht_frame.h"

// DHT22 and DHT11 sensors on free GPIOs. The chip's pulse receiver (RMT)
// measures their answer, so neither the loop nor an interrupt lock waits for
// its 5 ms. The loop task opens, closes, asks and reads them.
namespace dht_reader {

constexpr int8_t kNoSlot = -1;
// The chips have four pulse receivers.
constexpr uint8_t kMaxSensors = 4;

// Returns the sensor's slot, kNoSlot when there is none left.
int8_t open(int8_t gpio, bool dht11);
void close(int8_t slot);

// Asks for a reading; the answer is there within 30 ms.
bool start(int8_t slot);

enum class Result : uint8_t { Busy, Done, Failed };
Result take(int8_t slot, dht_frame::Values& out);

}  // namespace dht_reader
