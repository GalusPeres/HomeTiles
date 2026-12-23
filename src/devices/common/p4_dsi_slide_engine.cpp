#include "src/devices/common/p4_dsi_slide_engine.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <esp_attr.h>
#include <esp_cache.h>
#include <esp_lcd_mipi_dsi.h>

#include "src/devices/common/p4_dsi_camera_presenter.h"
#include "src/devices/common/p4_dsi_page_slide.h"
#include "src/devices/common/p4_dsi_readout.h"
#include "src/devices/common/p4_dsi_slide_rows.h"
#include "src/devices/page_slide_select.h"

namespace p4_dsi_slide_engine {
namespace {

// What every driver does as the panel ends a picture, for the pictures the
// slide sends itself.
DRAM_ATTR SemaphoreHandle_t g_refresh_done = nullptr;
bool IRAM_ATTR on_refresh_done(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*, void*) {
  p4_dsi_readout::noteRefresh();
  BaseType_t woken = pdFALSE;
  if (g_refresh_done) xSemaphoreGiveFromISR(g_refresh_done, &woken);
  return woken == pdTRUE;
}

// A part of the screen in one color, through the cache into the memory.
bool fill(const Surface& surface, Turn turn, uint16_t* framebuffer, const card_grow::Rect& screen, uint16_t color) {
  if (screen.w <= 0 || screen.h <= 0) return true;
  p4_dsi_slide::Panel panel;
  panel.width = surface.width;
  panel.rows = surface.height;
  panel.flipped = turn.flipped;
  panel.lies = turn.lies;
  const card_grow::Rect at = p4_dsi_slide::panel_rect(panel, screen);
  for (int32_t row = 0; row < at.h; ++row) {
    uint16_t* pixel = framebuffer + static_cast<size_t>(at.y + row) * surface.width + at.x;
    for (int32_t i = 0; i < at.w; ++i) pixel[i] = color;
  }
  const uint16_t* const first = framebuffer + static_cast<size_t>(at.y) * surface.width + at.x;
  const uint16_t* const last = framebuffer + static_cast<size_t>(at.y + at.h - 1) * surface.width + at.x + at.w;
  return esp_cache_msync(const_cast<uint16_t*>(first), static_cast<size_t>(last - first) * sizeof(uint16_t),
                         ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED) == ESP_OK;
}

#if defined(DEVICE_PAGE_SLIDE_ON)
p4_dsi_camera_presenter::Presenter* g_presenter = nullptr;
Turn (*g_turn)() = nullptr;
#endif

void report(uint32_t& pictures, uint32_t& longest_us, uint32_t& late) {
  const p4_dsi_page_slide::Report report = p4_dsi_page_slide::report();
  pictures = report.pictures;
  longest_us = report.longest_us;
  late = report.late;
}

}  // namespace

bool init(const Surface& surface) {
  if (!surface.refresh_done || surface.width <= 0 || surface.height <= 0) return false;
  g_refresh_done = surface.refresh_done;
  p4_dsi_page_slide::Config config;
  config.panel = surface.panel;
  config.framebuffers[0] = surface.framebuffers[0];
  config.framebuffers[1] = surface.framebuffers[1];
  config.row_bytes = static_cast<uint32_t>(surface.width) * sizeof(uint16_t);
  config.frame_bytes = static_cast<size_t>(surface.height) * config.row_bytes;
  config.refresh_done = on_refresh_done;
  config.device_name = surface.name ? surface.name : "P4";
  return p4_dsi_page_slide::init(config);
}

bool ready(PageWay way, Turn turn) { return p4_dsi_page_slide::ready(way, turn.lies); }

bool begin(const Surface& surface, Turn turn, PageWay way, int32_t wanted_head, int32_t strip, uint16_t background, uint16_t edge,
           uint16_t* incoming, uint16_t* shown) {
  const int32_t ui_w = turn.lies ? surface.width : surface.height;
  const int32_t ui_h = turn.lies ? surface.height : surface.width;
  // Where the rows are the screen's columns, pieces are whole words of four
  // pixels: the rest of the head belongs to the empty gap under it.
  const int32_t head = turn.lies ? wanted_head : wanted_head / p4_dsi_slide::kStep * p4_dsi_slide::kStep;
  if (!incoming || !shown || strip < 0 || strip > ui_w || head < 0 || strip + head > ui_h) return false;
  // From below or above the new page lies still: its lower rim comes first, or
  // the one right under the head.
  card_grow::Rect first{0, 0, ui_w, strip};
  switch (way) {
    case PageWay::FromRight: first = {0, 0, strip, ui_h}; break;
    case PageWay::FromLeft: first = {ui_w - strip, 0, strip, ui_h}; break;
    case PageWay::FromBelow: first.y = ui_h - strip; break;
    case PageWay::FromAbove: first.y = head; break;
  }
  if (!fill(surface, turn, incoming, first, background)) return false;
  if (way_is_upright(way)) {
    // The rim of the page that goes: its last rows, or its first ones.
    constexpr int32_t kLine = 2;
    if (!fill(surface, turn, shown, {0, way == PageWay::FromBelow ? ui_h - kLine : head, ui_w, kLine}, edge)) return false;
  }
  p4_dsi_page_slide::Start start;
  start.from = shown;
  start.to = incoming;
  start.way = way;
  start.lies = turn.lies;
  start.flipped = turn.flipped;
  start.head = head;
  start.strip = strip;
  return p4_dsi_page_slide::begin(start);
}

void end() { p4_dsi_page_slide::end(); }

display_slide::Engine engine(bool (*ready)(PageWay),
                             bool (*begin)(PageWay, int32_t head, int32_t strip, uint16_t background, uint16_t edge),
                             void (*end)(bool forward), bool (*active)()) {
  return {ready, begin, p4_dsi_page_slide::follow, p4_dsi_page_slide::open, p4_dsi_page_slide::settle,
          p4_dsi_page_slide::settled, end, active, report, p4_dsi_page_slide::service};
}

void start(p4_dsi_camera_presenter::Presenter& presenter, Turn (*turn)()) {
#if defined(DEVICE_PAGE_SLIDE_ON)
  if (!turn || !presenter.initSlides()) return;
  g_presenter = &presenter;
  g_turn = turn;
  display_slide::use(engine([](PageWay way) { return g_presenter->slideReady(way, g_turn()); },
                            [](PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge) {
                              return g_presenter->beginSlide(way, g_turn(), head, strip, background, edge);
                            },
                            [](bool forward) { g_presenter->endSlide(forward); }, [] { return g_presenter->sliding(); }));
#else
  (void)presenter;
  (void)turn;
#endif
}

}  // namespace p4_dsi_slide_engine

#endif  // CONFIG_IDF_TARGET_ESP32P4
