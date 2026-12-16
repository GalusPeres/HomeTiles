#pragma once

#include "src/ui/status/panel_message_contract.h"

// A message that just arrived comes as a card in the middle of the screen
// (user 2026-12-16, mockup build/design-mockups/notify-center): the Assist
// card's size over the dimmed page, the circle with the message's icon,
// "Notification" with the message's age under it, the line, the text. It
// stands for the time the Web Admin's Notifications page sets (card_s: until
// it is tapped, or no card at all), fades out and the message stays in the head pile and
// on the status card as before. A tap anywhere takes it away at once. The
// colors are the message's row's: a filled message fills the card. It stands
// over an open popup too (it replaces the pill of 2026-12-10 that showed a
// message while a popup covered the head). A timer's alert and the Assist
// card go first: the message then only stays in the pile.
//
// Nothing shows over the camera's full screen: its frames go straight to the
// framebuffer while LVGL draws nothing (camera_popup.cpp). Loop task only.
namespace message_banner {

// Asks for the card.
void show(const panel_message::Message& message);
// From the loop: builds it, ends it after its time.
void service();
void hide();
// The card is on the screen.
bool card_showing();

}  // namespace message_banner
