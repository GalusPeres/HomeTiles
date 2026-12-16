#include "src/ui/shared/card_cover.h"

#include <lvgl_private.h>

namespace card_cover {
namespace {

// The status card and the pages' overview; a third card finds no slot and
// is drawn as before.
constexpr int kSlots = 2;
struct Slot {
  lv_obj_t* card;
  lv_obj_t* cover;
  // Over a popup: the rows of the rounded corners between the corners, so
  // only the four corner squares draw what lies under the card.
  lv_obj_t* strips[2];
  // The card's shadow while it is taken away over a popup.
  bool shadow_hidden;
  lv_opa_t shadow_opa;
};
Slot g_slots[kSlots] = {};
bool (*g_something_under)() = nullptr;

Slot* slot_of(lv_obj_t* card) {
  for (Slot& slot : g_slots) {
    if (slot.card == card) return &slot;
  }
  return nullptr;
}

bool inside(const lv_area_t& area, const lv_area_t& holder) {
  return area.x1 >= holder.x1 && area.y1 >= holder.y1 && area.x2 <= holder.x2 && area.y2 <= holder.y2;
}

// The card's rows clear of its rounded corners: opaque from edge to edge.
bool inner_area(lv_obj_t* card, lv_area_t* out) {
  lv_obj_get_coords(card, out);
  const int32_t height = lv_area_get_height(out);
  int32_t radius = lv_obj_get_style_radius(card, LV_PART_MAIN);
  if (radius > height / 2) radius = height / 2;
  out->y1 += radius;
  out->y2 -= radius;
  return out->y2 > out->y1 && out->x2 > out->x1;
}

void cover_event(lv_event_t* event) {
  lv_obj_t* cover = static_cast<lv_obj_t*>(lv_event_get_current_target(event));
  Slot* slot = static_cast<Slot*>(lv_event_get_user_data(event));
  const lv_event_code_t code = lv_event_get_code(event);
  const bool strip = slot && (slot->strips[0] == cover || slot->strips[1] == cover);
  if (code == LV_EVENT_DELETE) {
    if (slot && slot->cover == cover) slot->cover = nullptr;
    if (slot && slot->strips[0] == cover) slot->strips[0] = nullptr;
    if (slot && slot->strips[1] == cover) slot->strips[1] = nullptr;
    return;
  }
  if (code != LV_EVENT_COVER_CHECK || !slot || (slot->cover != cover && !strip) || !slot->card) return;
  lv_cover_check_info_t* info = static_cast<lv_cover_check_info_t*>(lv_event_get_param(event));
  if (!info || info->res == LV_COVER_RES_MASKED) return;
  // Only while the card really hides the area.
  lv_obj_t* card = slot->card;
  lv_area_t inner;
  lv_area_t own;
  lv_obj_get_coords(cover, &own);
  bool hides = lv_obj_is_visible(card) && inner_area(card, &inner);
  if (hides && strip) {
    // Between the corners of the card's first or last rows.
    lv_area_t whole;
    lv_obj_get_coords(card, &whole);
    const int32_t radius = inner.y1 - whole.y1;
    hides = inside(own, whole) && own.x1 >= whole.x1 + radius && own.x2 <= whole.x2 - radius;
  } else if (hides) {
    hides = inside(own, inner);
  }
  if (!hides ||
      lv_obj_get_style_bg_opa(card, LV_PART_MAIN) < LV_OPA_MAX || lv_obj_get_style_opa(card, LV_PART_MAIN) < LV_OPA_MAX) {
    return;
  }
  if (inside(*info->area, own)) info->res = LV_COVER_RES_COVER;
}

// The cover goes with its card; its area is marked by the delete, so the
// screen under the card is drawn again.
void release(Slot* slot) {
  lv_obj_t* covers[] = {slot->cover, slot->strips[0], slot->strips[1]};
  slot->cover = nullptr;
  slot->strips[0] = nullptr;
  slot->strips[1] = nullptr;
  slot->card = nullptr;
  slot->shadow_hidden = false;
  for (lv_obj_t* cover : covers) {
    if (cover) lv_obj_delete(cover);
  }
}

// An object without any drawing on the screen at `area`; the caller builds
// it while nothing is marked.
lv_obj_t* make_cover(lv_obj_t* screen, const lv_area_t& area, Slot* slot) {
  lv_obj_t* cover = lv_obj_create(screen);
  lv_obj_remove_style_all(cover);
  lv_obj_remove_flag(cover, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
  lv_obj_add_flag(cover, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_IGNORE_LAYOUT));
  lv_obj_set_size(cover, lv_area_get_width(&area), lv_area_get_height(&area));
  lv_obj_set_pos(cover, area.x1, area.y1);
  lv_obj_update_layout(cover);
  // A screen with a padding or a scroll offset: moved by what is missing.
  lv_area_t placed;
  lv_obj_get_coords(cover, &placed);
  if (placed.x1 != area.x1 || placed.y1 != area.y1) {
    lv_obj_set_pos(cover, area.x1 + (area.x1 - placed.x1), area.y1 + (area.y1 - placed.y1));
    lv_obj_update_layout(cover);
  }
  lv_obj_add_event_cb(cover, cover_event, LV_EVENT_COVER_CHECK, slot);
  lv_obj_add_event_cb(cover, cover_event, LV_EVENT_DELETE, slot);
  return cover;
}

void card_event(lv_event_t* event) {
  if (lv_event_get_code(event) != LV_EVENT_DELETE) return;
  // Deleted without a word: its own callbacks go with it.
  if (Slot* slot = slot_of(static_cast<lv_obj_t*>(lv_event_get_current_target(event)))) release(slot);
}

// The inner area and the ring around it (the shadow) as areas that do not
// touch: LVGL joins only invalid areas that lie on each other.
void mark(lv_obj_t* card, const lv_area_t& inner) {
  lv_area_t outer;
  lv_obj_get_coords(card, &outer);
  const int32_t more = lv_obj_calculate_ext_draw_size(card, LV_PART_MAIN) + 1;
  lv_area_increase(&outer, more, more);
  // What was marked before and lies wholly under the card (the pressed head
  // button going back to rest) is part of the pieces below. Left as its own
  // area it is drawn first: a box of the card ahead of the card (S3 video
  // 2026-12-09). It leaves the list. Only flagged as joined (b718) it stayed
  // in it, and LVGL drops a new area that lies inside a listed one without
  // looking at the flag: a card built again in place, the Status card
  // changing to its Timer tab, marked the old card, then no piece at all, and
  // nothing was drawn.
  lv_display_t* display = lv_obj_get_display(card);
  if (display && lv_obj_is_visible(card) && lv_display_is_invalidation_enabled(display)) {
    uint32_t kept = 0;
    for (uint32_t i = 0; i < display->inv_p; ++i) {
      if (inside(display->inv_areas[i], outer)) continue;
      display->inv_areas[kept] = display->inv_areas[i];
      display->inv_area_joined[kept] = display->inv_area_joined[i];
      ++kept;
    }
    display->inv_p = kept;
  }
  // From the top down, the order the panel shows them in.
  const lv_area_t pieces[] = {
      {outer.x1, outer.y1, outer.x2, inner.y1 - 1},
      inner,
      {outer.x1, inner.y2 + 1, outer.x2, outer.y2},
      {outer.x1, inner.y1, inner.x1 - 1, inner.y2},
      {inner.x2 + 1, inner.y1, outer.x2, inner.y2},
  };
  for (const lv_area_t& piece : pieces) {
    if (piece.x2 >= piece.x1 && piece.y2 >= piece.y1) lv_obj_invalidate_area(card, &piece);
  }
}

// Over a popup (user 2026-12-16: "nicht erneut zeichnen, diese Quickmenues
// muessen schnell sein"): the card has no shadow there, and its pieces are
// its middle rows, the first and last rows between the corners and the four
// corner squares. Only the squares draw the popup under the card.
void mark_over(lv_obj_t* card, const lv_area_t& inner, const lv_area_t strips[2]) {
  lv_area_t whole;
  lv_obj_get_coords(card, &whole);
  lv_display_t* display = lv_obj_get_display(card);
  if (display && lv_obj_is_visible(card) && lv_display_is_invalidation_enabled(display)) {
    uint32_t kept = 0;
    for (uint32_t i = 0; i < display->inv_p; ++i) {
      if (inside(display->inv_areas[i], whole)) continue;
      display->inv_areas[kept] = display->inv_areas[i];
      display->inv_area_joined[kept] = display->inv_area_joined[i];
      ++kept;
    }
    display->inv_p = kept;
  }
  const lv_area_t pieces[] = {
      strips[0],
      {whole.x1, whole.y1, strips[0].x1 - 1, inner.y1 - 1},
      {strips[0].x2 + 1, whole.y1, whole.x2, inner.y1 - 1},
      inner,
      strips[1],
      {whole.x1, inner.y2 + 1, strips[1].x1 - 1, whole.y2},
      {strips[1].x2 + 1, inner.y2 + 1, whole.x2, whole.y2},
  };
  for (const lv_area_t& piece : pieces) {
    if (piece.x2 >= piece.x1 && piece.y2 >= piece.y1) lv_obj_invalidate_area(card, &piece);
  }
}

}  // namespace

void set_under_probe(bool (*something_under)()) { g_something_under = something_under; }

void shown(lv_obj_t* card) {
  if (!card) return;
  lv_area_t inner;
  Slot* slot = slot_of(card);
  if (!slot) slot = slot_of(nullptr);
  lv_obj_t* screen = lv_screen_active();
  if (!slot || !screen || !inner_area(card, &inner)) {
    lv_obj_invalidate(card);
    return;
  }
  lv_obj_t** const olds[] = {&slot->cover, &slot->strips[0], &slot->strips[1]};
  for (lv_obj_t** old : olds) {
    if (*old) lv_obj_delete(*old);
    *old = nullptr;
  }
  if (!slot->card) lv_obj_add_event_cb(card, card_event, LV_EVENT_DELETE, nullptr);
  slot->card = card;
  // The shadow's ring would draw the popup under it again: none over a
  // popup, the card's own again over the tiles.
  const bool over = g_something_under && g_something_under();
  if (over && !slot->shadow_hidden) {
    slot->shadow_opa = lv_obj_get_style_shadow_opa(card, LV_PART_MAIN);
    slot->shadow_hidden = true;
  }
  if (slot->shadow_hidden) {
    lv_display_t* shown_on = lv_obj_get_display(card);
    if (shown_on) lv_display_enable_invalidation(shown_on, false);
    lv_obj_set_style_shadow_opa(card, over ? LV_OPA_TRANSP : slot->shadow_opa, 0);
    lv_obj_refresh_ext_draw_size(card);
    if (shown_on) lv_display_enable_invalidation(shown_on, true);
    if (!over) slot->shadow_hidden = false;
  }

  // Built without marking anything: it draws nothing.
  lv_display_t* display = lv_obj_get_display(screen);
  if (display) lv_display_enable_invalidation(display, false);
  slot->cover = make_cover(screen, inner, slot);
  lv_area_t strips[2] = {};
  if (over) {
    lv_area_t whole;
    lv_obj_get_coords(card, &whole);
    const int32_t radius = inner.y1 - whole.y1;
    strips[0] = {whole.x1 + radius, whole.y1, whole.x2 - radius, inner.y1 - 1};
    strips[1] = {whole.x1 + radius, inner.y2 + 1, whole.x2 - radius, whole.y2};
    for (int i = 0; i < 2; ++i) {
      if (strips[i].x2 > strips[i].x1 && strips[i].y2 >= strips[i].y1) slot->strips[i] = make_cover(screen, strips[i], slot);
    }
  }
  if (display) lv_display_enable_invalidation(display, true);
  if (over) {
    mark_over(card, inner, strips);
    return;
  }
  mark(card, inner);
}

lv_obj_t* shown_card() {
  for (const Slot& slot : g_slots) {
    if (slot.card && lv_obj_is_visible(slot.card)) return slot.card;
  }
  return nullptr;
}

void gone(lv_obj_t* card) {
  Slot* slot = card ? slot_of(card) : nullptr;
  if (!slot) return;
  lv_obj_remove_event_cb(card, card_event);
  // Its own shadow again for the next time it shows.
  if (slot->shadow_hidden) {
    lv_display_t* display = lv_obj_get_display(card);
    if (display) lv_display_enable_invalidation(display, false);
    lv_obj_set_style_shadow_opa(card, slot->shadow_opa, 0);
    lv_obj_refresh_ext_draw_size(card);
    if (display) lv_display_enable_invalidation(display, true);
  }
  release(slot);
}

}  // namespace card_cover
