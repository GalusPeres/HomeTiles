#pragma once

#include <stddef.h>
#include <stdint.h>

#include "src/devices/common/p4_dsi_slide_rows.h"
#include "src/ui/navigation/page_way.h"

// What shows of a page before the UI has drawn it, for the panels whose
// pictures are put together by p4_dsi_slide_rows.h: the first `strip` pixels
// that come in are cleared to `background`, and a page that is pushed off the
// new one gets a line of `edge` at its rim. `sync(framebuffer, rect)` hands the
// painted part of the framebuffer over to whatever reads it.
namespace slide_start {

template <typename Sync>
bool paint(const p4_dsi_slide::Panel& panel, PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge,
           uint16_t* incoming, uint16_t* shown, Sync sync) {
  const int32_t ui_w = panel.lies ? panel.width : panel.rows;
  const int32_t ui_h = panel.lies ? panel.rows : panel.width;
  if (!incoming || !shown || strip < 0 || strip > ui_w || head < 0 || strip + head > ui_h) return false;
  const auto fill = [&](uint16_t* framebuffer, const card_grow::Rect& screen, uint16_t color) {
    if (screen.w <= 0 || screen.h <= 0) return true;
    const card_grow::Rect at = p4_dsi_slide::panel_rect(panel, screen);
    for (int32_t row = 0; row < at.h; ++row) {
      uint16_t* pixel = framebuffer + static_cast<size_t>(at.y + row) * panel.width + at.x;
      for (int32_t i = 0; i < at.w; ++i) pixel[i] = color;
    }
    return static_cast<bool>(sync(framebuffer, at));
  };
  // From below or above the new page lies still: its lower rim comes first, or
  // the one right under the head; under one that goes off to the side the rim
  // that one leaves first.
  card_grow::Rect first{0, 0, ui_w, strip};
  switch (way) {
    case PageWay::FromRight:
    case PageWay::OffRight: first = {0, 0, strip, ui_h}; break;
    case PageWay::FromLeft:
    case PageWay::OffLeft: first = {ui_w - strip, 0, strip, ui_h}; break;
    case PageWay::FromBelow: first.y = ui_h - strip; break;
    case PageWay::FromAbove: first.y = head; break;
  }
  if (!fill(incoming, first, background)) return false;
  if (!way_uncovers(way)) return true;
  // The rim of the page that goes: its last rows, its first ones, or a side.
  constexpr int32_t kLine = 2;
  if (!way_is_upright(way)) return fill(shown, {way_goes_left(way) ? ui_w - kLine : 0, head, kLine, ui_h - head}, edge);
  return fill(shown, {0, way == PageWay::FromBelow ? ui_h - kLine : head, ui_w, kLine}, edge);
}

// Where the panel's rows are the screen's columns, pieces are whole words of
// four pixels: the rest of the head belongs to the empty gap under it.
constexpr int32_t head_of(bool lies, int32_t head) { return lies ? head : head / p4_dsi_slide::kStep * p4_dsi_slide::kStep; }

}  // namespace slide_start
