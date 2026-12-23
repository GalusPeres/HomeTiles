#pragma once

#include <stdint.h>
#include <string.h>

// What an addressable LED strip shows, without hardware: led_strip.cpp sends
// the frames, tools/tests/io/test-led-effects.mjs runs it on the host.
namespace led_effects {

enum class Effect : uint8_t { Off, Rainbow, ColorCycle, Breathe, Chase, Sparkle, Fire, Count };

// The effect's name on the wire; Home Assistant translates it (Bridge).
inline const char* name(Effect effect) {
  static constexpr const char* kNames[] = {"off", "rainbow", "color_cycle", "breathe", "chase", "sparkle", "fire"};
  static_assert(sizeof(kNames) / sizeof(kNames[0]) == static_cast<size_t>(Effect::Count), "one name each");
  return effect < Effect::Count ? kNames[static_cast<uint8_t>(effect)] : kNames[0];
}

// False for a name this firmware does not know; `out` stays as it was.
inline bool parse(const char* text, Effect& out) {
  for (uint8_t i = 0; text && i < static_cast<uint8_t>(Effect::Count); ++i) {
    if (strcmp(text, name(static_cast<Effect>(i))) == 0) {
      out = static_cast<Effect>(i);
      return true;
    }
  }
  return false;
}

// Effects with colors of their own: choosing a color ends them.
inline bool ownColors(Effect effect) {
  return effect == Effect::Rainbow || effect == Effect::ColorCycle || effect == Effect::Fire;
}

struct Color {
  uint8_t r = 255;
  uint8_t g = 255;
  uint8_t b = 255;
};

// The light as it is set: on the tile, in Home Assistant or kept from before.
struct Light {
  bool on = false;
  uint8_t brightness = 128;  // 1 to 255
  uint8_t speed = 50;        // 1 to 100, 50 is the effect's own pace
  Effect effect = Effect::Off;
  Color color{255, 180, 107};  // Warm white
};

// The chip on the strip decides the order of the colors.
enum class Model : uint8_t { Ws2812b, Ws2811, Sk6812Rgbw, Count };
inline uint8_t bytesPerLed(Model model) { return model == Model::Sk6812Rgbw ? 4 : 3; }

inline uint8_t scale(uint8_t value, uint8_t by) {
  return static_cast<uint8_t>((static_cast<uint16_t>(value) * by + 127) / 255);
}
inline Color scale(const Color& color, uint8_t by) {
  return {scale(color.r, by), scale(color.g, by), scale(color.b, by)};
}
inline uint8_t mix(uint8_t from, uint8_t to, uint8_t part) {
  return static_cast<uint8_t>((from * (255 - part) + to * part + 127) / 255);
}
inline Color mix(const Color& from, const Color& to, uint8_t part) {
  return {mix(from.r, to.r, part), mix(from.g, to.g, part), mix(from.b, to.b, part)};
}

// Once around the color circle for 0 to 65535.
inline Color hue(uint16_t angle) {
  const uint16_t at = static_cast<uint16_t>((static_cast<uint32_t>(angle) * 1536U) >> 16);
  const uint8_t up = static_cast<uint8_t>(at), down = static_cast<uint8_t>(255 - up);
  switch (at >> 8) {
    case 0: return {255, up, 0};
    case 1: return {down, 255, 0};
    case 2: return {0, 255, up};
    case 3: return {0, down, 255};
    case 4: return {up, 0, 255};
    default: return {255, 0, down};
  }
}

// Up and down again over 0 to 65535, slow at both ends.
inline uint8_t wave(uint16_t angle) {
  const uint32_t x = (angle < 32768 ? angle : 65535 - angle) >> 7;  // 0 to 255
  return static_cast<uint8_t>((x * x * (3 * 255 - 2 * x)) / (255UL * 255UL));
}

inline uint32_t hash(uint32_t x) {
  x ^= x >> 16;
  x *= 0x7FEB352DUL;
  x ^= x >> 15;
  x *= 0x846CA68BUL;
  return x ^ (x >> 16);
}

// Smooth noise over the strip (x) and time (y), both in 1/256 steps.
inline uint8_t noise(uint32_t x, uint32_t y) {
  const uint32_t cx = x >> 8, cy = y >> 8;
  const uint8_t px = wave(static_cast<uint16_t>((x & 0xFF) << 7)), py = wave(static_cast<uint16_t>((y & 0xFF) << 7));
  const auto corner = [](uint32_t a, uint32_t b) { return static_cast<uint8_t>(hash(a * 7919U + b)); };
  return mix(mix(corner(cx, cy), corner(cx + 1, cy), px), mix(corner(cx, cy + 1), corner(cx + 1, cy + 1), px), py);
}

// One LED of the effect. `clock` is the time in milliseconds at normal speed.
inline Color pixel(Effect effect, const Color& color, uint16_t index, uint16_t count, uint32_t clock) {
  const auto turn = [clock](uint32_t period_ms) {
    return static_cast<uint16_t>(static_cast<uint64_t>(clock % period_ms) * 65536U / period_ms);
  };
  switch (effect) {
    case Effect::Rainbow:
      return hue(static_cast<uint16_t>(index * 65536UL / count - turn(8000)));
    case Effect::ColorCycle:
      return hue(turn(24000));
    case Effect::Breathe:
      return scale(color, static_cast<uint8_t>(26 + wave(turn(5000)) * 229UL / 255UL));
    case Effect::Chase: {
      // A head that runs 20 LEDs a second along the strip, its tail behind it.
      if (count < 2) return pixel(Effect::Breathe, color, index, count, clock);
      const uint32_t length = count * 256UL;
      const uint32_t head = static_cast<uint32_t>(static_cast<uint64_t>(clock) * 512U / 100U % length);
      const uint32_t behind = (head + length - index * 256UL) % length;
      if (behind > length - 256) return scale(color, static_cast<uint8_t>(behind - (length - 256)));
      uint32_t tail = (count < 12 ? 4 : count / 3) * 256UL;
      if (tail > length - 256) tail = length - 256;
      if (behind >= tail) return {0, 0, 0};
      const uint8_t level = static_cast<uint8_t>(255 - behind * 255 / tail);
      return scale(color, scale(level, level));
    }
    case Effect::Sparkle: {
      // Every LED flashes now and then, at its own time.
      constexpr uint32_t kFlashMs = 700;
      const uint32_t time = clock + hash(index) % 60000U;
      const bool flash = hash(index * 131071UL + time / kFlashMs) % 6 == 0;
      const uint8_t level = flash ? wave(static_cast<uint16_t>(time % kFlashMs * 65536U / kFlashMs)) : 0;
      return mix(scale(color, 40), {255, 255, 255}, level);
    }
    case Effect::Fire: {
      const uint8_t heat = mix(noise(index * 70UL, clock * 256U / 260), noise(index * 190UL + 9000, clock * 256U / 110), 90);
      const uint8_t red = heat < 110 ? static_cast<uint8_t>(90 + heat * 3 / 2) : 255;
      const uint8_t green = heat < 50 ? 8 : static_cast<uint8_t>(8 + (heat - 50) * 3 / 4);
      const uint8_t blue = heat < 200 ? 0 : static_cast<uint8_t>((heat - 200) / 2);
      return {red, green, blue};
    }
    case Effect::Off:
    case Effect::Count:
      break;
  }
  return color;
}

// How much faster than normal the effect runs, in 1/256: from a fifth of its
// pace at 1 to five times at 100.
inline uint32_t pace(uint8_t speed) {
  const int32_t s = speed < 1 ? 1 : speed > 100 ? 100 : speed;
  return static_cast<uint32_t>(s <= 50 ? 51 + (s - 1) * 205 / 49 : 256 + (s - 50) * 1024 / 50);
}

// The eye sees half the current as much more than half the light.
inline uint8_t gamma(uint8_t value) {
  const uint8_t out = static_cast<uint8_t>((static_cast<uint16_t>(value) * value + 127) / 255);
  return out ? out : (value >= 3 ? 1 : 0);
}

// The bytes one LED gets. The white LED of an RGBW strip takes over the part
// all three colors share.
inline void put(Model model, const Color& color, uint8_t brightness, uint8_t* out) {
  Color c{gamma(scale(color.r, brightness)), gamma(scale(color.g, brightness)), gamma(scale(color.b, brightness))};
  if (model == Model::Sk6812Rgbw) {
    const uint8_t rg = c.r < c.g ? c.r : c.g;
    const uint8_t white = rg < c.b ? rg : c.b;
    out[0] = static_cast<uint8_t>(c.g - white);
    out[1] = static_cast<uint8_t>(c.r - white);
    out[2] = static_cast<uint8_t>(c.b - white);
    out[3] = white;
    return;
  }
  out[0] = model == Model::Ws2811 ? c.r : c.g;
  out[1] = model == Model::Ws2811 ? c.g : c.r;
  out[2] = c.b;
}

// Darkens a frame that needs more current than the supply gives. An LED takes
// 20 mA for each color at full and 1 mA for its chip.
inline void limitCurrent(uint8_t* frame, uint32_t bytes, uint16_t count, uint16_t supply_ma) {
  uint32_t sum = 0;
  for (uint32_t i = 0; i < bytes; ++i) sum += frame[i];
  const uint32_t wanted = sum * 20 / 255;
  const uint32_t left = supply_ma > count ? supply_ma - count : 1;
  if (wanted <= left) return;
  const uint32_t part = left * 256 / wanted;
  for (uint32_t i = 0; i < bytes; ++i) frame[i] = static_cast<uint8_t>(frame[i] * part / 256);
}

}  // namespace led_effects
