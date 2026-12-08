#pragma once

#include <lvgl.h>
#include <stdint.h>

// What the head shows of Home Assistant's messages (panel_messages.h; user
// 2026-12-07, mockup build/design-mockups/notifications/interactive.html): a
// bell with their count in a red badge right before the time, and for a
// message that just arrived a banner left of it for a few seconds; a tap on
// either opens the status card (status_menu.h), which lists them. Loop task
// only.
namespace message_ui {

// The badge on the bell.
constexpr uint32_t kBadgeRed = 0xE53935;

// The bell with the count as a circle of the head circle's width (disc)
// that ends at right, in a head or in the status card's head. Returns its
// left edge, or right without messages. `head` is false for the status
// card's copy: only a head's own bell counts as what the heads show.
int add_head_bell(lv_obj_t* parent, int right, int center_y, int disc, bool head = true);

// From the loop: a changed count builds the heads again, a new message
// shows its banner.
void service();

void hide_banner();

}  // namespace message_ui
