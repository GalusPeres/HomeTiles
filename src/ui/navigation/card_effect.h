#pragma once

#include <lvgl.h>
#include <stdint.h>

#include "src/devices/page_slide_select.h"
#include "src/ui/navigation/card_grow.h"

// Popups, Settings and the head's two cards open and close with a very short
// movement (user 2026-12-23: a popup grows out of its middle, the cards out of
// their corner; "es muss wirklich schnell gehen"). LVGL knows nothing of it:
// the card is shown or hidden at once as before, but its frame is drawn out of
// sight, and the panel then goes from the screen without it to the one with it
// by itself, over one or two pictures with a part of the card (card_grow.h). On
// a board that cannot do that nothing changes.
//
// Loop task only.
namespace card_effect {

#if defined(DEVICE_PAGE_SLIDE)

// The card at `area` was just shown, or is just going; `around`: how far its
// shadow reaches, `rounding`: of its corners. Before LVGL draws it.
void opening(const lv_area_t& area, int32_t around, int32_t rounding, card_grow::From from);
void closing(const lv_area_t& area, int32_t around, int32_t rounding, card_grow::From from);
// A piece of the frame is about to reach the framebuffer, and the last one did
// (display_manager.cpp).
void before_write(const lv_area_t& area);
void drawn();
// Once per loop pass: ends a movement that arrived.
void service();
// The end at once: something else needs the panel.
void finish();

#else

inline void opening(const lv_area_t&, int32_t, int32_t, card_grow::From) {}
inline void closing(const lv_area_t&, int32_t, int32_t, card_grow::From) {}
inline void before_write(const lv_area_t&) {}
inline void drawn() {}
inline void service() {}
inline void finish() {}

#endif

// The same for an object: its place, its shadow and its corners.
inline void opening(lv_obj_t* card, card_grow::From from) {
#if defined(DEVICE_PAGE_SLIDE)
  if (!card) return;
  lv_area_t area;
  lv_obj_get_coords(card, &area);
  opening(area, lv_obj_calculate_ext_draw_size(card, LV_PART_MAIN) + 1, lv_obj_get_style_radius(card, LV_PART_MAIN), from);
#else
  (void)card;
  (void)from;
#endif
}
inline void closing(lv_obj_t* card, card_grow::From from) {
#if defined(DEVICE_PAGE_SLIDE)
  if (!card) return;
  lv_area_t area;
  lv_obj_get_coords(card, &area);
  closing(area, lv_obj_calculate_ext_draw_size(card, LV_PART_MAIN) + 1, lv_obj_get_style_radius(card, LV_PART_MAIN), from);
#else
  (void)card;
  (void)from;
#endif
}

}  // namespace card_effect
