// The panels' own side of a list that scrolls without a tear
// (src/ui/shared/list_glide.h): the real p4_list_ring.cpp with its copies made
// in a task of their own, and the real rgb_list_ring.cpp and rgb_bounce_list.cpp,
// under real LVGL. What the panel's DMA would read, or the CPU for one behind
// bounce buffers, is put together here piece by piece, for a panel
// that stands upright inside and one that lies, also turned by 180 degrees, and
// has to be the picture LVGL draws.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {framesOf, runListGlide} from '../../lib/list-glide-host.mjs';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');

// Every board of the kind comes to it by itself, where it begins a slide.
assert.match(read('src/devices/common/p4_dsi_slide_engine.cpp'), /if \(const display_slide::ListWindow\* window = display_slide::list_window\(\)\) \{[\s\S]*?return p4_list_ring::begin\(place, \*window\);/);
assert.match(read('src/devices/common/rgb_sliding_display.h'), /if \(const display_slide::ListWindow\* window = display_slide::list_window\(\)\) \{\s*sliding_ = rgb_list_ring::begin\(/);
assert.match(read('src/devices/guition_jc1060f570c/device_guition_jc1060f570c.cpp'), /g_sliding = rgb_list_ring::begin\(/);
assert.match(read('src/devices/common/rgb_bounce_slide.cpp'), /if \(const display_slide::ListWindow\* window = display_slide::list_window\(\)\) \{[\s\S]*?return rgb_bounce_list::begin\(place, \*window\);/);
// Each of these engines says so, and gives the memory back once per loop pass.
assert.match(read('src/devices/common/display_slide.h'), /void \(\*service\)\(\) = nullptr;[\s\S]*?bool \(\*still\)\(\) = nullptr;[\s\S]*?bool lists = false;/);
assert.match(read('src/devices/common/rgb_bounce_slide.cpp'), /return \{ready, begin, follow, open, settle, settled, end, active, report, rgb_bounce_list::service, nullptr, true\};/);
// The interrupt shows a picture that was put together before, without a call
// that could lie in the flash.
const slide = read('src/devices/common/p4_dsi_page_slide.cpp');
assert.match(slide, /__attribute__\(\(always_inline\)\) inline void copy_picture\(/);
assert.match(slide, /if \(g_is_list && g_list_new\) \{\s*copy_picture\(g_feed\.frame, g_list_pictures\[g_list_wanted\]\);\s*g_list_new = false;/);
// The PPA turns bands, never strips of a few rows (issue #190).
const ring = read('src/devices/common/p4_list_ring.cpp');
assert.match(ring, /constexpr int32_t kPpaRows = 16;/);
assert.match(ring, /if \(!g_ppa_ready \|\| h < kPpaRows \|\|/);
// No memory is given back that the panel or a copy still has.
assert.match(ring, /if \(!p4_dsi_page_slide::idle\(\) \|\| g_copying \|\| g_broken\) \{/);
assert.match(read('src/devices/common/rgb_list_ring.cpp'), /if \(rgb_page_slide::active\(\) \|\| !rgb_page_slide::left\(\)\) \{/);
assert.match(read('src/devices/common/rgb_bounce_list.cpp'), /if \(rgb_bounce_slide::active\(\)\) \{/);

const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: LVGL 9.6.0 or a compiler is missing');
  process.exit(0);
}

const freertos = String.raw`#pragma once
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
using BaseType_t = int; using UBaseType_t = unsigned; using TickType_t = uint32_t;
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define portMAX_DELAY 0xFFFFFFFFu
#define pdMS_TO_TICKS(ms) (ms)
struct Sem {
  std::mutex m; std::condition_variable c; unsigned count, most;
  Sem(unsigned most, unsigned count) : count(count), most(most) {}
  int take(uint32_t ms) {
    std::unique_lock<std::mutex> lock(m);
    if (ms == portMAX_DELAY) c.wait(lock, [&] { return count > 0; });
    else if (!c.wait_for(lock, std::chrono::milliseconds(ms), [&] { return count > 0; })) return pdFALSE;
    --count;
    return pdTRUE;
  }
  void give() { { std::lock_guard<std::mutex> lock(m); if (count < most) ++count; } c.notify_all(); }
};
using SemaphoreHandle_t = Sem*;
inline Sem* xSemaphoreCreateMutex() { return new Sem(1, 1); }
inline Sem* xSemaphoreCreateCounting(unsigned most, unsigned count) { return new Sem(most, count); }
inline int xSemaphoreTake(Sem* s, uint32_t ms) { return s->take(ms); }
inline void xSemaphoreGive(Sem* s) { s->give(); }
inline void xSemaphoreGiveFromISR(Sem* s, int*) { s->give(); }
struct Task { std::mutex m; std::condition_variable c; unsigned notes = 0; bool waits = false; };
using TaskHandle_t = Task*;
inline Task* g_the_task = nullptr;
inline thread_local Task* g_this_task = nullptr;
inline int xTaskCreatePinnedToCore(void (*run)(void*), const char*, uint32_t, void* with, unsigned, Task** handle, int) {
  Task* task = new Task(); g_the_task = task; if (handle) *handle = task;
  std::thread([=] { g_this_task = task; run(with); }).detach();
  return pdPASS;
}
inline uint32_t ulTaskNotifyTake(int, uint32_t) {
  Task* t = g_this_task; std::unique_lock<std::mutex> lock(t->m);
  t->waits = true; t->c.notify_all();
  t->c.wait(lock, [&] { return t->notes > 0; });
  t->waits = false; t->notes = 0;
  return 1;
}
inline void xTaskNotifyGive(Task* t) { { std::lock_guard<std::mutex> lock(t->m); ++t->notes; } t->c.notify_all(); }
// Until it has nothing left to do.
inline void let_the_task_finish() {
  if (!g_the_task) return;
  std::unique_lock<std::mutex> lock(g_the_task->m);
  g_the_task->c.wait_for(lock, std::chrono::seconds(5), [&] { return g_the_task->waits && !g_the_task->notes; });
}
`;
const caches = String.raw`#pragma once
#include <cstddef>
#define ESP_CACHE_MSYNC_FLAG_DIR_C2M 1
#define ESP_CACHE_MSYNC_FLAG_DIR_M2C 2
#define ESP_CACHE_MSYNC_FLAG_INVALIDATE 4
#define ESP_CACHE_MSYNC_FLAG_UNALIGNED 8
#define ESP_CACHE_MSYNC_FLAG_TYPE_DATA 16
inline int esp_cache_msync(void*, size_t, int) { return 0; }
`;
const heap = String.raw`#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
inline size_t g_heap_free = 16 * 1024 * 1024;
inline void* heap_caps_aligned_alloc(size_t align, size_t bytes, int) {
  char* raw = static_cast<char*>(malloc(bytes + align + sizeof(void*)));
  char* at = reinterpret_cast<char*>((reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) / align * align);
  reinterpret_cast<void**>(at)[-1] = raw;
  // What nobody wrote shows.
  for (size_t i = 0; i + 1 < bytes; i += 2) *reinterpret_cast<uint16_t*>(at + i) = 0xF81F;
  return at;
}
inline void heap_caps_free(void* at) { if (at) free(reinterpret_cast<void**>(at)[-1]); }
inline size_t heap_caps_get_free_size(int) { return g_heap_free; }
`;

// What counts in the scenes, around the driver's own functions.
const counted = String.raw`
display_slide::ListRing g_driver_ring;
bool take_over(const display_slide::ListWindow& window) {
  g_driver_ring = *display_slide::list();
  display_slide::ListRing ring = g_driver_ring;
  ring.write = [](int32_t x, int32_t row, int32_t w, int32_t h, const uint16_t* pixels) {
    g_written += uint64_t(w) * h;
    if (!g_driver_ring.write(x, row, w, h, pixels)) ++g_outside;
    return true;
  };
  if (ring.write_beside) ring.write_beside = [](int32_t x, int32_t row, int32_t w, int32_t h, const uint16_t* pixels) {
    if (!g_driver_ring.write_beside(x, row, w, h, pixels)) return false;
    g_written += uint64_t(w) * h;
    return true;
  };
  ring.show = [](int32_t top) { g_top = top; g_driver_ring.show(top); };
  display_slide::hold(ring);
  g_taken = ring.window;
  ++g_begun;
  return true;
}
`;

const p4Files = {
  'sdkconfig.h': '#pragma once\n#define CONFIG_IDF_TARGET_ESP32P4 1\n',
  'esp_cache.h': caches,
  'esp_heap_caps.h': heap,
  'esp_attr.h': '#pragma once\n#define IRAM_ATTR\n#define DRAM_ATTR\n',
  'freertos/FreeRTOS.h': freertos,
  'freertos/semphr.h': '#pragma once\n#include "freertos/FreeRTOS.h"\n',
  'freertos/task.h': '#pragma once\n#include "freertos/FreeRTOS.h"\n',
  'esp_private/async_memcpy_dma2d.h': String.raw`#pragma once
#include <cstdint>
#include <cstring>
#include <esp_attr.h>
#define ESP_OK 0
#define ESP_COLOR_FOURCC_RGB16 1
struct Copier {}; using async_memcpy_dma2d_handle_t = Copier*;
struct async_memcpy_dma2d_event_data_t {};
struct async_memcpy_dma2d_config_t { uint32_t backlog, dma_burst_size; };
struct async_memcpy_dma2d_trans_desc_t { const void* src_buffer; void* dst_buffer; uint32_t src_stride, dst_stride, src_height, dst_height, src_x, src_y, dst_x, dst_y, copy_width, copy_height, pixel_format; };
inline int esp_async_memcpy_install_dma2d(const async_memcpy_dma2d_config_t*, Copier** h) { static Copier c; *h = &c; return ESP_OK; }
inline int esp_async_memcpy_dma2d(Copier* h, const async_memcpy_dma2d_trans_desc_t* t, bool (*done)(Copier*, async_memcpy_dma2d_event_data_t*, void*), void* arg) {
  if (t->src_x + t->copy_width > t->src_stride || t->dst_x + t->copy_width > t->dst_stride || t->src_y + t->copy_height > t->src_height || t->dst_y + t->copy_height > t->dst_height) return 1;
  for (uint32_t r = 0; r < t->copy_height; ++r)
    std::memcpy(static_cast<uint16_t*>(t->dst_buffer) + size_t(t->dst_y + r) * t->dst_stride + t->dst_x, static_cast<const uint16_t*>(t->src_buffer) + size_t(t->src_y + r) * t->src_stride + t->src_x, t->copy_width * 2);
  done(h, nullptr, arg);
  return ESP_OK;
}
`,
  'src/core/display/dma2d_arbiter.h': '#pragma once\n#include <cstdint>\nnamespace dma2d_arbiter { inline bool lock(uint32_t) { return true; } inline void unlock() {} inline void hand_over() {} }\n',
  'src/devices/common/p4_dsi_readout.h': '#pragma once\n#include <cstdint>\nnamespace p4_dsi_readout { inline volatile uint32_t g_refresh_period_us = 0; inline volatile uint32_t g_last_refresh_us = 0; }\ninline uint32_t since_us(uint32_t) { return 0; }\n',
  'src/devices/common/p4_dsi_ui_ppa.h': String.raw`#pragma once
#include "src/devices/common/p4_dsi_cpu_rotate.h"
namespace p4_dsi_ui_ppa {
enum class Result { CpuFallback, Drawn, Failed };
inline unsigned g_turned = 0;
class Client {
 public:
  explicit Client(const char*) {}
  void init() {}
  struct PanelRect { int32_t x, y, w, h; };
  static PanelRect panelRect(int32_t panel_width, int32_t panel_height, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t rotation, bool upright) {
    const bool flipped = (rotation & 0x02) != 0;
    if (upright) return {flipped ? panel_width - x - w : x, flipped ? panel_height - y - h : y, w, h};
    return {flipped ? y : panel_width - y - h, flipped ? panel_height - x - w : x, h, w};
  }
  Result rotateBeginInto(uint16_t* memory, int32_t panel_width, int32_t panel_height, int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data, uint8_t rotation, bool upright, bool swap = false) {
    if (w < 300 || h < 8 || pending_) return Result::CpuFallback;
    at_ = panelRect(panel_width, panel_height, x, y, w, h, rotation, upright);
    if (at_.x < 0 || at_.y < 0 || at_.x + at_.w > panel_width || at_.y + at_.h > panel_height) return Result::Failed;
    if (upright) p4_dsi_cpu_rotate::copy_into(memory, panel_width, panel_width, panel_height, x, y, w, h, data, rotation != 0, swap);
    else p4_dsi_cpu_rotate::rotate_into(memory, panel_width, at_.x, at_.y, w, h, data, rotation != 0, swap);
    pending_ = true;
    ++g_turned;
    return Result::Drawn;
  }
  bool rotateDone() const { return true; }
  Result rotateFinishInto(bool (*written)(int32_t, int32_t, int32_t, int32_t)) { if (pending_) written(at_.x, at_.y, at_.w, at_.h); pending_ = false; return Result::Drawn; }
 private:
  PanelRect at_{};
  bool pending_ = false;
};
}
`,
  'src/devices/common/p4_dsi_page_slide.h': String.raw`#pragma once
#include "src/devices/common/p4_dsi_slide_rows.h"
#include "src/devices/common/p4_work_slide.h"
namespace p4_dsi_page_slide {
struct Report { uint32_t pictures, longest_us, late; bool row_by_row; };
struct ListSide { const uint16_t* memory = nullptr; int32_t rows = 0; bool goes_on = false; p4_work_slide::Compose compose = nullptr; };
bool lists_ready(bool lies);
bool lists_copied();
bool begin_list(const uint16_t* screen, bool lies, const p4_dsi_slide::RowFrame& picture, const ListSide& side);
void show_list(const p4_dsi_slide::RowFrame& picture);
bool copy_list();
bool list_held();
bool list_taken();
bool idle();
bool active();
Report report();
}
`,
};
const p4Engine = String.raw`
#include <mutex>
#include "freertos/FreeRTOS.h"
#include "src/devices/common/p4_dsi_page_slide.h"
#include "src/devices/common/p4_dsi_ui_ppa.h"
#include "src/devices/common/p4_list_ring.h"
constexpr int PW = PANEL_LIES ? W : H, PH = PANEL_LIES ? H : W;
std::vector<uint16_t> g_panel(W * H);
std::mutex g_picture_lock;
p4_dsi_slide::RowFrame g_picture;
size_t on_panel(int x, int y) {
#if PANEL_LIES
  return PANEL_FLIPPED ? size_t(PH - 1 - y) * PW + (PW - 1 - x) : size_t(y) * PW + x;
#else
  return PANEL_FLIPPED ? size_t(PH - 1 - x) * PW + y : size_t(x) * PW + (PW - 1 - y);
#endif
}
// The ESP32-P4 v3.x: p4_work_slide.cpp's make(), with the real planner.
p4_dsi_page_slide::ListSide g_side;
bool g_again = false, g_broken_picture = false;
uint32_t g_made = 0;
uint64_t g_copied_pixels = 0;
p4_work_pages::WorkPage g_holds[2];
std::vector<uint16_t> g_work[2];
p4_work_slide::Next g_next;
std::vector<uint16_t> g_shown_picture;
namespace p4_work_slide {
bool busy() { return false; }
uint32_t early_us() { return 0; }
Report report() { return {g_made, 0, 0, 0}; }
}
std::vector<uint16_t> read_picture(const p4_dsi_slide::RowFrame& frame) {
  std::vector<uint16_t> read;
  read.reserve(W * H);
  uint32_t band = 0;
  for (int row = 0; row < PH; ++row) {
    while (frame.bands[band].end <= row) ++band;
    for (uint32_t i = 0; i < frame.bands[band].count; ++i) {
      const auto& piece = frame.bands[band].pieces[i];
      const auto* from = reinterpret_cast<const uint16_t*>(piece.base + uintptr_t(row) * PW * 2);
      read.insert(read.end(), from, from + piece.bytes / 2);
    }
  }
  return read;
}
// One picture of the panel. False: the same once more.
bool make_picture() {
  using namespace p4_work_pages;
  static p4_dsi_slide::RowFrame frame;
  static Parts picture, placed, rest;
  static Plan plan;
  g_next = p4_work_slide::Next();
  g_next.frame = &frame;
  g_next.work_page = g_made & 1;
  if (!g_side.compose(g_next)) return false;
  Shape shape; shape.width = PW; shape.rows = PH; shape.new_rows = g_side.rows; shape.goes_on = g_side.goes_on;
  if (g_next.all) for (auto& holds : g_holds) holds.begin();
  for (uint32_t i = 0; i < g_next.changed_count; ++i) for (auto& holds : g_holds) holds.changed(g_next.changed[i].page, g_next.changed[i].x, g_next.changed[i].y, g_next.changed[i].w, g_next.changed[i].h, rest);
  WorkPage& holds = g_holds[g_made & 1];
  std::vector<uint16_t>& memory = g_work[g_made & 1];
  const void* pages[2] = {g_panel.data(), g_side.memory};
  if (!parts_of(frame, shape, pages[0], pages[1], picture) || !holds.plan(shape, picture, plan, placed, rest)) { g_broken_picture = true; return true; }
  for (uint32_t c = 0; c < plan.count; ++c) {
    const Part& part = plan.copies[c];
    if (part.from_x < 0 || part.from_x + part.w > PW || part.from_y < 0 || part.from_y + part.h > shape.rows_of(part.page) || part.x < 0 || part.x + part.w > PW || part.y < 0 || part.y + part.h > shape.all_rows()) { g_broken_picture = true; return true; }
    for (int y = 0; y < part.h; ++y) std::memcpy(&memory[size_t(part.y + y) * PW + part.x], static_cast<const uint16_t*>(pages[part.page]) + size_t(part.from_y + y) * PW + part.from_x, part.w * 2);
    g_copied_pixels += uint64_t(part.w) * part.h;
  }
  holds.done(shape, picture, plan.layout);
  g_shown_picture.clear();
  for (uint32_t p = 0; p < plan.piece_count; ++p) {
    const auto* from = reinterpret_cast<const uint16_t*>(reinterpret_cast<const uint8_t*>(memory.data()) + plan.pieces[p].at);
    g_shown_picture.insert(g_shown_picture.end(), from, from + plan.pieces[p].bytes / 2);
  }
  ++g_made;
  // What the panel gets is what the bands say.
  if (g_shown_picture != read_picture(frame)) g_broken_picture = true;
  return true;
}
namespace p4_dsi_page_slide {
bool lists_ready(bool) { return true; }
bool lists_copied() { return PANEL_COPIES; }
bool list_held() { return g_on; }
bool copy_list() {
  if (!g_shown) {
    p4_work_pages::Shape shape; shape.width = PW; shape.rows = PH;
    for (int i = 0; i < 2; ++i) { g_holds[i].begin(); g_work[i].assign(shape.bytes() / 2, 0xDEAD); }
    g_made = 0;
  }
  g_shown = true;
  return true;
}
bool idle() { return !g_on; }
bool active() { return g_on; }
bool list_taken() { return true; }
Report report() { return {100, 0, 0, true}; }
bool begin_list(const uint16_t* screen, bool lies, const p4_dsi_slide::RowFrame& picture, const ListSide& side) {
  if (screen != g_panel.data() || lies != PANEL_LIES) return false;
  g_side = side;
  std::lock_guard<std::mutex> lock(g_picture_lock);
  g_picture = picture; g_on = true; g_shown = false;
  return true;
}
void show_list(const p4_dsi_slide::RowFrame& picture) { std::lock_guard<std::mutex> lock(g_picture_lock); g_picture = picture; g_shown = true; }
}
${counted}
bool engine_begin(PageWay, int32_t, int32_t, uint16_t, uint16_t) {
  const display_slide::ListWindow* window = display_slide::list_window();
  if (!window || g_on || g_refuse) return false;
  // As the boards have it: a band runs on beside LVGL.
  display_flush_gate::set_backend({[](int32_t, int32_t, int32_t, int32_t, const uint16_t*) { return false; }, [] { return true; }, [] {}});
  display_flush_gate::g_dispatch_gated = true;
  p4_list_ring::Place place;
  place.screen = g_panel.data(); place.width = PW; place.rows = PH; place.lies = PANEL_LIES; place.flipped = PANEL_FLIPPED;
  if (!p4_list_ring::begin(place, *window)) return false;
  return take_over(*window);
}
std::vector<uint16_t> on_glass() {
  p4_list_ring::service();
  if (!g_on) return g_screen;
  // With every copy there the list stands on the very pixel.
  let_the_task_finish();
  for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) g_panel[on_panel(x, y)] = g_screen[size_t(y) * W + x];
  std::vector<uint16_t> read;
  if (PANEL_COPIES) {
    if (!g_shown) return g_screen;
    // One or two pictures while it moves, and now and then it rests: then it
    // stands at its very place.
    static int calls = 0;
    const bool rests = ++calls % 3 == 0;
    for (int i = 0; i < (rests ? 5 : 1 + calls % 2); ++i) make_picture();
    if (g_broken_picture) return std::vector<uint16_t>(W * H);
    if (!rests) return truth(g_display);
    read = g_shown_picture;
  } else {
    std::lock_guard<std::mutex> lock(g_picture_lock);
    read = read_picture(g_picture);
  }
  std::vector<uint16_t> glass(W * H);
  if (read.size() != glass.size()) return glass;
  for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) glass[size_t(y) * W + x] = read[on_panel(x, y)];
  return glass;
}
`;

const rgbFiles = {
  'sdkconfig.h': '#pragma once\n#define CONFIG_IDF_TARGET_ESP32S31 1\n',
  'src/devices/page_slide_select.h': '#pragma once\n#define DEVICE_PAGE_SLIDE\n',
  'src/devices/common/rgb_readout.h': '#pragma once\n#include <cstdint>\nnamespace rgb_readout { inline uint32_t g_period_us = 0; inline volatile uint32_t g_frame_end_us = 0; }\ninline uint32_t since_us(uint32_t) { return 0; }\n',
  'esp_cache.h': caches,
  'esp_heap_caps.h': heap,
  'src/devices/common/rgb_page_slide.h': String.raw`#pragma once
#include <cstdint>
namespace rgb_page_slide {
struct ListStart { uint8_t from = 0; bool flipped = false; const uint8_t* memory = nullptr; int32_t length = 0; int32_t x = 0, y = 0, w = 0, h = 0; };
struct Report { uint32_t pictures, longest_us, late; };
bool begin_list(const ListStart& start); void show_list(int32_t top); bool list_taken(); bool active(); bool left(); Report report();
constexpr uint32_t kPreparedUs = 6500;
}
`,
};
const rgbEngine = String.raw`
#include "src/devices/common/rgb_list_ring.h"
#include "src/devices/common/rgb_page_slide.h"
#include "src/devices/common/rgb_slide_lists.h"
std::vector<uint16_t> g_panel(W * H);
rgb_slide::List g_list;
size_t on_panel(int x, int y) { return PANEL_FLIPPED ? size_t(H - 1 - y) * W + (W - 1 - x) : size_t(y) * W + x; }
namespace rgb_page_slide {
bool begin_list(const ListStart& start) {
  if (start.from != 1 || start.flipped != PANEL_FLIPPED || start.length < start.h) return false;
  g_list = rgb_slide::List();
  g_list.memory = start.memory; g_list.length = start.length; g_list.x = start.x; g_list.y = start.y; g_list.w = start.w; g_list.h = start.h;
  g_on = true; g_shown = false;
  return true;
}
void show_list(int32_t top) { g_list.top = top; g_shown = true; }
bool list_taken() { return true; }
bool active() { return g_on; }
bool left() { return true; }
Report report() { return {100, 0, 0}; }
}
${counted}
bool engine_begin(PageWay, int32_t, int32_t, uint16_t, uint16_t) {
  const display_slide::ListWindow* window = display_slide::list_window();
  if (!window || g_on || g_refuse) return false;
  // The last scene has hardly any memory left: fewer rows.
  if (g_ring_rows) g_heap_free = 1024 * 1024 + size_t(W) * 2 * 420;
  if (!rgb_list_ring::begin({1, W, H, PANEL_FLIPPED}, *window)) return false;
  return take_over(*window);
}
std::vector<uint16_t> on_glass() {
  rgb_list_ring::service();
  if (!g_on || !g_shown) return g_screen;
  for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) g_panel[on_panel(x, y)] = g_screen[size_t(y) * W + x];
  rgb_slide::Panel panel; panel.width = W; panel.rows = H; panel.flipped = PANEL_FLIPPED;
  rgb_slide::Picture picture; picture.is_list = true; picture.list = g_list; picture.from = reinterpret_cast<const uint8_t*>(g_panel.data());
  std::vector<uint16_t> read;
  rgb_slide::pieces(panel, picture, [&](const uint8_t* from, uint32_t bytes) { read.insert(read.end(), reinterpret_cast<const uint16_t*>(from), reinterpret_cast<const uint16_t*>(from + bytes)); });
  std::vector<uint16_t> glass(W * H);
  if (read.size() != glass.size()) return glass;
  for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) glass[size_t(y) * W + x] = read[on_panel(x, y)];
  return glass;
}
`.replace('#include "src/devices/common/rgb_list_ring.h"', '#include "esp_heap_caps.h"\n#include "src/devices/common/rgb_list_ring.h"');

// Behind bounce buffers the CPU copies the pieces (rgb_bounce_slide.cpp, whose
// own way with the buffers is in test-rgb-bounce-slide.mjs).
const bounceFiles = {
  'sdkconfig.h': '#pragma once\n#define CONFIG_IDF_TARGET_ESP32S3 1\n',
  'src/devices/page_slide_select.h': '#pragma once\n#define DEVICE_PAGE_SLIDE\n',
  'esp_heap_caps.h': heap,
  'freertos/FreeRTOS.h': `#pragma once
struct portMUX_TYPE {};
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(lock) (void)(lock)
#define portEXIT_CRITICAL(lock) (void)(lock)
`,
  'src/devices/common/rgb_bounce_slide.h': `#pragma once
#include "src/devices/common/p4_dsi_slide_rows.h"
namespace rgb_bounce_slide {
bool begin_list(const p4_dsi_slide::RowFrame& first, bool (*compose)(p4_dsi_slide::RowFrame& next));
bool list_taken();
bool active();
}
`,
};
const bounceEngine = String.raw`
#include "esp_heap_caps.h"
#include "src/devices/common/rgb_bounce_list.h"
#include "src/devices/common/rgb_bounce_slide.h"
constexpr int PW = PANEL_LIES ? W : H, PH = PANEL_LIES ? H : W;
std::vector<uint16_t> g_panel(W * H);
p4_dsi_slide::RowFrame g_frames[2];
int g_in_use = 0;
bool (*g_compose)(p4_dsi_slide::RowFrame&) = nullptr;
size_t on_panel(int x, int y) {
#if PANEL_LIES
  return PANEL_FLIPPED ? size_t(PH - 1 - y) * PW + (PW - 1 - x) : size_t(y) * PW + x;
#else
  return PANEL_FLIPPED ? size_t(PH - 1 - x) * PW + y : size_t(x) * PW + (PW - 1 - y);
#endif
}
namespace rgb_bounce_slide {
bool begin_list(const p4_dsi_slide::RowFrame& first, bool (*compose)(p4_dsi_slide::RowFrame&)) {
  g_frames[g_in_use] = first; g_compose = compose; g_on = true; g_shown = false;
  return true;
}
bool list_taken() { return true; }
bool active() { return g_on; }
}
${counted}
bool engine_begin(PageWay, int32_t, int32_t, uint16_t, uint16_t) {
  const display_slide::ListWindow* window = display_slide::list_window();
  if (!window || g_on || g_refuse) return false;
  // The last scene has hardly any memory left: fewer rows.
  if (g_ring_rows && PANEL_LIES) g_heap_free = 1024 * 1024 + size_t(W) * 2 * 420;
  rgb_bounce_list::Place place;
  place.screen = g_panel.data(); place.width = PW; place.rows = PH; place.lies = PANEL_LIES; place.flipped = PANEL_FLIPPED;
  if (!rgb_bounce_list::begin(place, *window)) return false;
  return take_over(*window);
}
std::vector<uint16_t> on_glass() {
  rgb_bounce_list::service();
  if (!g_on) return g_screen;
  // The next picture, unless nothing moved: then the one before once more, with
  // what changed in its memory.
  if (g_compose(g_frames[g_in_use ^ 1])) { g_in_use ^= 1; g_shown = true; }
  for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) g_panel[on_panel(x, y)] = g_screen[size_t(y) * W + x];
  const p4_dsi_slide::RowFrame& frame = g_frames[g_in_use];
  std::vector<uint16_t> read;
  read.reserve(W * H);
  uint32_t band = 0;
  for (int row = 0; row < PH; ++row) {
    while (band + 1 < frame.count && frame.bands[band].end <= row) ++band;
    for (uint32_t i = 0; i < frame.bands[band].count; ++i) {
      const auto* from = reinterpret_cast<const uint16_t*>(frame.bands[band].pieces[i].base + uintptr_t(row) * PW * 2);
      read.insert(read.end(), from, from + frame.bands[band].pieces[i].bytes / 2);
    }
  }
  std::vector<uint16_t> glass(W * H);
  if (read.size() != glass.size()) return glass;
  for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) glass[size_t(y) * W + x] = read[on_panel(x, y)];
  return glass;
}
`;

let frames = 0;
for (const flipped of [0, 1]) {
  for (const [lies, copies] of [[0, 0], [1, 0], [0, 1], [1, 1]]) {
    const all = runListGlide(root, host, {name: `p4-${lies ? 'lies' : 'stands'}${copies ? '-v3' : ''}${flipped ? '-flipped' : ''}`, engine: p4Engine, files: p4Files,
      sources: ['src/devices/common/p4_list_ring.cpp'], defines: [`PANEL_LIES=${lies}`, `PANEL_FLIPPED=${flipped}`, `PANEL_COPIES=${copies}`]});
    // Whole rows, each one piece, where the panel's are the screen's.
    assert.equal(all.wide_window, lies ? 480 : 464);
    frames += framesOf(all);
  }
  const all = runListGlide(root, host, {name: `rgb${flipped ? '-flipped' : ''}`, engine: rgbEngine, files: rgbFiles,
    sources: ['src/devices/common/rgb_list_ring.cpp'], defines: [`PANEL_FLIPPED=${flipped}`]});
  assert.equal(all.wide_window, 480);
  frames += framesOf(all);
  for (const lies of [0, 1]) {
    const all = runListGlide(root, host, {name: `bounce-${lies ? 'lies' : 'stands'}${flipped ? '-flipped' : ''}`, engine: bounceEngine, files: bounceFiles,
      sources: ['src/devices/common/rgb_bounce_list.cpp'], defines: [`PANEL_LIES=${lies}`, `PANEL_FLIPPED=${flipped}`]});
    assert.equal(all.wide_window, lies ? 480 : 464);
    frames += framesOf(all);
  }
}
console.log(`PASS: ${frames} frames through the drivers' memory, pixel by pixel`);
