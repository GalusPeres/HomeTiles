// Two pages on an RGB panel whose rows the CPU copies through bounce buffers
// (Waveshare S3 7-inch, Panda Touch; user 2026-12-24: the page follows the
// finger on every board). The real engine runs against ESP-IDF 6.1's way to
// fill the buffers: from the first picture to the last every one is the old
// page and the new one at one place, wherever in a picture the slide begins or
// ends, and the driver gets its framebuffers back without a wrong picture.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const out = compileAndRun({
  label: 'RGB bounce slide',
  files: {
    'sdkconfig.h': '#pragma once\n#define CONFIG_IDF_TARGET_ESP32S3 1\n',
    'src/devices/device_select.h': '#pragma once\n#define DEVICE_ESP32_S3_RGB_480\n',
    'Arduino.h': `#pragma once
#include <cstdarg>
#include <cstdint>
#include <cstdio>
struct FakeSerial { template <typename... Args> void printf(const char*, Args...) {} void println(const char*) {} };
inline FakeSerial Serial;
uint32_t millis(); void delay(uint32_t);
`,
    'esp_attr.h': '#pragma once\n#define DRAM_ATTR\n#define IRAM_ATTR\n',
    'esp_lcd_panel_ops.h': '#pragma once\nusing esp_lcd_panel_handle_t = void*;\n',
    'esp_memory_utils.h': '#pragma once\ninline bool esp_ptr_internal(const void* p) { return (reinterpret_cast<uintptr_t>(p) >> 20) == 0x3FC; }\n',
    'esp_heap_caps.h': `#pragma once
#include <cstddef>
#include <cstdlib>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
inline size_t g_heap_free = 4 * 1024 * 1024;
inline int g_blocks = 0;
inline void* heap_caps_aligned_alloc(size_t, size_t bytes, int) { ++g_blocks; return malloc(bytes); }
inline void heap_caps_free(void* at) { if (at) { --g_blocks; free(at); } }
inline size_t heap_caps_get_free_size(int) { return g_heap_free; }
`,
    'esp_timer.h': '#pragma once\n#include <cstdint>\nint64_t esp_timer_get_time();\n',
    'freertos/FreeRTOS.h': `#pragma once
#include <cstdint>
using BaseType_t = int; using UBaseType_t = unsigned;
#define pdFALSE 0
#define pdTRUE 1
#define portMAX_DELAY 0xFFFFFFFFU
struct portMUX_TYPE {};
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(lock) (void)(lock)
#define portEXIT_CRITICAL(lock) (void)(lock)
`,
    'freertos/task.h': `#pragma once
using TaskHandle_t = void*;
void xTaskCreatePinnedToCore(void (*)(void*), const char*, uint32_t, void*, unsigned, TaskHandle_t*, int);
void vTaskNotifyGiveFromISR(TaskHandle_t, BaseType_t*);
uint32_t ulTaskNotifyTake(int, uint32_t);
`,
  },
  sources: ['src/devices/common/rgb_bounce_slide.cpp', 'src/devices/common/rgb_bounce_list.cpp'],
  harness: String.raw`
#include <cstdlib>
#include <cstring>
#include <vector>
#include "Arduino.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "src/devices/common/p4_dsi_slide_rows.h"
#include "src/devices/common/rgb_bounce_driver.h"
#include "src/devices/common/rgb_bounce_list.h"
#include "src/devices/common/rgb_bounce_slide.h"
#include "esp_heap_caps.h"
constexpr int W = 80, H = 48, kRows = 4, kFills = H / kRows;
constexpr uint32_t kFillUs = 1200;
uint32_t g_us = 1000000;
std::vector<uint16_t> pages[2], glass(W * H);
// ESP-IDF's esp_rgb_panel_t as 32 bit words, some of it in front.
uint32_t panel[64];
constexpr int kCount = 21, kBuffers = 30;
int g_position = 0; uint8_t g_bounce_index = 0;
long g_pictures = 0; bool g_whole = false;
bool notified = false;
struct Asleep {};
void (*g_task)(void*) = nullptr;
int64_t esp_timer_get_time() { return g_us; }
uint32_t millis() { return g_us / 1000; }
void xTaskCreatePinnedToCore(void (*task)(void*), const char*, uint32_t, void*, unsigned, TaskHandle_t* handle, int) { g_task = task; *handle = &g_task; }
void vTaskNotifyGiveFromISR(TaskHandle_t, BaseType_t* woken) { notified = true; *woken = 1; }
uint32_t ulTaskNotifyTake(int, uint32_t) { if (!notified) throw Asleep{}; notified = false; return 1; }
int g_task_late = 0;
void run_task() { if (g_task && notified) { try { g_task(nullptr); } catch (Asleep&) {} } }
void setup_panel() {
  std::memset(panel, 0, sizeof(panel));
  panel[3] = 0x42001234; panel[14] = 1; panel[15] = 0x60041000;
  panel[kCount - 1] = 16; panel[kCount] = 2; panel[kCount + 1] = panel[kCount + 2] = 0x20363152; panel[kCount + 3] = 16; panel[kCount + 4] = 64;
  panel[kBuffers] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pages[0].data()));
  panel[kBuffers + 1] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pages[1].data()));
  panel[kBuffers + 3] = 0x3FC90000; panel[kBuffers + 4] = 0x3FC98000;
  panel[kBuffers + 5] = W * H * 2; panel[kBuffers + 6] = W * kRows * 2;
}
uint8_t* shown_index() { return reinterpret_cast<uint8_t*>(&panel[kBuffers + 7]); }
// lcd_rgb_panel_fill_bounce_buffer().
void driver_fill() {
  uint16_t* out = glass.data() + g_position;
  if (panel[kCount] == 0) rgb_bounce_slide::fill(out, g_position, W * kRows * 2);
  else std::memcpy(out, pages[g_bounce_index].data() + g_position, W * kRows * 2);
  g_us += kFillUs;
  g_position += W * kRows;
  g_whole = false;
  if (g_position >= W * H) {
    g_position = 0;
    g_bounce_index = shown_index()[0];
    rgb_bounce_slide::frame_done();
    g_whole = true;
    ++g_pictures;
  }
}
bool check_picture();
bool g_right = true;
// One picture's part, then what waits for it. The task is late now and then.
void step() {
  driver_fill();
  if (g_whole && !check_picture()) g_right = false;
  if (g_task_late > 0) --g_task_late; else run_task();
}
void delay(uint32_t) { step(); }
struct Slide { PageWay way; bool lies, flipped; int head; } g_slide;
int g_old = 0;          // the page that was shown
int g_least = 0, g_most = 0, g_last = -1;
bool g_only_new = false, g_only_old = false;
p4_dsi_slide::Panel g_panel;
// The picture is the two pages at one place, never further back than allowed.
bool g_lists = false;
bool check_list();
bool check_picture() {
  if (g_lists) return check_list();
  const int length = p4_dsi_slide::way_length(g_panel, g_slide.way);
  if (g_only_new || g_only_old) {
    const auto& page = pages[g_only_new ? 1 - g_old : g_old];
    if (glass == page) return true;
    std::puts("not the page that stays");
    return false;
  }
  static std::vector<uint16_t> want(W * H);
  for (int tries = 0; tries <= length; ++tries) {
    const int place = (std::max(g_last, 0) + tries) % (length + 1);
    for (int head = 0; head < 2; ++head) {
      static p4_dsi_slide::RowFrame frame;
      const auto* from = pages[g_old].data(); const auto* to = pages[1 - g_old].data();
      p4_dsi_slide::compose_rows(frame, g_panel, g_slide.way, place, from, to, head ? to : from, p4_dsi_slide::Moving());
      uint32_t band = 0; auto* at = reinterpret_cast<uint8_t*>(want.data());
      for (int row = 0; row < H; ++row) {
        while (row >= frame.bands[band].end) ++band;
        for (uint32_t i = 0; i < frame.bands[band].count; ++i) {
          const auto& piece = frame.bands[band].pieces[i];
          std::memcpy(at, reinterpret_cast<const void*>(piece.base + static_cast<uintptr_t>(row) * W * 2), piece.bytes); at += piece.bytes;
        }
      }
      if (want == glass) { g_last = place; g_least = std::min(g_least, place); g_most = std::max(g_most, place); return true; }
    }
  }
  std::printf("no place fits a picture, way %d lies %d flipped %d\n", int(g_slide.way), g_slide.lies, g_slide.flipped);
  return false;
}
// A list that is scrolled: row n of it has its own pixels, and every picture is
// the screen with the list in its window from one row on, the last one shown or
// the one before it.
int g_top = 0, g_prev = 0;
long g_list_pictures = 0;
display_slide::ListWindow g_window;
uint16_t list_pixel(int row, int x) { return static_cast<uint16_t>(0x8000 | ((row * 211 + x) & 0x7FFF)); }
size_t place_of(int x, int y) {
  const int screen_w = g_slide.lies ? W : H, screen_h = g_slide.lies ? H : W;
  if (g_slide.flipped) { x = screen_w - 1 - x; y = screen_h - 1 - y; }
  return g_slide.lies ? size_t(y) * W + x : size_t(x) * W + (W - 1 - y);
}
bool g_list_shown = false;
bool check_list() {
  static std::vector<uint16_t> want;
  for (int top : {g_top, g_prev}) {
    want = pages[g_old];
    if (g_list_shown) for (int y = 0; y < g_window.h; ++y) for (int x = 0; x < g_window.w; ++x) want[place_of(g_window.x + x, g_window.y + y)] = list_pixel(top + y, x);
    if (want == glass) { ++g_list_pictures; return true; }
    if (glass == pages[g_old] && g_prev == 0 && g_top == 0) return true;  // before the first one is taken
  }
  std::printf("a wrong picture of the list, lies %d flipped %d top %d before %d\n", g_slide.lies, g_slide.flipped, g_top, g_prev);
  return false;
}
void write_rows(int row, int rows) {
  static std::vector<uint16_t> band;
  band.resize(size_t(rows) * g_window.w);
  for (int r = 0; r < rows; ++r) for (int x = 0; x < g_window.w; ++x) band[size_t(r) * g_window.w + x] = list_pixel(row + r, x);
  if (!display_slide::list()->write(0, row, g_window.w, rows, band.data())) { std::puts("write"); g_right = false; }
}
bool no_begin(PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge) {
  rgb_bounce_slide::Start start;
  start.from = shown_index()[0]; start.way = way; start.lies = g_slide.lies; start.flipped = g_slide.flipped; start.head = head; start.strip = strip;
  start.background = background; start.edge = edge;
  return rgb_bounce_slide::begin(start);
}
int lists() {
  g_lists = true;
  display_slide::use(rgb_bounce_slide::engine([](PageWay) { return rgb_bounce_slide::ready(); }, no_begin,
                                              [](bool) { rgb_bounce_slide::end(static_cast<uint8_t>(g_old)); }, rgb_bounce_slide::active));
  if (!display_slide::lists()) { std::puts("no lists"); return 1; }
  long runs = 0;
  for (int round = 0; round < 12; ++round) for (int turns = 0; turns < 4; ++turns) {
    g_slide = {PageWay::FromBelow, (turns & 1) == 0, (turns & 2) != 0, 0};
    g_old = shown_index()[0];
    const int screen_w = g_slide.lies ? W : H, screen_h = g_slide.lies ? H : W;
    for (int i = 0; i < W * H; ++i) pages[g_old][i] = static_cast<uint16_t>(i & 0x7FFF);
    g_top = g_prev = 0; g_list_shown = false;
    for (int i = std::rand() % kFills; i > 0 || !g_whole; --i) driver_fill();
    display_slide::ListWindow window;
    window.x = 4 * (std::rand() % 3); window.y = 4 * (std::rand() % 3);
    window.w = screen_w - window.x - 4 * (std::rand() % 3); window.h = screen_h - window.y - 4 * (std::rand() % 3);
    // Along the panel's rows its memory holds no more of the list than they are wide.
    if (!g_slide.lies) window.h = std::min(window.h, 40);
    window.alone = std::rand() % 2;
    if (!display_slide::begin_list(window) || !display_slide::list() || !display_slide::active()) { std::puts("begin list"); return 1; }
    const display_slide::ListRing& ring = *display_slide::list();
    g_window = ring.window;
    if (window.alone && g_slide.lies && (g_window.x || g_window.w != screen_w)) { std::puts("not from side to side"); return 1; }
    // The screen as it was until the list is there.
    for (int i = 0; i < 3 * kFills; ++i) step();
    write_rows(0, g_window.h);
    do step(); while (g_position);
    g_list_shown = true;
    ring.show(0);
    do step(); while (g_position);
    for (int frame = 0; frame < 60; ++frame) {
      const int spare = ring.rows - g_window.h - 4;
      int way = std::rand() % (2 * std::min(spare / 2, 40) + 1) - std::min(spare / 2, 40);
      if (frame % 7 == 3) way = 0;
      // As list_glide.cpp does: not while the one before is still being read.
      for (int i = 0; i < 6 * kFills && !ring.taken(); ++i) step();
      if (!ring.taken()) { std::puts("never taken"); return 1; }
      if (way > 0) write_rows(g_top + g_window.h, way);
      if (way < 0) write_rows(g_top + way, -way);
      g_prev = g_top;
      g_top += way;
      ring.show(g_top);
      if (frame % 9 == 4) g_task_late = std::rand() % kFills;
      for (int i = kFills + std::rand() % kFills; i > 0; --i) step();
      // Two pictures later the one before is nowhere any more.
      if (frame % 5 == 0) { for (int i = 0; i < 3 * kFills; ++i) step(); g_prev = g_top; for (int i = 0; i < 2 * kFills; ++i) step(); }
      if (!g_right) return 1;
    }
    // LVGL draws the list into the screen, then the driver has it back.
    for (int i = 0; i < 3 * kFills; ++i) step();
    for (int y = 0; y < g_window.h; ++y) for (int x = 0; x < g_window.w; ++x) pages[g_old][place_of(g_window.x + x, g_window.y + y)] = list_pixel(g_top + y, x);
    display_slide::end_list();
    if (display_slide::active() || panel[kCount] != 2 || !rgb_bounce_slide::ready()) { std::puts("the driver did not get them back after a list"); return 1; }
    g_list_shown = false;
    for (int i = 0; i < 2 * kFills + 5; ++i) step();
    if (!g_right) return 1;
    uint32_t pictures, longest, late;
    display_slide::report(pictures, longest, late);
    if (late) { std::puts("a list that stands still is not late"); return 1; }
    ++runs;
  }
  // Its memory goes some time later, and without any the list is drawn as before.
  if (g_blocks != 1) { std::puts("one memory"); return 1; }
  display_slide::service();
  if (g_blocks != 1) { std::puts("given back at once"); return 1; }
  g_us += 3500000;
  display_slide::service();
  if (g_blocks != 0) { std::puts("kept"); return 1; }
  g_heap_free = 1024 * 1024;
  display_slide::ListWindow window; window.w = window.h = 40;
  if (display_slide::begin_list(window) || display_slide::active() || display_slide::list()) { std::puts("a list without memory"); return 1; }
  std::printf("%ld %ld\n", runs, g_list_pictures);
  return 0;
}
int main() {
  pages[0].resize(W * H); pages[1].resize(W * H);
  setup_panel();
  // The driver is left alone when anything is not where it belongs.
  rgb_bounce_driver::Known known;
  known.framebuffers[0] = reinterpret_cast<uintptr_t>(pages[0].data()); known.framebuffers[1] = reinterpret_cast<uintptr_t>(pages[1].data());
  known.frame_bytes = W * H * 2; known.bounce_bytes = W * kRows * 2; known.burst_bytes = 64;
  const auto internal = [](uint32_t word) { return word >> 20 == 0x3FC; };
  rgb_bounce_driver::Place place;
  if (!rgb_bounce_driver::find(panel, known, internal, place) || place.count != &panel[kCount] || place.shown != shown_index()) { std::puts("not found"); return 1; }
  for (int word : {kCount - 1, kCount, kCount + 1, kCount + 3, kCount + 4, kBuffers, kBuffers + 1, kBuffers + 2, kBuffers + 3, kBuffers + 4, kBuffers + 5, kBuffers + 6}) {
    const uint32_t kept = panel[word]; panel[word] = kept ^ 0x30000001;
    if (rgb_bounce_driver::find(panel, known, internal, place)) { std::printf("word %d not noticed\n", word); return 1; }
    panel[word] = kept;
  }
  shown_index()[1] = 7;
  if (rgb_bounce_driver::find(panel, known, internal, place)) { std::puts("index"); return 1; }
  shown_index()[1] = 0;

  rgb_bounce_slide::Config config;
  config.panel = panel; config.framebuffers[0] = pages[0].data(); config.framebuffers[1] = pages[1].data();
  config.width = W; config.height = H; config.bounce_bytes = W * kRows * 2; config.burst_bytes = 64;
  if (!rgb_bounce_slide::init(config)) { std::puts("init"); return 1; }
  long slides = 0, moving = 0;
  for (int round = 0; round < 6; ++round) for (int turns = 0; turns < 4; ++turns) for (int head : {0, 8}) for (PageWay way : {PageWay::FromRight, PageWay::FromLeft, PageWay::FromBelow, PageWay::FromAbove, PageWay::OffRight, PageWay::OffLeft}) for (bool forward : {false, true}) {
    g_slide = {way, (turns & 1) == 0, (turns & 2) != 0, head};
    g_old = shown_index()[0];
    g_panel = p4_dsi_slide::Panel(); g_panel.width = W; g_panel.rows = H; g_panel.lies = g_slide.lies; g_panel.flipped = g_slide.flipped; g_panel.head = head; g_panel.step = 2;
    for (int i = 0; i < W * H; ++i) { pages[g_old][i] = static_cast<uint16_t>(i); pages[1 - g_old][i] = static_cast<uint16_t>(0x8000 | i); }
    g_least = 1000; g_most = -1; g_last = 0; g_only_new = false; g_only_old = false;
    // The pages are new: the picture under way still has the ones before.
    do driver_fill(); while (!g_whole);
    // It begins anywhere in a picture.
    for (int i = std::rand() % (2 * kFills); i > 0; --i) { g_only_old = true; step(); }
    g_only_old = false;
    rgb_bounce_slide::Start start;
    start.from = static_cast<uint8_t>(g_old); start.way = way; start.lies = g_slide.lies; start.flipped = g_slide.flipped; start.head = head; start.strip = 16;
    start.background = 0x8000; start.edge = 0x1234;
    if (!rgb_bounce_slide::begin(start) || rgb_bounce_slide::ready()) { std::puts("begin"); return 1; }
    // The picture under way may have the line at the rim or not yet.
    if (g_position) {
      do driver_fill(); while (!g_whole);
      run_task();
    }
    for (int i = 0; i < 6 * kFills; ++i) {
      if (i % 5 == 0) rgb_bounce_slide::follow(i * 40 / (6 * kFills), g_us, false);
      if (i == 3 * kFills) rgb_bounce_slide::open();
      if (i % 50 == 7) g_task_late = std::rand() % 3 * kFills;
      step();
    }
    if (g_most > 40 + 8 || g_most < 8) { std::printf("moved to %d\n", g_most); return 1; }
    rgb_bounce_slide::settle(forward, forward ? 900 : -900);
    int waited = 0;
    for (; !rgb_bounce_slide::settled() && waited < 200 * kFills; ++waited) step();
    if (!rgb_bounce_slide::settled()) { std::puts("never there"); return 1; }
    moving += waited;
    for (int i = std::rand() % kFills; i > 0; --i) step();
    // From the picture the end waits for on nothing but the page that stays.
    rgb_bounce_slide::end(static_cast<uint8_t>(forward ? 1 - g_old : g_old));
    if (!g_right) return 1;
    if (panel[kCount] != 2 || !rgb_bounce_slide::ready() || shown_index()[0] != (forward ? 1 - g_old : g_old)) { std::puts("the driver did not get them back"); return 1; }
    g_only_new = forward; g_only_old = !forward;
    for (int i = 0; i < 2 * kFills + 3; ++i) step();
    if (!g_right) return 1;
    ++slides;
  }
  std::printf("%ld %ld %ld\n", slides, g_pictures, moving);
  return lists();
}
`,
});
if (out === null) process.exit(0);
const [slides, pictures, , lists, listPictures] = out.trim().split(/\s+/).map(Number);
assert.equal(slides, 6 * 4 * 2 * 6 * 2);
assert.ok(pictures > 4000, out);
assert.equal(lists, 12 * 4, 'and lists in every turn');
assert.ok(listPictures > 4000, out);

// Both boards hand the driver's questions on, and end a slide before anything
// else takes the framebuffers.
const read = (file) => readRepoFile(file).replace(/\r\n?/g, '\n');
const engine = read('src/devices/common/rgb_bounce_slide.cpp');
const fill = engine.slice(engine.indexOf('bool IRAM_ATTR fill('), engine.indexOf('bool IRAM_ATTR frame_done('));
assert.doesNotMatch(fill, /Serial|g_motion|portENTER|float/, 'the interrupt copies, the task computes');
for (const board of ['waveshare_s3_touch_lcd_5b/device_waveshare_s3_touch_lcd_5b.cpp', 'waveshare_s3_touch_lcd_7/device_waveshare_s3_touch_lcd_7.cpp', 'waveshare_s3_touch_lcd_7b/device_waveshare_s3_touch_lcd_7b.cpp', 'btt_panda_touch/device_btt_panda_touch.cpp']) {
  const code = read(`src/devices/${board}`);
  assert.match(code, /callbacks\.on_bounce_empty = onBounceEmpty;/, board);
  assert.match(code, /callbacks\.on_frame_buf_complete = onFrameComplete;/, board);
  assert.match(code, /IRAM_ATTR onBounceEmpty\([^{]*\{\s*return rgb_bounce_slide::fill\(buffer, first_pixel, bytes\);/, board);
  assert.match(code, /return rgb_bounce_slide::frame_done\(\);/, board);
  assert.match(code, /bool startSlides\(\) \{\s*if \([^)]*\) return false;[\s\S]*?rgb_bounce_slide::init\(slide\)/, `${board}: once it is switched on`);
}
console.log(`RGB bounce slide: ${slides} slides in every turn, ${pictures} pictures, each one of both pages at one place; ${lists} lists, ${listPictures} pictures, each at one row`);
