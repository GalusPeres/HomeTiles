// The Waveshare S3 7-inch and the JC1060F570C (ESP32-S31) mounted upside down:
// every area took a way through a buffer in PSRAM, pixel by pixel, before it
// was copied into the framebuffer there. Both now turn it in place, two pixels
// at a time (turned_copy.h). Their own functions draw here: every area lies
// where the panel needs it, turned or not, and its rows leave the CPU cache.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = (file) => readRepoFile(file).replace(/\r\n?/g, '\n');
const s31 = read('src/devices/guition_jc1060f570c/device_guition_jc1060f570c.cpp');
const ws7 = read('src/devices/waveshare_s3_touch_lcd_7/device_waveshare_s3_touch_lcd_7.cpp');
const take = (text, start, end) => {
  const at = text.indexOf(start);
  assert.ok(at >= 0, start);
  return text.slice(at, text.indexOf(end, at) + end.length);
};
assert.doesNotMatch(s31, /rotate_buffer/, 'no buffer in between');

const out = compileAndRun({
  label: 'turned RGB boards',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "src/devices/common/turned_copy.h"
constexpr int kW = 96, kH = 40;
uint16_t cpu[kW * kH], memory[kW * kH];
void write_back(int first_row, int rows) { std::memcpy(memory + first_row * kW, cpu + first_row * kW, static_cast<size_t>(rows) * kW * 2); }

namespace s31 {
constexpr uint16_t kPanelWidth = kW, kPanelHeight = kH;
bool g_display_ready = true;
void* g_panel = cpu;
uint16_t* g_framebuffer = cpu;
uint8_t g_rotation = 0;
// The driver of ESP-IDF: copies an area in, or writes back the rows of its own framebuffer.
void esp_lcd_panel_draw_bitmap(void*, int x0, int y0, int x1, int y1, const uint16_t* data) {
  if (data != cpu) for (int y = y0; y < y1; ++y) std::memcpy(cpu + y * kW + x0, data + (y - y0) * (x1 - x0), static_cast<size_t>(x1 - x0) * 2);
  write_back(y0, y1 - y0);
}
${take(s31, 'void DeviceGuitionJC1060F570C::displayPushPixels(', '\n}\n').replace('DeviceGuitionJC1060F570C::', '')}
}

namespace ws7 {
constexpr int EXAMPLE_LCD_WIDTH = kW, EXAMPLE_LCD_HEIGHT = kH;
void Cache_WriteBack_Addr(uint16_t* at, size_t bytes) { write_back(static_cast<int>((at - cpu) / kW), static_cast<int>(bytes / 2 / kW)); }
struct Display {
  uint16_t* _framebuffer = cpu; int _fb_width = kW, _fb_height = kH;
${take(ws7, '      void writeRect(int32_t x0', '\n      }\n').replace('reinterpret_cast<uint32_t>(', '(')}
${take(ws7, '      void writeTurned(int32_t x0', '\n      }\n').replace('reinterpret_cast<uint32_t>(', '(')}
} display, *g_gfx = &display;
bool g_display_ready = true, g_upright = false;
uint8_t g_rotation = 0;
void pushRotatedPortrait(int32_t, int32_t, int32_t, int32_t, const uint16_t*, uint8_t) {}
${take(ws7, '    static uint8_t effectiveRotation()', '\n    }\n')}
${take(ws7, '    static void pushRotatedLandscape180(', '\n    }\n')}
${take(ws7, '    void displayPushPixels(', '\n    }\n')}
}

template <typename Push> int check(const char* name, Push push, uint8_t& rotation) {
  for (uint8_t quarter : {0, 2}) {
    rotation = quarter;
    std::memset(cpu, 0, sizeof(cpu)); std::memset(memory, 0, sizeof(memory));
    std::vector<uint16_t> screen(kW * kH, 0);
    uint16_t value = 1;
    for (int i = 0; i < 4000; ++i) {
      const int w = 1 + std::rand() % (i % 4 ? 20 : kW), h = 1 + std::rand() % 9, x = std::rand() % (kW - w + 1), y = std::rand() % (kH - h + 1);
      std::vector<uint16_t> area(static_cast<size_t>(w) * h + 1);
      uint16_t* const from = area.data() + i % 2;
      for (int p = 0; p < w * h; ++p) from[p] = value++;
      for (int row = 0; row < h; ++row) std::memcpy(&screen[(y + row) * kW + x], from + row * w, static_cast<size_t>(w) * 2);
      push(x, y, w, h, from);
      if (i % 16 == 0) push(kW - 1, y, 2, 1, from);  // beyond the screen: nothing
    }
    for (int i = 0; i < kW * kH; ++i) if (memory[quarter ? kW * kH - 1 - i : i] != screen[i]) {
      std::printf("%s: wrong pixel %d, rotation %d\n", name, i, quarter);
      return 1;
    }
  }
  return 0;
}
int main() {
  if (check("JC1060F570C", s31::displayPushPixels, s31::g_rotation)) return 1;
  if (check("Waveshare S3 7-inch", ws7::displayPushPixels, ws7::g_rotation)) return 1;
  std::puts("ok");
}
`,
});
if (out !== null) assert.equal(out.trim(), 'ok');

console.log('Both RGB boards show the same picture upside down, without a buffer in between.');
