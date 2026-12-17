#pragma once

#include <stddef.h>
#include <stdint.h>

// One answer of a DHT22 or DHT11, without hardware: dht_reader.cpp feeds it,
// tools/tests/io/test-dht-frame.mjs runs it on the host.
namespace dht_frame {

struct Values {
  float temperature = 0.0f;
  float humidity = 0.0f;
};

constexpr size_t kBits = 40;

// `highs_us` are the line's high phases in their order. The last 40 are the
// bits, about 26 us for a 0 and 70 us for a 1; those before them belong to the
// request and the sensor's greeting.
inline bool decode(const uint16_t* highs_us, size_t count, bool dht11, Values& out) {
  if (count < kBits) return false;
  const uint16_t* bits = highs_us + count - kBits;
  uint8_t data[5] = {};
  for (size_t i = 0; i < kBits; ++i) {
    if (bits[i] < 10 || bits[i] > 100) return false;
    data[i / 8] = static_cast<uint8_t>((data[i / 8] << 1) | (bits[i] > 48 ? 1 : 0));
  }
  if (static_cast<uint8_t>(data[0] + data[1] + data[2] + data[3]) != data[4]) return false;
  Values values;
  if (dht11) {
    values.humidity = data[0] + data[1] * 0.1f;
    values.temperature = data[2] + (data[3] & 0x7F) * 0.1f;
    if (data[3] & 0x80) values.temperature = -values.temperature;
  } else {
    values.humidity = ((data[0] << 8) | data[1]) * 0.1f;
    values.temperature = (((data[2] & 0x7F) << 8) | data[3]) * 0.1f;
    if (data[2] & 0x80) values.temperature = -values.temperature;
  }
  // Air is never without humidity: five zero bytes have a right checksum.
  if (values.humidity <= 0.0f || values.humidity > 100.0f ||
      values.temperature < -40.0f || values.temperature > 80.0f) {
    return false;
  }
  out = values;
  return true;
}

}  // namespace dht_frame
