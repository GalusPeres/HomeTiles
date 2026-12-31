// The camera's popup on the ESP32-S3: LVGL wrote every picture in strips into
// the framebuffer the panel was reading, over two of its passes, so nearly
// every picture on the glass was mixed with the one before (user 2026-12-31:
// "Tiering"). rgb_full_frames::show() writes it in one go close behind the
// read-out. A panel that reads row by row runs here against that very function:
// for every moment it may start in, both ways up, with and without bounce
// buffers, no pass of the panel may show two pictures, and the wait stays short.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n?/g, '\n');
const out = compileAndRun({
  label: 'S3 camera window',
  files: {
    'Arduino.h': `#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
uint32_t micros(); uint32_t millis(); void delay(uint32_t); void delayMicroseconds(uint32_t); void vTaskDelay(uint32_t);
inline uint32_t pdMS_TO_TICKS(uint32_t ms) { return ms; }
struct Log { template <class... T> void printf(const char*, T...) {} void println(const char*) {} };
inline Log Serial;
`,
    'esp_attr.h': '#pragma once\n#define IRAM_ATTR\n',
    'esp_timer.h': '#pragma once\n#include <cstdint>\nint64_t esp_timer_get_time();\n',
    'rom/cache.h': '#pragma once\n#include <cstdint>\nextern "C" int Cache_WriteBack_Addr(uint32_t, uint32_t);\n',
    'esp_lcd_panel_ops.h': `#pragma once
using esp_lcd_panel_handle_t = void*; constexpr int ESP_OK = 0;
int esp_lcd_panel_draw_bitmap(esp_lcd_panel_handle_t, int, int, int, int, const void*);
`,
  },
  harness: String.raw`
#define HOMETILES_CI_TARGET 1
#define DEVICE_GUITION_ESP32_4848S040 1
#include "Arduino.h"
#include <algorithm>
#include <vector>
#include "src/devices/common/rgb_readout.h"
// The host's addresses have 64 bits: the function gets the place by itself.
uint32_t place_of(const void* p);
#include "rgb_full_frames.under_test.h"
struct Glass {
  int w = 48, h = 0, all = 0, blank = 0, chunk = 1;
  uint32_t period = 0;
  std::vector<uint16_t> cpu, psram, shown;
  uint64_t begun = 0;
  int line = 0;
} g;
uint64_t g_now = 0;
double g_row_us = 0;
int g_win_top = 0, g_win_rows = 0, g_win_left = 0, g_win_w = 0;
long g_passes = 0, g_mixed = 0;
bool g_early = false;
void look() {
  int id = -1;
  for (int y = g_win_top; y < g_win_top + g_win_rows; ++y) for (int x = g_win_left; x < g_win_left + g_win_w; ++x) {
    const int v = g.shown[y * g.w + x] >> 10;
    if (id < 0) id = v;
    if (v != id) { ++g_mixed; ++g_passes; return; }
  }
  ++g_passes;
}
void advance(uint64_t us) {
  const uint64_t until = g_now + us;
  for (;;) {
    const uint64_t at = g.begun + static_cast<uint64_t>(g.line + 1) * g.period / g.all;
    if (at > until) break;
    const int row = g.line - g.blank;
    if (row >= 0 && row < g.h && row % g.chunk == 0) {
      const int n = std::min(g.chunk, g.h - row);
      std::copy_n(g.psram.begin() + row * g.w, n * g.w, g.shown.begin() + row * g.w);
    }
    if (++g.line < g.all) continue;
    g.line = 0;
    g_now = at;
    g.begun += g.period;
    look();
    rgb_readout::noteFrameEnd(static_cast<uint32_t>(g_now));
  }
  g_now = until;
}
uint32_t micros() { return static_cast<uint32_t>(g_now); }
uint32_t millis() { return static_cast<uint32_t>(g_now / 1000); }
int64_t esp_timer_get_time() { return static_cast<int64_t>(g_now); }
void delay(uint32_t ms) { advance(ms * 1000ull); }
void delayMicroseconds(uint32_t us) { advance(us); }
void vTaskDelay(uint32_t ticks) { advance(ticks * 1000ull); }
int esp_lcd_panel_draw_bitmap(esp_lcd_panel_handle_t, int, int, int, int, const void*) { return ESP_OK; }
uint32_t place_of(const void* p) { return static_cast<uint32_t>(static_cast<const uint8_t*>(p) - reinterpret_cast<const uint8_t*>(g.cpu.data())); }
extern "C" int Cache_WriteBack_Addr(uint32_t at, uint32_t bytes) {
  // What the CPU wrote reaches the PSRAM at the soonest at once, at the latest
  // when this returns.
  const auto settle = [&] { std::copy_n(g.cpu.begin() + at / 2, bytes / 2, g.psram.begin() + at / 2); };
  const uint64_t us = static_cast<uint64_t>(g_row_us * (bytes / 2 / g.w));
  if (g_early) settle();
  advance(us);
  settle();
  return 0;
}
bool g_still = true;
uint8_t g_quarters = 0;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main() {
  struct Board { int h, all, blank, chunk; uint32_t period; int top, rows; double row_us; };
  const Board boards[] = {
      {480, 502, 22, 1, 23655, 104, 252, 55},   // Guition: the picture in its popup
      {480, 502, 22, 1, 23655, 104, 252, 40},   // the CPU faster than the panel
      {480, 502, 22, 1, 23655, 96, 300, 70},    // a tall picture, a busy PSRAM
      {480, 502, 22, 1, 23655, 0, 480, 48},     // as high as the panel
      {480, 508, 48, 20, 28400, 100, 280, 72},  // Waveshare 7-inch, bounce buffers
      {600, 650, 70, 20, 41000, 130, 360, 90},  // 5B, 7B
  };
  long shows = 0;
  std::vector<uint32_t> waits;
  for (const Board& b : boards) for (uint8_t quarters : {0, 2}) for (int early = 0; early < 2; ++early) {
    g.h = b.h; g.all = b.all; g.blank = b.blank; g.chunk = b.chunk; g.period = b.period;
    g.cpu.assign(g.w * g.h, 0); g.psram = g.shown = g.cpu;
    g.begun = g_now; g.line = 0;
    g_quarters = quarters; g_row_us = b.row_us; g_early = early;
    rgb_readout::setPanel({static_cast<uint32_t>(b.all), static_cast<uint32_t>(b.blank), static_cast<uint32_t>(b.chunk)}, b.period);
    rgb_full_frames::Panel panel;
    panel.handle = &g; panel.framebuffers[0] = g.cpu.data(); panel.framebuffers[1] = nullptr;
    panel.width = g.w; panel.height = g.h;
    panel.take = [] { return true; };
    panel.shown = [] { return static_cast<uint8_t>(0); };
    panel.shows = [](uint8_t) {};
    panel.still = [] { return g_still; };
    panel.quarters = [] { return g_quarters; };
    rgb_full_frames::offer(panel);
    advance(2 * b.period);
    if (!quarters && !early) waits.push_back(0);
    uint32_t& longest = waits.back();
    const int w = 40, x = 3, stride = 44;
    g_win_w = w; g_win_rows = b.rows;
    g_win_left = quarters ? g.w - x - w : x;
    g_win_top = quarters ? b.h - b.top - b.rows : b.top;
    g_mixed = 0;
    // Its own pace is only known after the first ones.
    for (int n = 0; n < 160; ++n) {
      if (n == 12) g_mixed = 0;
      std::vector<uint16_t> picture(stride * b.rows);
      const uint16_t id = static_cast<uint16_t>(1 + n % 60);
      for (int row = 0; row < b.rows; ++row) for (int i = 0; i < stride; ++i)
        picture[row * stride + i] = static_cast<uint16_t>(id << 10 | (row * 7 + i) % 1024);
      rgb_full_frames::Window window;
      window.x = x; window.y = b.top; window.w = w; window.h = b.rows; window.stride = stride; window.pixels = picture.data();
      const uint64_t asked = g_now;
      CHECK(rgb_full_frames::show(window));
      CHECK(window.waited_us + window.copied_us == g_now - asked);
      if (n >= 12) longest = std::max(longest, window.waited_us);
      ++shows;
      for (int row = 0; row < b.rows; ++row) for (int i = 0; i < w; ++i) {
        const int at = quarters ? (b.h - 1 - b.top - row) * g.w + g.w - 1 - x - i : (b.top + row) * g.w + x + i;
        CHECK(g.cpu[at] == picture[row * stride + i]);
      }
      for (int y = 0; y < b.h; ++y) for (int i = 0; i < g.w; ++i)
        CHECK((y >= g_win_top && y < g_win_top + b.rows && i >= g_win_left && i < g_win_left + w) || g.cpu[y * g.w + i] == 0);
      // The next one comes whenever the decoder is through.
      advance(b.period + 137 * (n % 173) + 11 * n);
    }
    if (g_mixed) { std::printf("%ld passes mixed: %d rows at %.0f us, chunk %d, turned %d, early %d\n", g_mixed, b.rows, b.row_us, b.chunk, quarters, early); return 2; }
  }
  rgb_full_frames::Window window;
  std::vector<uint16_t> picture(48 * 10);
  window.w = 40; window.h = 10; window.stride = 48; window.pixels = picture.data();
  CHECK(rgb_full_frames::show(window));
  g_still = false; CHECK(!rgb_full_frames::show(window)); g_still = true;
  g_quarters = 1; CHECK(!rgb_full_frames::show(window)); g_quarters = 0;
  window.y = g.h - 9; CHECK(!rgb_full_frames::show(window)); window.y = 0;
  CHECK(rgb_full_frames::begin(true)); CHECK(!rgb_full_frames::show(window)); rgb_full_frames::end();
  std::printf("%ld %ld", shows, g_passes);
  for (const uint32_t wait : waits) std::printf(" %u", wait);
  std::puts("");
}
`.replace('#include "rgb_full_frames.under_test.h"', () =>
    read('src/devices/common/rgb_full_frames.cpp').replaceAll('reinterpret_cast<uint32_t>(', 'place_of(')),
});
if (out === null) process.exit(0);
const [shows, passes, ...waits] = out.trim().split(' ').map(Number);
assert.ok(shows > 3000 && passes > 3000, out);
// The Guition's popup: at most 5 ms, LVGL's strips took the loop 45. Pictures
// nearly as high as the panel have to meet its beginning.
assert.ok(waits[0] < 5000 && waits[1] < 7000 && Math.max(...waits) < 24000, `longest waits in us: ${waits}`);

// Who gives it, and who draws himself.
for (const file of ['common/rgb_sliding_display.h', ...['7', '5b', '7b'].map(b => `waveshare_s3_touch_lcd_${b}/device_waveshare_s3_touch_lcd_${b}.cpp`)]) {
  assert.match(read(`src/devices/${file}`), /full\.still = \[\] \{\s*return !display->sliding_ && !display->atomic_pending_ && !display->storage_transition_/, file);
}
const stream = read('src/video/camera_stream.cpp');
const past = stream.slice(stream.indexOf('static bool show_past_lvgl('), stream.indexOf('void camera_stream_process_ui('));
assert.match(past, /upper_layers::cover\(image\)[\s\S]*return false;[\s\S]*rgb_full_frames::show\(window\)/, 'a card over the popup is not painted over');
assert.match(stream, /past_lvgl = show_past_lvgl\(image, g_images\[ready\]\);[\s\S]{0,200}set_image_source_without_redraw\(image, &g_images\[ready\]\);\s*\} else \{\s*lv_image_set_src\(image, &g_images\[ready\]\);\s*lv_obj_invalidate\(image\);/);
console.log(`S3 camera window: ${shows} pictures, ${passes} passes of the panel, none mixed; the longest wait ${waits[0]} us in the Guition's popup`);
