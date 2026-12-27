#include "src/devices/common/p4_dsi_slide_engine.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <esp_attr.h>
#include <esp_cache.h>
#include <esp_lcd_mipi_dsi.h>

#include "src/devices/common/p4_dsi_camera_presenter.h"
#include "src/devices/common/p4_dsi_page_slide.h"
#include "src/devices/common/p4_dsi_readout.h"
#include "src/devices/common/p4_dsi_slide_rows.h"
#include "src/devices/common/p4_list_ring.h"
#include "src/devices/common/slide_start.h"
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

p4_dsi_camera_presenter::Presenter* g_presenter = nullptr;
Turn (*g_turn)() = nullptr;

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
  // A list instead of a page: the second framebuffer is not needed.
  if (const display_slide::ListWindow* window = display_slide::list_window()) {
    p4_list_ring::Place place;
    place.screen = shown;
    place.width = surface.width;
    place.rows = surface.height;
    place.lies = turn.lies;
    place.flipped = turn.flipped;
    return p4_list_ring::begin(place, *window);
  }
  p4_dsi_slide::Panel panel;
  panel.width = surface.width;
  panel.rows = surface.height;
  panel.flipped = turn.flipped;
  panel.lies = turn.lies;
  const int32_t head = slide_start::head_of(turn.lies, wanted_head);
  // Through the cache into the memory the DMA reads.
  const auto sync = [&](const uint16_t* framebuffer, const card_grow::Rect& at) {
    const uint16_t* const first = framebuffer + static_cast<size_t>(at.y) * surface.width + at.x;
    const uint16_t* const last = framebuffer + static_cast<size_t>(at.y + at.h - 1) * surface.width + at.x + at.w;
    return esp_cache_msync(const_cast<uint16_t*>(first), static_cast<size_t>(last - first) * sizeof(uint16_t),
                           ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED) == ESP_OK;
  };
  if (!slide_start::paint(panel, way, head, strip, background, edge, incoming, shown, sync)) return false;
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
          p4_dsi_page_slide::settled, end, active, report,
          [] {
            p4_dsi_page_slide::service();
            p4_list_ring::service();
          },
          p4_dsi_page_slide::still, p4_dsi_page_slide::lists_ready(false) || p4_dsi_page_slide::lists_ready(true)};
}

void start(p4_dsi_camera_presenter::Presenter& presenter, Turn (*turn)()) {
  if (!turn) return;
  g_presenter = &presenter;
  g_turn = turn;
  display_slide::offer([] {
    if (!g_presenter->uiAlone()) return false;
    if (!g_presenter->initSlides()) return true;
    display_slide::use(engine([](PageWay way) { return g_presenter->slideReady(way, g_turn()); },
                              [](PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge) {
                                return g_presenter->beginSlide(way, g_turn(), head, strip, background, edge);
                              },
                              [](bool forward) { g_presenter->endSlide(forward); }, [] { return g_presenter->sliding(); }));
    return true;
  });
}

}  // namespace p4_dsi_slide_engine

#endif  // CONFIG_IDF_TARGET_ESP32P4
