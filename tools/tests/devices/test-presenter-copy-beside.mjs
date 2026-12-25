// The camera's first picture and its full screen without the wait for 2 MB
// (b64): the V2 copied the whole UI into the second framebuffer before a
// stream's first picture (80 of the loop's 100 ms) and into its copy before
// the full screen turned black (60 ms). Now the DMA does both beside the UI
// (p4_frame_copier.h). The real presenter runs here with a panel, a DMA that
// copies a piece at a time while the UI goes on drawing, and a picture engine
// of plain memory. What the panel shows must be what it showed before.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const files = {
  'sdkconfig.h': '#pragma once\n#define CONFIG_IDF_TARGET_ESP32P4 1\n',
  'Arduino.h': `#pragma once
#include <cstdint>
#include <cstring>
#include <string>
struct String : std::string {
  using std::string::string;
  String() = default;
  String(const char* text) : std::string(text) {}
  explicit String(int value) : std::string(std::to_string(value)) {}
  explicit String(unsigned value) : std::string(std::to_string(value)) {}
  explicit String(long value) : std::string(std::to_string(value)) {}
  explicit String(unsigned long value) : std::string(std::to_string(value)) {}
};
struct SerialShim { template <typename... A> void printf(const char*, A...) {} };
inline SerialShim Serial;
inline uint32_t millis() { return 1; }
inline uint32_t micros() { return 1; }
`,
  'esp_cache.h': `#pragma once
#include <cstddef>
constexpr int ESP_OK = 0;
constexpr int ESP_CACHE_MSYNC_FLAG_TYPE_DATA = 1, ESP_CACHE_MSYNC_FLAG_DIR_M2C = 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M = 4, ESP_CACHE_MSYNC_FLAG_INVALIDATE = 8;
int esp_cache_msync(void* start, size_t bytes, int flags);
`,
  'esp_heap_caps.h': `#pragma once
#include <cstddef>
constexpr int MALLOC_CAP_SPIRAM = 1;
void* heap_caps_aligned_alloc(size_t alignment, size_t bytes, int caps);
void heap_caps_free(void* memory);
`,
  'freertos/FreeRTOS.h': '#pragma once\n#include <cstdint>\nusing esp_err_t = int;\nconstexpr int pdTRUE = 1;\nconstexpr uint32_t pdMS_TO_TICKS(uint32_t ms) { return ms; }\n',
  'freertos/semphr.h': '#pragma once\n#include <cstdint>\nstruct Signal { int given = 0; };\nusing SemaphoreHandle_t = Signal*;\nint xSemaphoreTake(SemaphoreHandle_t, uint32_t);\n',
  'freertos/task.h': '#pragma once\n#include <cstdint>\nvoid vTaskDelay(uint32_t);\n',
  'driver/ppa.h': `#pragma once
#include <cstddef>
#include <cstdint>
#include "freertos/semphr.h"
using ppa_client_handle_t = void*;
enum ppa_srm_rotation_angle_t { PPA_SRM_ROTATION_ANGLE_0, PPA_SRM_ROTATION_ANGLE_90, PPA_SRM_ROTATION_ANGLE_180, PPA_SRM_ROTATION_ANGLE_270 };
constexpr int PPA_SRM_COLOR_MODE_RGB565 = 1, PPA_TRANS_MODE_NON_BLOCKING = 1;
struct ppa_srm_oper_config_t {
  struct { const void* buffer; uint32_t pic_w, pic_h, block_w, block_h, block_offset_x, block_offset_y; int srm_cm; } in;
  struct { void* buffer; size_t buffer_size; uint32_t pic_w, pic_h, block_offset_x, block_offset_y; int srm_cm; } out;
  ppa_srm_rotation_angle_t rotation_angle;
  float scale_x, scale_y;
  bool rgb_swap, byte_swap;
  int mode;
  void* user_data;
};
int ppa_do_scale_rotate_mirror(ppa_client_handle_t, const ppa_srm_oper_config_t*);
`,
  'esp_lcd_panel_ops.h': '#pragma once\nusing esp_lcd_panel_handle_t = void*;\nint esp_lcd_panel_draw_bitmap(esp_lcd_panel_handle_t, int, int, int, int, const void*);\n',
  'src/core/hardware/board_hal.h': '#pragma once\nnamespace BoardHAL { void restart(); }\n',
  'src/core/diagnostics/crash_log.h': '#pragma once\n#include <Arduino.h>\nnamespace CrashLog { inline bool appendDisplayPipelineTimeoutReport(const String&) { return true; } }\n',
  'src/core/display/dma2d_arbiter.h': '#pragma once\n#include <cstdint>\nstruct Dma2dArbiterGuard { explicit Dma2dArbiterGuard(uint32_t) {} bool locked() const { return true; } bool detach() { return true; } };\n',
  'src/devices/common/display_slide.h': '#pragma once\nnamespace display_slide { inline bool only_pulled() { return false; } }\n',
  'src/devices/common/p4_dsi_slide_engine.h': `#pragma once
#include <cstdint>
#include <esp_lcd_panel_ops.h>
#include <freertos/semphr.h>
#include "src/devices/common/display_slide.h"
#include "src/ui/navigation/page_way.h"
namespace p4_dsi_slide_engine {
struct Surface { esp_lcd_panel_handle_t panel; uint16_t* framebuffers[2]; int32_t width, height; SemaphoreHandle_t refresh_done; const char* name; };
struct Turn { bool lies = false, flipped = false; };
inline bool init(const Surface&) { return true; }
inline bool ready(PageWay, Turn) { return false; }
inline bool begin(const Surface&, Turn, PageWay, int32_t, int32_t, uint16_t, uint16_t, uint16_t*, uint16_t*) { return false; }
}
`,
  'src/devices/common/p4_dsi_page_slide.h': `#pragma once
#include <cstdint>
#include "src/ui/navigation/card_grow.h"
namespace p4_dsi_page_slide {
struct Start { const uint16_t* from; const uint16_t* to; bool flipped, is_card; card_grow::Card card; };
inline bool active() { return false; }
inline bool cards_ready() { return false; }
inline bool begin_card(const Start&) { return false; }
inline void end() {}
}
`,
  'src/devices/common/p4_dsi_readout.h': `#pragma once
#include <cstdint>
namespace p4_dsi_readout {
inline void setPanelRows(uint32_t) {}
inline void beforeWrite(int32_t, int32_t) {}
inline void afterWrite(int32_t, uint32_t) {}
}
`,
  'src/devices/common/p4_dsi_cpu_rotate.h': `#pragma once
#include <cstdint>
namespace p4_dsi_cpu_rotate {
inline void copy_into(uint16_t* to, int32_t stride, int32_t, int32_t, int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data, bool) {
  for (int32_t row = 0; row < h; ++row) for (int32_t i = 0; i < w; ++i) to[(y + row) * stride + x + i] = data[row * w + i];
}
}
`,
};
const harness = String.raw`
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "src/devices/common/full_frame_paint.h"
#include "src/devices/common/p4_dsi_camera_presenter.h"
#include "src/devices/common/p4_frame_copier.h"
#include "src/core/hardware/board_hal.h"
#include <Arduino.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>

#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); std::fflush(stdout); std::_Exit(1); } } while (0)
constexpr int kW = 32, kH = 64;
alignas(64) uint16_t g_fb[2][kW * kH];
alignas(64) uint16_t g_video[16 * 16];
const void* g_scanned = g_fb[0];
Signal g_refresh, g_done;

int esp_cache_msync(void*, size_t, int) { return ESP_OK; }
int g_blocks = 0;
void* heap_caps_aligned_alloc(size_t, size_t bytes, int) {
  ++g_blocks;
  void* memory = std::malloc(bytes);
  std::memset(memory, 0x5A, bytes);
  return memory;
}
void heap_caps_free(void* memory) { if (memory) { --g_blocks; std::memset(memory, 0x77, 2 * kW * kH); std::free(memory); } }
void vTaskDelay(uint32_t) {}
void BoardHAL::restart() { std::printf("FAILED: restart\n"); std::_Exit(1); }
int xSemaphoreTake(SemaphoreHandle_t signal, uint32_t ticks) {
  if (signal == &g_refresh) return ticks ? pdTRUE : 0;   // the panel's next refresh comes
  if (!signal->given) return 0;
  signal->given = 0;
  return pdTRUE;
}
int esp_lcd_panel_draw_bitmap(esp_lcd_panel_handle_t, int, int, int, int, const void* framebuffer) { g_scanned = framebuffer; return ESP_OK; }
int ppa_do_scale_rotate_mirror(ppa_client_handle_t, const ppa_srm_oper_config_t* oper) {
  const auto* from = static_cast<const uint16_t*>(oper->in.buffer);
  auto* to = static_cast<uint16_t*>(oper->out.buffer);
  CHECK(to != g_scanned);   // never into the picture on show
  for (uint32_t y = 0; y < oper->in.block_h; ++y) {
    for (uint32_t x = 0; x < oper->in.block_w; ++x) to[(oper->out.block_offset_y + y) * oper->out.pic_w + oper->out.block_offset_x + x] = from[y * oper->in.pic_w + x];
  }
  g_done.given = 1;
  return ESP_OK;
}

// The DMA: a piece with every step().
namespace p4_frame_copier {
Job g_job; uint32_t g_at = 0; bool g_running = false; int g_started = 0; bool g_refuses = false, g_hangs = false; uint32_t g_pace_asked = 99;
void step(uint32_t bytes) {
  if (!g_running || g_hangs) return;
  for (; bytes && g_at < g_job.bytes; --bytes, ++g_at) g_job.to[g_at] = g_job.from[g_at];
  if (g_at == g_job.bytes) g_running = false;
}
bool init() { return !g_refuses; }
bool start(const Job* jobs, uint32_t count, uint32_t pace) {
  if (g_running || count != 1) return false;
  CHECK(jobs[0].to != g_scanned);
  g_job = jobs[0]; g_at = 0; g_running = true; ++g_started; g_pace_asked = pace;
  return true;
}
bool wait(uint32_t) { step(~0u); return !g_running; }
void cancel() { g_running = false; }
}
using p4_frame_copier::step;

p4_dsi_camera_presenter::Presenter presenter;
p4_dsi_camera_presenter::PpaRuntime runtime{&runtime, &g_done, true, false, false, nullptr, nullptr};
std::vector<uint16_t> ui(kW * kH);   // what the UI drew
void draw(int x, int y, int w, int h, uint16_t color) {
  std::vector<uint16_t> data(w * h, color);
  CHECK(presenter.drawUpright(x, y, w, h, data.data(), 0));
  for (int row = 0; row < h; ++row) for (int i = 0; i < w; ++i) ui[(y + row) * kW + x + i] = color;
}
void fresh() {
  p4_frame_copier::cancel();
  presenter = p4_dsi_camera_presenter::Presenter();
  std::memset(g_fb, 0, sizeof(g_fb));
  std::memset(g_fb[1], 0x33, sizeof(g_fb[1]));
  std::fill(ui.begin(), ui.end(), 0);
  g_scanned = g_fb[0];
  CHECK(presenter.init({kW, kH, p4_dsi_camera_presenter::Transform::Native0Or180, 50, 50, "test"}, g_fb, &g_refresh, g_fb[0], g_fb[1]));
  for (int y = 0; y < kH; ++y) draw(0, y, kW, 1, static_cast<uint16_t>(0x1000 + y));
}
bool shows(bool with_video) {
  const auto* seen = static_cast<const uint16_t*>(g_scanned);
  for (int y = 0; y < kH; ++y) for (int x = 0; x < kW; ++x) {
    const bool in = with_video && x >= 8 && x < 24 && y >= 24 && y < 40;
    if (seen[y * kW + x] != (in ? g_video[(y - 24) * 16 + x - 8] : ui[y * kW + x])) return false;
  }
  return true;
}
bool black() { for (int i = 0; i < kW * kH; ++i) if (static_cast<const uint16_t*>(g_scanned)[i]) return false; return true; }
bool present(uint16_t color) {
  for (auto& pixel : g_video) pixel = color;
  return presenter.present(8, 24, 16, 16, 16, g_video, sizeof(g_video), false, 0, runtime);
}

int main() {
  using namespace p4_frame_copier;
  for (const int how : {0, 1, 2, 3}) {   // the DMA; refused; hangs; no prepare() at all
    g_refuses = how == 1; g_hangs = how == 2;
    fresh();
    const int before = g_started;
    if (how != 3) p4_dsi_camera_presenter::prepareStream();
    CHECK(g_started == before + (how == 0 || how == 2));
    CHECK(shows(false));
    step(1000);                          // half way: the UI draws on, before and behind it
    draw(2, 3, 5, 4, 0xAAAA);
    draw(20, 50, 8, 9, 0xBBBB);
    CHECK(shows(false));
    step(700);
    draw(0, 30, 6, 2, 0xCCCC);
    CHECK(present(0x7777) && shows(true));
    draw(30, 0, 2, 60, 0xDDDD);
    CHECK(present(0x6666) && shows(true));
    presenter.end();
    for (int y = 24; y < 40; ++y) draw(8, y, 16, 1, 0x1111);
    CHECK(shows(false));

    // The full screen: black at once, the UI kept meanwhile and back as it was.
    CHECK(presenter.beginFullFrames());
    CHECK(black());
    if (how == 0) CHECK(g_running && g_pace_asked == kGentle);
    size_t bytes = 0;
    uint16_t* frame = presenter.acquireFullFrame(bytes);
    CHECK(frame && frame != g_scanned && bytes == sizeof(g_fb[0]) && !(how == 0 && g_running));
    for (int i = 0; i < kW * kH; ++i) frame[i] = 0x4242;
    CHECK(presenter.submitFullFrame() && static_cast<const uint16_t*>(g_scanned)[7] == 0x4242);
    frame = presenter.acquireFullFrame(bytes);
    for (int i = 0; i < kW * kH; ++i) frame[i] = 0x4343;
    CHECK(presenter.submitFullFrame());
    presenter.endFullFrames();
    CHECK(shows(false) && g_blocks == 0);
    // And the popup's stream again.
    if (how != 3) p4_dsi_camera_presenter::prepareStream();
    CHECK(present(0x5555) && shows(true));
    presenter.end();
    CHECK(!g_running);
  }
  g_refuses = g_hangs = false;

  // The UI stays until the first full frame (b68), and the full screen's last one
  // until the popup's first picture is in the UI: one swap each, nothing black,
  // the 2 MB copied beside.
  for (const int how : {0, 1, 2, 3}) {   // the DMA; refused; hangs; not readied
    g_refuses = how == 1; g_hangs = how == 2;
    fresh();
    using full_frame_paint::g_paint;
    const void* before = g_scanned;
    full_frame_paint::g_keep = true;
    CHECK(presenter.beginFullFrames());
    full_frame_paint::g_keep = false;
    CHECK(g_scanned == before && shows(false));
    step(500);
    CHECK(g_scanned == before && shows(false));
    size_t bytes = 0;
    uint16_t* frame = presenter.acquireFullFrame(bytes);
    CHECK(frame && frame != g_scanned && !g_running && shows(false));
    for (int i = 0; i < kW * kH; ++i) frame[i] = 0x4242;
    CHECK(presenter.submitFullFrame());
    frame = presenter.acquireFullFrame(bytes);
    for (int i = 0; i < kW * kH; ++i) frame[i] = 0x4343;
    CHECK(presenter.submitFullFrame() && frame == g_scanned);
    before = g_scanned;
    if (how != 3) p4_dsi_camera_presenter::readyUi();
    CHECK(g_running == (how == 0 || how == 2));
    step(700);
    // Still there, for the panel and for the caller who may fit it.
    CHECK(g_scanned == before);
    for (int i = 0; i < kW * kH; ++i) CHECK(frame[i] == 0x4343);
    static const void* on_screen;
    on_screen = g_scanned;
    for (auto& pixel : g_video) pixel = 0x2468;
    g_paint = [](uint16_t* pixels, void*) {
      if (pixels == g_scanned || g_scanned != on_screen || g_running) std::abort();
      for (int y = 24; y < 40; ++y) for (int x = 8; x < 24; ++x) pixels[y * kW + x] = 0x2468;
    };
    presenter.endFullFrames();
    g_paint = nullptr;
    CHECK(g_scanned != on_screen && shows(true) && g_blocks == 0);
    // The popup's stream goes on from it.
    p4_dsi_camera_presenter::prepareStream();
    CHECK(shows(true));
    CHECK(present(0x5555) && shows(true));
    presenter.end();
    CHECK(!g_running);
  }
  g_refuses = g_hangs = false;
  // Back before a frame came.
  fresh();
  full_frame_paint::g_keep = true;
  CHECK(presenter.beginFullFrames());
  full_frame_paint::g_keep = false;
  p4_dsi_camera_presenter::readyUi();
  presenter.endFullFrames();
  CHECK(shows(false) && g_blocks == 0 && !g_running);

  // Left before a frame came: the UI, whole, though its copy was not done.
  fresh();
  CHECK(presenter.beginFullFrames() && black() && g_running);
  presenter.endFullFrames();
  CHECK(shows(false) && g_blocks == 0);

  // Stopped before its first picture: nothing is written any more, and a page
  // drawn out of sight has its framebuffer.
  fresh();
  p4_dsi_camera_presenter::prepareStream();
  CHECK(g_running && !presenter.beginHiddenUi());
  presenter.end();
  CHECK(!g_running && presenter.beginHiddenUi());
  // While that page is drawn no stream takes it away.
  p4_dsi_camera_presenter::prepareStream();
  CHECK(!g_running && presenter.hiddenUi());
  for (int y = 0; y < kH; ++y) draw(0, y, kW, 1, static_cast<uint16_t>(0x2000 + y));
  CHECK(presenter.showHiddenUi() && shows(false));
  std::printf("OK\n");
}
`;
const ran = compileAndRun({label: 'The UI copied beside the camera', harness, files, sources: ['src/devices/common/p4_dsi_camera_presenter.cpp']});
if (ran !== null) assert.match(ran, /^OK$/m);
console.log('The UI copied beside the camera, the panel shows the same: PASS');
