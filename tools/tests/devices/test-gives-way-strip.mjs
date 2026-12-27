// The first and the last page give way like a rubber band, and a strip of the
// other framebuffer shows beside them. In b45 the UI drew into that one
// meanwhile: the weather tile under the finger lit up at the left of the
// screen, and so did a graph that got a new value (user 2026-12-24, 4B; both
// lie at the right rim). The real drivers' functions run here, the strip has
// to stay empty and what is drawn has to move with the page. A page that
// comes in is still drawn out of sight.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = (file) => readRepoFile(file).replace(/\r\n?/g, '\n');
const take = (source, name, methods) => methods.map((method) => {
  const at = source.indexOf(`${name}::${method}(`);
  assert.ok(at > 0, method);
  return source.slice(source.lastIndexOf('\n', at) + 1, source.indexOf('\n}\n', at) + 3);
}).join('\n');
const b4 = take(read('src/devices/waveshare_4b/dsi_display.cpp'), 'DsiDisplay',
  ['beginHiddenFrame', 'showHiddenFrame', 'slideSurface', 'slideReady', 'beginSlide', 'endSlide']);
const shared = take(read('src/devices/common/p4_dsi_camera_presenter.cpp'), 'Presenter',
  ['beginHiddenUi', 'showHiddenUi', 'slideSurface', 'slideReady', 'beginSlide', 'endSlide']);

const out = compileAndRun({
  label: 'strip beside a page that gives way',
  files: {
    'sdkconfig.h': '#pragma once\n#define CONFIG_IDF_TARGET_ESP32P4 1\n',
    'esp_attr.h': '#pragma once\n#define DRAM_ATTR\n#define IRAM_ATTR\n',
    'esp_cache.h': '#pragma once\n#include <cstddef>\n#define ESP_OK 0\n#define ESP_CACHE_MSYNC_FLAG_DIR_C2M 1\n#define ESP_CACHE_MSYNC_FLAG_UNALIGNED 2\ninline int esp_cache_msync(void*, size_t, int) { return 0; }\n',
    'esp_lcd_mipi_dsi.h': '#pragma once\nstruct esp_lcd_dpi_panel_event_data_t {};\n',
    'esp_lcd_panel_ops.h': '#pragma once\nusing esp_lcd_panel_handle_t = void*;\n',
    'freertos/FreeRTOS.h': '#pragma once\nusing BaseType_t = int;\n#define pdFALSE 0\n#define pdTRUE 1\n#define pdMS_TO_TICKS(ms) (ms)\n',
    'freertos/semphr.h': '#pragma once\nusing SemaphoreHandle_t = void*;\ninline void xSemaphoreGiveFromISR(SemaphoreHandle_t, int*) {}\ninline int xSemaphoreTake(SemaphoreHandle_t, int) { return 0; }\n',
    'src/devices/common/p4_dsi_readout.h': '#pragma once\nnamespace p4_dsi_readout { inline void noteRefresh() {} }\n',
    'src/devices/device_select.h': '#pragma once\n',
    'src/devices/common/p4_dsi_camera_presenter.h': '#pragma once\n#include "src/devices/common/p4_dsi_slide_engine.h"\nnamespace p4_dsi_camera_presenter { class Presenter { public: bool uiAlone() const { return true; } bool initSlides() { return false; } bool slideReady(PageWay, p4_dsi_slide_engine::Turn) const { return false; } bool beginSlide(PageWay, p4_dsi_slide_engine::Turn, int32_t, int32_t, uint16_t, uint16_t) { return false; } void endSlide(bool) {} bool sliding() const { return false; } }; }\n',
  },
  sources: ['src/devices/common/p4_dsi_slide_engine.cpp'],
  harness: String.raw`
#include <cstdio>
#include <cstring>
#include <vector>
#include "src/devices/common/display_slide.h"
#include "src/devices/common/p4_dsi_page_slide.h"
#include "src/devices/common/p4_dsi_slide_engine.h"
#include "src/devices/common/p4_dsi_slide_rows.h"
#include "esp_cache.h"
using esp_err_t = int;
struct { template <typename... A> void println(A...) {} template <typename... A> void printf(const char*, A...) {} } Serial;
inline const char* esp_err_to_name(int) { return ""; }
constexpr int kRefreshTimeoutMs = 50, kW = 80, kH = 128;
constexpr uint16_t kStale = 0xDEAD, kGround = 0x1111, kLit = 0x7777;
uint16_t* g_panel_reads = nullptr;
int esp_lcd_panel_draw_bitmap(void*, int, int, int, int, void* framebuffer) { g_panel_reads = static_cast<uint16_t*>(framebuffer); return ESP_OK; }
p4_dsi_page_slide::Start g_start;
bool g_running = false;
namespace p4_dsi_page_slide {
bool init(const Config&) { return true; }
bool ready(PageWay, bool) { return true; }
bool begin(const Start& start) { g_start = start; g_running = true; return true; }
void open() {} void follow(int32_t, uint32_t, bool) {} void settle(bool, int32_t) {} bool settled() { return true; }
void end() { g_running = false; } void service() {} bool still() { return false; } Report report() { return {}; }
bool lists_ready(bool) { return true; }
}
// A list that scrolls has a test of its own (test-list-ring-lvgl.mjs).
namespace p4_list_ring { struct Place; bool begin(const Place&, const display_slide::ListWindow&) { return false; } void service() {} }
// The Waveshare 4B's driver.
struct DsiDisplay {
  void* panel_ = this; uint16_t* framebuffers_[2] = {}; uint8_t shown_ = 0; bool hidden_ = false, swap_pending_ = false, sliding_ = false;
  void* refresh_done_ = this; uint16_t* _framebuffer = nullptr; int16_t _fb_width = kW, _fb_height = kH; uint8_t _rotation = 0;
  bool beginHiddenFrame(); bool showHiddenFrame(); p4_dsi_slide_engine::Surface slideSurface() const; bool slideReady(PageWay) const;
  bool beginSlide(PageWay, int32_t, int32_t, uint16_t, uint16_t); void endSlide(bool);
  void set(uint16_t* a, uint16_t* b) { framebuffers_[0] = a; framebuffers_[1] = b; _framebuffer = a; }
  uint16_t* ui() { return _framebuffer; }
  void turn(uint8_t quarter) { _rotation = quarter; }
  bool begin(PageWay way) { return beginSlide(way, 8, 24, kGround, 0); }
  bool frame() { return beginHiddenFrame(); }
};
${b4}
// The shared layer of all other P4 boards.
struct Presenter {
  struct { int32_t panel_width = kW, panel_height = kH; const char* device_name = "t"; } config_;
  void* panel_ = this; void* refresh_done_ = this; uint16_t* framebuffers_[2] = {}; uint8_t active_index_ = 0;
  bool ready_ = true, double_buffer_active_ = false, full_frames_ = false, hidden_ui_ = false, sliding_ = false, refresh_pending_ = false;
  struct { bool active = false, drawn = false; } card_; p4_dsi_slide_engine::Turn turn_;
  bool beginHiddenUi(); bool showHiddenUi(); p4_dsi_slide_engine::Surface slideSurface() const; bool slideReady(PageWay, p4_dsi_slide_engine::Turn) const;
  bool beginSlide(PageWay, p4_dsi_slide_engine::Turn, int32_t, int32_t, uint16_t, uint16_t); void endSlide(bool);
  uint16_t* activeFramebuffer() const { return framebuffers_[active_index_]; } uint16_t* inactiveFramebuffer() const { return framebuffers_[active_index_ ^ 1U]; }
  void finishPendingSwap() {} void drainRefreshSignal() const {} void waitCard() {} size_t framebufferBytes() const { return kW * kH * 2; }
  bool syncCache(const void*, size_t, bool) const { return true; }
  void set(uint16_t* a, uint16_t* b) { framebuffers_[0] = a; framebuffers_[1] = b; }
  uint16_t* ui() { return activeFramebuffer(); }
  void turn(uint8_t quarter) { turn_ = p4_dsi_slide_engine::turn_of(quarter); }
  bool begin(PageWay way) { return beginSlide(way, turn_, 8, 24, kGround, 0); }
  bool frame() { return beginHiddenUi(); }
};
${shared}
template <typename Driver> int check(const char* name) {
  for (uint8_t quarter = 0; quarter < 4; ++quarter) for (PageWay way : {PageWay::FromLeft, PageWay::FromRight}) for (int ends = 0; ends < 3; ++ends) {
    std::vector<uint16_t> a(kW * kH), b(kW * kH, kStale);
    Driver driver; driver.set(a.data(), b.data()); driver.turn(quarter); g_panel_reads = a.data();
    const auto turn = p4_dsi_slide_engine::turn_of(quarter);
    p4_dsi_slide::Panel panel; panel.width = kW; panel.rows = kH; panel.lies = turn.lies; panel.flipped = turn.flipped;
    const int W = turn.lies ? kW : kH, H = turn.lies ? kH : kW;
    const auto at = [&](int x, int y) { const auto r = p4_dsi_slide::panel_rect(panel, {x, y, 1, 1}); return r.y * kW + r.x; };
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) a[at(x, y)] = static_cast<uint16_t>(0x8000 | (y * W + x));
    if (!display_slide::begin(way, 8, 24, kGround, 0, true) && !driver.begin(way)) { std::printf("%s: refused\n", name); return 1; }
    // Tiles at both rims light up under the finger.
    const auto lit = [&](int x, int y) { return y >= 20 && y < 60 && (x < 30 || x >= W - 30); };
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) if (lit(x, y)) driver.ui()[at(x, y)] = kLit;
    panel.head = g_start.head;
    for (int moved = 0; moved <= 24; moved += 4) {
      static p4_dsi_slide::RowFrame frame;
      p4_dsi_slide::compose_rows(frame, panel, way, moved, g_start.from, g_start.to, g_start.from, p4_dsi_slide::Moving());
      std::vector<uint16_t> picture; uint32_t band = 0;
      for (int row = 0; row < kH; ++row) {
        while (row >= frame.bands[band].end) ++band;
        for (uint32_t i = 0; i < frame.bands[band].count; ++i) {
          const auto& piece = frame.bands[band].pieces[i];
          const auto* from = reinterpret_cast<const uint16_t*>(piece.base + static_cast<uintptr_t>(row) * kW * 2);
          picture.insert(picture.end(), from, from + piece.bytes / 2);
        }
      }
      for (int y = 8; y < H; ++y) for (int x = 0; x < W; ++x) {
        const int sx = way == PageWay::FromLeft ? x - moved : x + moved;
        const uint16_t want = sx < 0 || sx >= W ? kGround : lit(sx, y) ? kLit : static_cast<uint16_t>(0x8000 | (y * W + sx));
        if (picture[at(x, y)] != want) { std::printf("%s, turn %d, moved %d: %04x at %d,%d instead of %04x\n", name, quarter, moved, picture[at(x, y)], x, y, want); return 1; }
      }
    }
    // Let go; a camera takes over; a popup is drawn out of sight.
    if (ends == 0) driver.endSlide(false);
    else if (ends == 1) driver.endSlide(true);
    else if (!driver.frame() || g_running || driver.ui() == g_panel_reads) { std::printf("%s: a hidden frame during the pull\n", name); return 1; }
    if (g_running || g_panel_reads != a.data() || (ends < 2 && driver.ui() != a.data())) { std::printf("%s: the page on show did not stay\n", name); return 1; }
    if (ends == 2) continue;
    // A page that comes in is drawn where nobody sees it, and stays.
    display_slide::begin(way, 8, 24, kGround, 0, false);
    if (!driver.begin(way) || driver.ui() == g_panel_reads) { std::printf("%s: a new page in sight\n", name); return 1; }
    driver.endSlide(true);
    if (g_panel_reads != b.data() || driver.ui() != b.data()) { std::printf("%s: the new page did not stay\n", name); return 1; }
  }
  return 0;
}
int main() {
  if (check<DsiDisplay>("Waveshare 4B") || check<Presenter>("shared P4 layer")) return 1;
  std::puts("OK");
}
`,
});
if (out === null) process.exit(0);
assert.equal(out.trim(), 'OK');
console.log('Rubber band: the strip beside the page stays empty, a tile that lights up moves along, in every turn');
