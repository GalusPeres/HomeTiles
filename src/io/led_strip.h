#pragma once

#include <stdint.h>

#include "src/io/led_effects.h"

// Addressable LED strips (WS2812B, WS2811, SK6812 RGBW) on free GPIOs. The
// chip's pulse sender (RMT, with DMA where it has one) sends each frame; a
// small task draws the effects and fades, so the display's slow frames do not
// make them stutter. The loop task opens, closes and sets them.
namespace led_strip {

constexpr int8_t kNoSlot = -1;
// The chips have one pulse sender with DMA; a second strip works without.
constexpr uint8_t kMaxStrips = 2;
constexpr uint16_t kMaxLeds = 300;

int8_t open(int8_t gpio, led_effects::Model model, uint16_t count, uint16_t supply_ma);
// Turns the strip dark, then frees its pin.
void close(int8_t slot);
// What the strip shows from now on; brightness and color fade over.
void set(int8_t slot, const led_effects::Light& light);

}  // namespace led_strip
