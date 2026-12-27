// The JC1060F570C (ESP32-S31) has one framebuffer and nobody here has the
// board. Its own driver code and the real slide engine run against a model of
// the panel's DMA: pages that follow the finger, one after another, in both
// directions and upside down, a last page that gives way, and the camera's
// full screen. Every picture the DMA sends is looked at: it is exactly one
// picture long, shows nothing that was not drawn yet, and after a slide the
// driver has its framebuffer back with the page that stays.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = (file) => readRepoFile(file).replace(/\r\n?/g, '\n');
const driver = read('src/devices/guition_jc1060f570c/device_guition_jc1060f570c.cpp');
const cut = (start, end) => {
  const at = driver.indexOf(start);
  assert.ok(at >= 0, start);
  const to = driver.indexOf(end, at);
  assert.ok(to > at, end);
  return driver.slice(at, to);
};

// Off from the start: one framebuffer, the driver's lists, nothing else.
assert.match(driver, /config\.num_fbs = 1;\s*config\.user_fbs\[0\] = g_framebuffer;/);
assert.match(driver, /callbacks\.on_vsync = onVsync;/, 'its other interrupt only comes after something was drawn');
assert.match(cut('void DeviceGuitionJC1060F570C::update() {', '\n}\n'), /display_slide::offer\(startSlides\);/);
assert.doesNotMatch(cut('void DeviceGuitionJC1060F570C::update() {', '\n}\n'), /newPicture|heap_caps/);
assert.match(cut('void DeviceGuitionJC1060F570C::displaySetRotation(', '\n}\n'), /endSlide\(true\);\s*g_rotation = /);
assert.match(cut('void DeviceGuitionJC1060F570C::displayFillScreen(', '\n}\n'), /displayEndFullFrames\(\);\s*endSlide\(true\);/);
// The camera: decoded by the chip, drawn by LVGL, the full screen into the framebuffer.
const stream = read('src/video/camera_stream.cpp');
assert.match(stream, /#if \(defined\(CONFIG_IDF_TARGET_ESP32P4\) \|\| defined\(CONFIG_IDF_TARGET_ESP32S31\)\) && \\\n\s*defined\(SOC_JPEG_DECODE_SUPPORTED\) && SOC_JPEG_DECODE_SUPPORTED\n#define CAMERA_STREAM_HW_JPEG 1/);
assert.match(stream, /#if defined\(CONFIG_IDF_TARGET_ESP32P4\)\n#define CAMERA_STREAM_DIRECT 1\n#else\n#define CAMERA_STREAM_DIRECT 0/);
assert.match(stream, /#if CAMERA_STREAM_DIRECT\n[^#]*JPEG_DEC_RGB_ELEMENT_ORDER_RGB;\n#else\n[^#]*JPEG_DEC_RGB_ELEMENT_ORDER_BGR;\n#endif/, 'in the order LVGL draws');
assert.match(stream, /#if CAMERA_STREAM_DIRECT\n\s*g_images\[i\]\.header\.cf = LV_COLOR_FORMAT_RGB565_SWAPPED;\n#else\n[^#]*g_images\[i\]\.header\.cf = LV_COLOR_FORMAT_RGB565;/);
assert.match(read('src/video/tcp_ack_socket.cpp'), /#if defined\(CONFIG_IDF_TARGET_ESP32P4\) \|\| defined\(CONFIG_IDF_TARGET_ESP32S31\) \|\| defined\(DEVICE_ESP32_S3_RGB_480\)/);
assert.match(read('src/video/camera_geometry.h'), /#elif defined\(CONFIG_IDF_TARGET_ESP32S31\)\n[^#]*kFps = 20;[^#]*kFullFit = "contain";/);

const out = compileAndRun({
  label: 'the S31 panel',
  files: {
    'sdkconfig.h': '#pragma once\n#define CONFIG_IDF_TARGET_ESP32S31 1\n',
    'src/devices/device_select.h': '#pragma once\n#define DEVICE_GUITION_JC1060F570C 1\n',
    'src/devices/common/rgb_panel_dma.h': `#pragma once
#include <cstdint>
namespace rgb_panel_dma {
constexpr int kChannels = 3;
extern bool g_dry;
bool sends_to_panel(int channel); bool writes_back(int channel); uintptr_t descriptor(int channel);
inline void forget_dry(int) {} inline bool ran_dry(int) { return false; }
}
`,
    'Arduino.h': `#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdarg>
struct Log { void printf(const char* f, ...) { va_list a; va_start(a, f); std::vsnprintf(line, sizeof(line), f, a); va_end(a); } void println(const char* t) { std::snprintf(line, sizeof(line), "%s", t); } char line[256]; };
extern Log Serial;
uint32_t millis(); uint32_t micros(); void delay(uint32_t ms); void delayMicroseconds(uint32_t us);
#define pdMS_TO_TICKS(ms) (ms)
`,
    'esp_attr.h': '#pragma once\n#define DRAM_ATTR\n#define IRAM_ATTR\n',
    'esp_timer.h': '#pragma once\n#include <cstdint>\nint64_t esp_timer_get_time();\n',
    'esp_memory_utils.h': '#pragma once\ninline bool esp_ptr_dma_capable(const void* p) { return p != nullptr; }\n',
    'esp_heap_caps.h': `#pragma once
#include <cstddef>
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_DMA 2
#define MALLOC_CAP_SPIRAM 4
#define MALLOC_CAP_8BIT 8
void* heap_caps_aligned_alloc(size_t align, size_t bytes, int caps);
inline size_t heap_caps_get_free_size(int) { return 8 * 1024 * 1024; }
void* heap_caps_aligned_calloc(size_t align, size_t n, size_t bytes, int caps);
void heap_caps_free(void* p);
`,
    'esp_cache.h': `#pragma once
#include <cstddef>
#define ESP_OK 0
#define ESP_CACHE_MSYNC_FLAG_DIR_C2M 1
#define ESP_CACHE_MSYNC_FLAG_UNALIGNED 2
int esp_cache_msync(void* at, size_t bytes, int flags);
`,
    'freertos/FreeRTOS.h': `#pragma once
#include <cstdint>
using BaseType_t = int; using UBaseType_t = unsigned; using TaskHandle_t = void*; using SemaphoreHandle_t = void*; using portMUX_TYPE = int;
#define pdFALSE 0
#define pdTRUE 1
#define portMAX_DELAY 0xffffffffu
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(l) (void)(l)
#define portEXIT_CRITICAL(l) (void)(l)
`,
    'freertos/semphr.h': `#pragma once
inline void* xSemaphoreCreateMutex() { static int one; return &one; }
inline void xSemaphoreTake(void*, uint32_t) {}
inline void xSemaphoreGive(void*) {}
`,
    'freertos/task.h': `#pragma once
#include <cstdint>
void vTaskDelay(uint32_t ms); uint32_t ulTaskNotifyTake(int, uint32_t); void vTaskNotifyGiveFromISR(void*, int*);
int xTaskCreatePinnedToCore(void (*f)(void*), const char*, uint32_t, void*, unsigned, void** task, int);
`,
  },
  sources: ['src/devices/common/rgb_page_slide.cpp', 'src/devices/common/rgb_list_ring.cpp'],
  harness: String.raw`
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>
#include <vector>
#include "src/devices/common/display_slide.h"
#include "src/devices/common/full_frame_paint.h"
#include "src/devices/common/interrupt_time.h"
#include "src/devices/common/rgb_list_ring.h"
#include "src/devices/common/rgb_page_slide.h"
#include "src/devices/common/rgb_slide_lists.h"
#include "src/devices/common/slide_start.h"
#include "src/devices/common/turned_copy.h"
using esp_lcd_panel_handle_t = void*;
struct esp_lcd_rgb_panel_event_data_t {};
#include "esp_cache.h"
void esp_lcd_panel_draw_bitmap(void*, int x0, int y0, int x1, int y1, const uint16_t* data);
namespace rgb_readout { inline void beforeWrite(int32_t, int32_t, int32_t) {} inline void afterWrite(int32_t, uint32_t) {} }
Log Serial;

// What the DMA reads is what was written back: every picture has a second self.
std::map<const uint8_t*, std::vector<uint8_t>> g_memory;
int g_pictures_taken = 0;
bool g_no_memory = false;
void* heap_caps_aligned_alloc(size_t, size_t bytes, int caps) {
  auto* p = static_cast<uint8_t*>(std::malloc(bytes));
  // In PSRAM the DMA reads what was written back, here too.
  if (caps & MALLOC_CAP_SPIRAM) { g_memory[p] = std::vector<uint8_t>(bytes, 0xE7); ++g_pictures_taken; }
  return p;
}
void heap_caps_free(void* p) { if (p && g_memory.erase(static_cast<uint8_t*>(p))) --g_pictures_taken; std::free(p); }
void* heap_caps_aligned_calloc(size_t align, size_t n, size_t bytes, int caps) {
  if (g_no_memory || align % 64 || caps != (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)) return nullptr;
  auto* p = static_cast<uint8_t*>(std::calloc(n, bytes));
  std::memset(p, 0xE7, n * bytes);  // it must be cleared by whoever shows it
  g_memory[p] = std::vector<uint8_t>(p, p + n * bytes);
  ++g_pictures_taken;
  return p;
}
uint8_t* memory_at(const void* at) {
  auto it = g_memory.upper_bound(static_cast<const uint8_t*>(at));
  if (it == g_memory.begin()) return nullptr;
  --it;
  const size_t offset = static_cast<size_t>(static_cast<const uint8_t*>(at) - it->first);
  return offset < it->second.size() ? it->second.data() + offset : nullptr;
}

${cut('constexpr const char* kLogTag', '// RGB panel wiring')}
${cut('#ifndef HOMETILES_JC1060F570C_PCLK_HZ', '// Backlight:')}
void* g_panel = &g_panel;
${cut('uint16_t* g_framebuffer = nullptr;', 'bool g_display_ready = false;')}
bool g_display_ready = true;
uint8_t g_rotation = 0;

using rgb_slide::Item;
std::vector<Item> g_list;  // the driver's
void driver_list() {
  const uint32_t piece = 4095, n = static_cast<uint32_t>((kFrameBytes + piece - 1) / piece);
  g_list.resize(n);
  for (uint32_t k = 0; k < n; ++k) {
    g_list[k].control = rgb_slide::control(k + 1 == n ? static_cast<uint32_t>(kFrameBytes - k * piece) : piece, k + 1 == n);
    g_list[k].buffer = reinterpret_cast<uint8_t*>(g_framebuffer) + k * piece;
    g_list[k].next = &g_list[k + 1 == n ? 0 : k + 1];
  }
}

// The panel: a picture begins with the blank lines, then the DMA goes through
// its list at the pixel clock. It takes a descriptor with the next one's place.
uint64_t g_now = 1000;
Item g_item; Item* g_at = nullptr;
std::vector<uint8_t> g_picture, g_shown;
long g_count = 0; const char* g_bad = nullptr;
uint64_t g_frame_begun = 0; uint32_t g_sent = 0; int g_notified = 0;
void (*g_look)() = nullptr;

// The engine's task on a thread of its own that only runs while the model's
// time stands still: it sleeps and waits as on the chip, the loop goes on.
struct Task {
  std::mutex lock; std::condition_variable turn;
  bool its_turn = false; bool there = false; bool waits = false; uint64_t due = 0;
  void hand_over(bool to_task) {
    std::unique_lock<std::mutex> hold(lock);
    its_turn = to_task;
    turn.notify_all();
    turn.wait(hold, [&] { return its_turn != to_task; });
  }
};
Task& g_task = *new Task;
bool task_due() { return g_task.there && (g_task.waits ? g_notified > 0 : g_now >= g_task.due); }
void run_task() { while (task_due()) g_task.hand_over(true); }
void vTaskDelay(uint32_t ms) { g_task.waits = false; g_task.due = g_now + ms * 1000ull; g_task.hand_over(false); }
uint32_t ulTaskNotifyTake(int, uint32_t) {
  if (!g_notified) { g_task.waits = true; g_task.hand_over(false); }
  g_notified = 0;
  return 1;
}
void vTaskNotifyGiveFromISR(void*, int* woken) { ++g_notified; *woken = 1; }
int xTaskCreatePinnedToCore(void (*f)(void*), const char*, uint32_t, void*, unsigned, void** task, int) {
  *task = &g_task;
  std::thread([f] {
    { std::unique_lock<std::mutex> hold(g_task.lock); g_task.turn.wait(hold, [] { return g_task.its_turn; }); }
    f(nullptr);
  }).detach();
  g_task.there = true;
  return 1;
}
bool onVsync(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_data_t*, void*);
void take(Item* at) { g_at = at; g_item.control = at->control; g_item.buffer = at->buffer; g_item.next = at->next; }
constexpr uint64_t kBlankUs = kLineClocks * (kFrameLines - kPanelHeight) / 34;
void advance(uint64_t us) {
  const uint64_t until = g_now + us;
  while (g_now < until) {
    run_task();
    // The time this piece is through.
    const uint32_t bytes = rgb_slide::bytes_of(g_item);
    const uint64_t done = g_frame_begun + kBlankUs + static_cast<uint64_t>(g_sent + bytes) * (kFramePeriodUs - kBlankUs) / kFrameBytes;
    const uint64_t next = g_task.there && !g_task.waits ? std::max(g_task.due, g_now + 1) : until;
    if (done > std::min(until, next)) { g_now = std::min(until, next); continue; }
    g_now = std::max(g_now, done);
    const uint8_t* from = memory_at(g_item.buffer);
    if (!from) { g_bad = "a piece outside of the pictures"; return; }
    g_picture.insert(g_picture.end(), from, from + bytes);
    g_sent += bytes;
    const bool end = g_item.control & rgb_slide::kEnd;
    take(g_item.next);
    if (!end) continue;
    if (g_picture.size() != kFrameBytes) { g_bad = "a picture of another length"; return; }
    g_shown.swap(g_picture); g_picture.clear(); g_sent = 0; ++g_count;
    g_frame_begun += kFramePeriodUs;
    if (g_look) g_look();
    onVsync(nullptr, nullptr, nullptr);
    if (g_bad) return;
  }
}
int64_t esp_timer_get_time() { return static_cast<int64_t>(g_now); }
uint32_t micros() { return static_cast<uint32_t>(g_now); }
uint32_t millis() { return static_cast<uint32_t>(g_now / 1000); }
void delay(uint32_t ms) { advance(ms * 1000ull); }
void delayMicroseconds(uint32_t us) { advance(us); }
namespace rgb_panel_dma {
bool sends_to_panel(int channel) { return channel == 1; }
bool writes_back(int) { return false; }
uintptr_t descriptor(int) { return reinterpret_cast<uintptr_t>(g_at); }
}
int esp_cache_msync(void* at, size_t bytes, int flags) {
  uint8_t* to = memory_at(at);
  if (!to || flags != (ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED)) return 1;
  std::memcpy(to, at, bytes);
  advance(bytes / 200);  // the PSRAM's pace
  return 0;
}
long g_driver_draws = 0;
// ESP-IDF: into its framebuffer, and its list leads to itself again.
void esp_lcd_panel_draw_bitmap(void*, int x0, int y0, int x1, int y1, const uint16_t* data) {
  ++g_driver_draws;
  if (data != g_framebuffer) for (int y = y0; y < y1; ++y) std::memcpy(g_framebuffer + y * kPanelWidth + x0, data + (y - y0) * (x1 - x0), static_cast<size_t>(x1 - x0) * 2);
  esp_cache_msync(g_framebuffer + y0 * kPanelWidth, static_cast<size_t>(y1 - y0) * kPanelWidth * 2, 3);
  g_list.back().next = &g_list[0];
}
namespace DeviceGuitionJC1060F570C {
void displayPushPixels(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data);
bool displayFullFrameInfo(uint16_t& width, uint16_t& height, uint16_t& turn_cw);
bool displayBeginFullFrames(); uint16_t* displayAcquireFullFrame(size_t& bytes); bool displaySubmitFullFrame(); void displayEndFullFrames();
}

${cut('// The interrupt at the end of a transfer comes', 'bool initDisplay() {').replace(/bool IRAM_ATTR onVsync/, 'bool onVsync')}
${cut('void DeviceGuitionJC1060F570C::displayPushPixels(', 'void DeviceGuitionJC1060F570C::displayPushPixelsDMA(')}
${cut('// The camera\'s full screen (#65): the JPEG decoder', 'void DeviceGuitionJC1060F570C::displayWaitDMA() {}')}

constexpr int W = kPanelWidth, H = kPanelHeight, kHead = 72, kStrip = 160;
constexpr uint16_t kGround = 0xE123, kEdge = 0xE456;
uint16_t mark(int page, int x, int y) { return static_cast<uint16_t>(page << 13 | (y & 7) << 10 | x); }
void draw(int page, int x0 = 0, int y0 = 0, int w = W, int h = H) {
  std::vector<uint16_t> band;
  for (int y = y0; y < y0 + h; y += 36) {
    const int rows = std::min(36, y0 + h - y);
    band.resize(static_cast<size_t>(w) * rows);
    for (int r = 0; r < rows; ++r) for (int x = 0; x < w; ++x) band[static_cast<size_t>(r) * w + x] = mark(page, x0 + x, y + r);
    DeviceGuitionJC1060F570C::displayPushPixels(x0, y, w, rows, band.data());
    advance(1500);
  }
}
uint16_t pixel(int x, int y) {
  const auto* p = reinterpret_cast<const uint16_t*>(g_shown.data());
  return (g_rotation & 3) == 2 ? p[(H - 1 - y) * W + W - 1 - x] : p[y * W + x];
}
int g_old = 0, g_new = 0, g_last = 0, g_most = 0; bool g_sideways_right = true, g_pulled = false;
// Every picture during a slide to the side: the head whole, the pages where
// the slide has them, ground only where nothing is drawn yet.
void look() {
  const int head = pixel(0, 0) >> 13;
  if (head != g_old && head != g_new) { g_bad = "the head"; return; }
  int d = -1;
  for (int y = 0; y < H; y += 1) {
    if (y < kHead) { for (int x = 0; x < W; x += 7) if (pixel(x, y) != mark(head, x, y)) { g_bad = "the head's pixels"; return; } continue; }
    const uint16_t first = g_sideways_right ? pixel(0, y) : pixel(W - 1, y);
    const int at = first >> 13 == g_old ? (g_sideways_right ? first & 1023 : W - 1 - (first & 1023)) : W;
    if (d < 0) d = at;
    if (at != d) { g_bad = "rows of two pictures"; return; }
    for (int x = 0; x < W; x += y % 8 ? 13 : 1) {
      const uint16_t got = pixel(x, y);
      const bool fresh = g_sideways_right ? x >= W - d : x < d;
      if (!fresh) { if (got != mark(g_old, g_sideways_right ? x + d : x - d, y)) { g_bad = "the old page"; return; } continue; }
      const int in = g_sideways_right ? x - (W - d) : x + W - d;
      const bool ground = got == kGround && (g_sideways_right ? in < kStrip : in >= W - kStrip);
      if (!ground && got != mark(g_new, in, y)) { g_bad = "what comes in"; return; }
      if (ground && d > kStrip) { g_bad = "too far before it is drawn"; return; }
    }
  }
  if (g_pulled && d > kStrip) { g_bad = "gave way too far"; return; }
  g_last = d; g_most = std::max(g_most, d);
}
bool all(int page) { for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) if (pixel(x, y) != mark(page, x, y)) return false; return true; }
int fail(const char* what, long a = 0) { std::printf("%s: %s (%ld) after %ld pictures, log: %s\n", what, g_bad ? g_bad : "-", a, g_count, Serial.line); return 1; }

int slide(bool right, bool forward, bool pulled, int from, int to, int pause_ms) {
  g_old = from; g_new = to; g_sideways_right = right; g_pulled = pulled; g_most = 0;
  const PageWay way = right ? PageWay::FromRight : PageWay::FromLeft;
  const long draws = g_driver_draws;
  if (!display_slide::ready(way)) return fail("ready");
  if (!display_slide::begin(way, kHead, kStrip, kGround, kEdge, pulled)) return fail("begin");
  if (!display_slide::active()) return fail("active");
  g_look = look;
  int place = 0;
  const auto finger = [&](int to_place, int steps) {
    const int begun = place;
    for (int i = 1; i <= steps && !g_bad; ++i) { place = begun + (to_place - begun) * i / steps; display_slide::follow(place, micros()); delay(9); }
  };
  finger(pulled ? 60 : 90, 6);
  if (!pulled) { draw(to); if (g_bad) return fail("drawing"); display_slide::open(); finger(forward ? 520 : 200, 20); }
  else { draw(from, 300, 200, 200, 60); finger(120, 8); }  // the page on show goes on living
  display_slide::settle(forward, forward ? 1500 : 0);
  for (int i = 0; i < 400 && !display_slide::settled() && !g_bad; ++i) delay(5);
  if (g_bad) return fail("moving");
  if (!display_slide::settled()) return fail("never there");
  // The whole page is the picture the panel is reading now.
  if (forward && g_most < W - 64) return fail("not all the way", g_most);
  if (!forward && g_last > 64) return fail("not back", g_last);
  if (g_most < 60) return fail("did not move", g_most);
  if (g_driver_draws != draws) return fail("the driver drew during the slide");
  display_slide::end(forward);
  if (g_bad) return fail("ending");
  if (display_slide::active()) return fail("still active");
  // From here on every picture is the page that stays, also while the UI draws
  // a part of it anew through the driver.
  const int stays = forward ? to : from;
  delay(static_cast<uint32_t>(pause_ms));
  draw(stays, 100, 300, 64, 40);
  if (g_bad) return fail("after");
  if (pause_ms) { g_look = nullptr; delay(60); if (!all(stays)) return fail("the page that stays", stays); }
  return 0;
}

// A list that scrolls (list_glide.h) through the same stream: every picture
// shows the window at one of its places, whole, and beside it the page.
constexpr int kTops = 8;  // a picture was put together up to 25 ms before its end
int g_tops[kTops]; int g_top_count = 0, g_list_seen = 0; bool g_list_exact = true;
display_slide::ListWindow g_window;
uint16_t listed(int x, int row) { return static_cast<uint16_t>(0x4000 | ((row * 53 + x) & 0x1FFF)); }
void look_at_list() {
  const auto stands = [&](int top) {
    for (int y = 0; y < g_window.h; ++y) for (int x = 0; x < g_window.w; x += y % 8 ? 11 : 1)
      if (pixel(g_window.x + x, g_window.y + y) != (top == INT32_MIN ? mark(1, g_window.x + x, g_window.y + y) : listed(x, top + y))) return false;
    return true;
  };
  for (int y = 0; y < H; ++y) for (int x = 0; x < W; x += 5) {
    const bool in = x >= g_window.x && x < g_window.x + g_window.w && y >= g_window.y && y < g_window.y + g_window.h;
    if (!in && pixel(x, y) != mark(1, x, y)) { g_bad = "beside the list"; return; }
  }
  for (int i = 0; i < std::min(g_top_count, kTops); ++i) if (stands(g_tops[i])) { ++g_list_seen; return; }
  if (!g_list_seen && stands(INT32_MIN)) return;  // the page, until the list's first picture
  g_bad = "the list in two places";
}
int scroll(bool alone) {
  g_look = nullptr;
  draw(1); delay(60);
  g_window = {alone ? 0 : 120, 140, alone ? W : 600, 400, alone};
  g_top_count = g_list_seen = 0;
  if (!display_slide::begin_list(g_window)) return fail("no list");
  const display_slide::ListRing* ring = display_slide::list();
  if (!ring || !display_slide::active() || ring->window.w != g_window.w || ring->rows < g_window.h + 100) return fail("its memory");
  g_look = look_at_list;
  const auto write = [&](int row, int rows) {
    std::vector<uint16_t> band;
    for (int done = 0; done < rows; done += 30) {
      const int here = std::min(30, rows - done);
      band.resize(static_cast<size_t>(g_window.w) * here);
      for (int r = 0; r < here; ++r) for (int x = 0; x < g_window.w; ++x) band[static_cast<size_t>(r) * g_window.w + x] = listed(x, row + done + r);
      if (!ring->write(0, row + done, g_window.w, here, band.data())) return false;
    }
    return true;
  };
  const auto show = [&](int top) { g_tops[g_top_count++ % kTops] = top; ring->show(top); };
  int top = 0, sent = 0, before = 0;
  if (!write(0, g_window.h)) return fail("write");
  show(0);
  for (int step = 0; step < 220 && !g_bad; ++step) {
    const int by = step % 60 < 30 ? std::rand() % 40 : -(std::rand() % 40);
    top += by;
    // As list_glide.cpp's hold_back(): nothing the panel still reads is written over.
    if (std::abs(top - before) > ring->rows - g_window.h - 4) for (int i = 0; i < 60 && !ring->taken(); ++i) delay(1);
    if (ring->taken()) before = sent;
    if (by > 0 && !write(top + g_window.h - by, by)) return fail("write");
    if (by < 0 && !write(top, -by)) return fail("write");
    show(top);
    sent = top;
    delay(static_cast<uint32_t>(6 + std::rand() % 20));
    // The page under the list is drawn for later, out of sight.
    if (step % 40 == 7) draw(1, g_window.x + 8, g_window.y + 8, 64, 40);
  }
  delay(60);
  if (g_bad) return fail("scrolling");
  if (!ring->taken() || !g_list_seen) return fail("not there", g_list_seen);
  const int seen = g_list_seen;
  g_top_count = 1; g_tops[0] = top;  // at rest: nothing but its last place
  delay(80);
  if (g_bad || g_list_seen <= seen) return fail("at rest");
  g_look = nullptr;
  display_slide::end_list();
  if (display_slide::active() || display_slide::list()) return fail("still active");
  delay(60);
  if (!all(1)) return fail("the page after the list");
  // Its memory goes back a while later.
  const int taken = g_pictures_taken;
  for (int i = 0; i < 80; ++i) { display_slide::service(); delay(50); }
  if (g_pictures_taken != taken - 1) return fail("its memory stays", g_pictures_taken);
  return 0;
}

int main() {
  g_framebuffer = newPicture();
  std::memset(g_framebuffer, 0, kFrameBytes);
  std::memset(memory_at(g_framebuffer), 0, kFrameBytes);
  driver_list(); g_frame_begun = g_now; take(&g_list[0]);
  g_vsync_us = static_cast<uint32_t>(g_now);
  display_slide::offer(startSlides);
  long slides = 0, full = 0;
  for (uint8_t turn : {0, 2}) {
    g_look = nullptr; g_rotation = turn;
    draw(1); delay(60);
    if (!all(1)) return fail("the first page");
    if (turn == 0) {
      // Off: one picture, the camera takes a second one and gives it back.
      display_slide::want(false);
      if (g_pictures_taken != 1 || display_slide::available()) return fail("not off", g_pictures_taken);
    }
    // The camera's full screen, with the setting off and then on.
    for (int with_slides = turn == 0 ? 0 : 1; with_slides < 2; ++with_slides) {
      if (with_slides) { display_slide::want(true); if (!display_slide::available() || g_pictures_taken != 2) return fail("on", g_pictures_taken); }
      using namespace DeviceGuitionJC1060F570C;
      uint16_t width = 0, height = 0, turned = 9;
      if (!displayFullFrameInfo(width, height, turned) || width != W || height != 592 || turned != (turn ? 180 : 0)) return fail("frame info", height);
      // Turned: the UI stays until the first frame (full_frame_paint.h) instead
      // of black, and back it has a picture in it.
      const bool still = turn != 0;
      full_frame_paint::g_keep = still;
      if (!displayBeginFullFrames()) return fail("full screen");
      full_frame_paint::g_keep = false;
      if (display_slide::ready(PageWay::FromLeft)) return fail("a slide under the camera");
      delay(60);
      const auto* first = reinterpret_cast<const uint16_t*>(g_shown.data());
      if (still) { if (!all(1)) return fail("the UI until the first frame"); }
      else for (int i = 0; i < W * H; ++i) if (first[i]) return fail("black first", i / W);
      draw(3, 0, 0, W, 40);  // the UI's clock goes on, out of sight
      static int value; static bool torn; static int seen; value = 0; torn = false; seen = 0;
      g_look = [] {
        const auto* p = reinterpret_cast<const uint16_t*>(g_shown.data());
        if (value < 2) return;  // the UI until then, or black
        for (int i = 0; i < 4 * W; ++i) if (p[i] || p[W * H - 1 - i]) torn = true;
        for (int i = 4 * W; i < 596 * W; ++i) if (p[i] != p[4 * W]) torn = true;
        if (p[4 * W]) ++seen;
      };
      for (int frame = 0; frame < 30; ++frame) {
        size_t bytes = 0;
        uint16_t* to = displayAcquireFullFrame(bytes);
        if (!to || bytes != static_cast<size_t>(592) * W * 2 || reinterpret_cast<uint8_t*>(to) - reinterpret_cast<uint8_t*>(g_framebuffer) != 4 * W * 2) return fail("where to decode");
        if (micros() - g_vsync_us > 900) return fail("in the middle of a picture", micros() - g_vsync_us);
        ++value;
        // The decoder writes memory from the top, 16 rows at a time.
        for (int row = 0; row < 592; row += 16) {
          auto* mem = reinterpret_cast<uint16_t*>(memory_at(to + row * W));
          for (int i = 0; i < 16 * W; ++i) mem[i] = static_cast<uint16_t>(value);
          advance(270);
        }
        std::memcpy(to, memory_at(to), bytes);
        if (!displaySubmitFullFrame()) return fail("submit");
        delay(static_cast<uint32_t>(std::rand() % 40));
      }
      if (torn || seen < 25) return fail("a torn frame", seen);
      g_look = nullptr;
      if (still) full_frame_paint::g_paint = [](uint16_t* pixels, void*) { for (int y = 200; y < 300; ++y) for (int x = 100; x < 400; ++x) pixels[y * W + x] = 0x4321; };
      displayEndFullFrames(); delay(60);
      full_frame_paint::g_paint = nullptr;
      if (still) {
        const auto* back = reinterpret_cast<const uint16_t*>(g_shown.data());
        for (int y = 200; y < 300; ++y) for (int x = 100; x < 400; ++x) if (back[y * W + x] != 0x4321) return fail("the popup's picture", y);
        draw(1); draw(3, 0, 0, W, 40); delay(60);
      }
      for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) if (pixel(x, y) != mark(y < 40 ? 3 : 1, x, y)) return fail("the UI again", y);
      if (g_pictures_taken != (with_slides ? 2 : 1)) return fail("the second picture", g_pictures_taken);
      draw(1, 0, 0, W, 40); delay(60);
      ++full;
    }
    int page = 1;
    for (int round = 0; round < 24; ++round) {
      const bool right = std::rand() % 2, pulled = round % 6 == 5, forward = !pulled && round % 4 != 3;
      const int to = pulled ? page : 1 + page % 5;
      if (const int bad = slide(right, forward, pulled, page, to, round % 3 ? 0 : 70)) return bad;
      if (forward) page = to;
      ++slides;
    }
    // Up and down, and off to the side: Settings, a folder and Home.
    for (PageWay way : {PageWay::FromBelow, PageWay::FromAbove, PageWay::OffRight, PageWay::OffLeft}) for (bool forward : {true, false}) {
      g_look = nullptr;
      const int to = 1 + page % 5;
      if (!display_slide::begin(way, 0, kStrip, kGround, kEdge)) return fail("begin upright");
      display_slide::follow(80, micros()); delay(20); draw(to); display_slide::open(); display_slide::settle(forward, forward ? 900 : -900);
      for (int i = 0; i < 400 && !display_slide::settled() && !g_bad; ++i) delay(5);
      display_slide::end(forward);
      if (!forward) draw(page); else page = to;
      delay(80);
      if (g_bad || !all(page)) return fail("up and down", page);
      ++slides;
    }
    draw(1); delay(60);
    for (bool alone : {true, false, true}) if (const int bad = scroll(alone)) return bad;
  }
  std::printf("%ld %ld %ld\n", slides, full, g_count);
}
`,
});
if (out === null) process.exit(0);
const [slides, full, pictures] = out.trim().split(/\s+/).map(Number);
assert.ok(slides === 64 && full === 3 && pictures > 1000, out);
console.log(`The S31 panel: ${slides} slides and ${full} camera full screens, ${pictures} pictures looked at`);
