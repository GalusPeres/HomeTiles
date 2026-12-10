#pragma once

#include <lvgl.h>
#include <stdint.h>

#include "src/ui/status/panel_message_contract.h"

// What goes on, in the head (user 2026-12-08, mockup
// build/design-mockups/notifications/interactive.html): one pill that is the
// status card's row without its buttons, for every message and every
// running voice timer. More than one lie as a pile, the next two peeking out
// under the front one, with their count in a red badge at the corner. A tap
// opens the status card (status_menu.h); a drag up or down turns the pile
// like a carousel, and it goes back to its front a few seconds after the
// last touch. While a message is unseen the front pill's icon shakes every
// few seconds. A message is seen once the status card that listed it closes:
// its shake ends, but it stays in the head until it is dismissed on the card
// or goes by itself.
//
// Every cached grid has its own head, so a pile at rest is only its front
// row and two plain pills behind it; the rows of the others are built for
// the one pile under a finger and taken down again when it is back at rest.
// Nothing moves or is drawn while nothing changes. Loop task only.
namespace head_stack {

// The red count badge (the bell's before).
constexpr uint32_t kBadgeRed = 0xE53935;

// The pile in a head: it ends at `right` and, where it fits between
// `nav_end` and `right`, stands in the middle of the screen. `center_y` is
// the head's centre line, `base` the color the head lies on. Returns its
// left edge, or `right` when nothing shows.
int build(lv_obj_t* bar, int right, int nav_end, int center_y, uint32_t base);
// How wide a pile is with `room` between the name and the head's right
// side, the same rule on every panel; 0 when nothing shows.
int width(int room);
// One message's row as the pile shows it in front, alone in `parent` (the
// pill over an open popup, message_banner.h); its height is row_px(), a
// pile's full width full_width().
lv_obj_t* message_row(lv_obj_t* parent, int row_width, const panel_message::Message& message);
int row_px();
int full_width();
// The count at a pile's upper right corner, in `parent` for a pile whose
// right edge is `right` and top `top`: the head's and the pill's over a popup
// (user 2026-12-10: the pill over a popup came without its "1"). It stands
// badge_overhang() past that corner to the right and above.
lv_obj_t* count_badge(lv_obj_t* parent, int right, int top, uint8_t count);
int badge_overhang();
// What the head's pile counts now: messages and timers as the heads show them.
uint8_t count();
// From the loop: the heads again when what they show changed, the timers'
// countdowns, the shake, the way back to the front.
void service();
// The status card closed: its messages are seen.
void card_closed();
// Whether `object` is a pile or sits in one: a touch there turns the pile and
// arms no edge swipe (ui_manager.cpp).
bool contains(lv_obj_t* object);
// The input was taken from a touched pile (a swipe reset it, so no release
// comes): the pile comes to rest as if the finger had let go.
void cancel_touch();

}  // namespace head_stack
