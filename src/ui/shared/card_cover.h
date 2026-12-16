#pragma once

#include <lvgl.h>

// A card on LVGL's top layer hides the screen under it, but LVGL looks for
// what covers an area only inside the active screen (lv_refr.c: the top
// layer is drawn "unconditionally" afterwards). So every opening drew all
// tiles under the card and then the card over them (V2 log 2026-12-09: 77 ms
// for the status card, 46 ms of it the tiles nobody sees; 65 ms for the
// pages' overview).
//
// While a card is shown, an object without any drawing lies on the screen
// under the card's inner area (its rows clear of the rounded corners) and
// answers LVGL's cover check for it: an area wholly inside is drawn from the
// card on. The card is marked in pieces, the inner area apart from the
// shadow's ring around it, so that LVGL sees an area that is wholly inside.
//
// The answer holds only while the card is visible, opaque and still over
// the area; a card that was deleted or hidden without a word covers nothing.
namespace card_cover {

// Tells that something else than the tiles lies under the cards (an open
// popup). The card's pieces each drew the popup under them again and came
// up one after another (user's V2 video 2026-12-16, the status card over
// the Weather popup). Over a popup a card shows without its shadow, and only
// its four corner squares draw what lies under it.
void set_under_probe(bool (*something_under)());
// The card is on screen now (placed: lv_obj_update_layout before): the
// screen under its inner area is left out, the card is marked for drawing.
void shown(lv_obj_t* card);
// The card goes, hidden or deleted: the screen under it is drawn again.
void gone(lv_obj_t* card);
// The card that is on screen now, or none (diagnostics: popup_timing.h).
lv_obj_t* shown_card();

}  // namespace card_cover
