#pragma once

#include "src/ui/status/panel_message_contract.h"

// A message that arrives while a popup covers the head (user 2026-12-10: it
// was heard but not seen until the popup closed, and a rule that opens a view
// covered its own message): the head pile's pill for it slides in over the
// popup, stays ten seconds and leaves. A tap takes it away at once. The
// message itself stays in the pile and on the status card as before.
//
// Nothing shows without a popup (the head is free then), and nothing over
// the camera's full screen: its frames go straight to the framebuffer while
// LVGL draws nothing (camera_popup.cpp). Loop task only.
namespace message_banner {

constexpr uint32_t kShownMs = 10000;

// Asks for the pill; it comes once a popup shows.
void show(const panel_message::Message& message);
// From the loop: builds it over a popup, ends it after its time.
void service();
void hide();

}  // namespace message_banner
