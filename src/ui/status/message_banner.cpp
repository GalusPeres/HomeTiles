#include "src/ui/status/message_banner.h"

#include <Arduino.h>
#include <lvgl.h>

#include "src/tiles/config/grid_layout.h"
#include "src/core/power/power_manager.h"
#include "src/ui/navigation/view_navigation.h"
#include "src/ui/popups/camera/camera_popup.h"
#include "src/ui/popups/popup_layout.h"
#include "src/ui/status/head_stack.h"

namespace message_banner {
namespace {

// A rule's view opens a moment after its message came: the pill waits this
// long for a popup before it is given up.
constexpr uint32_t kWaitMs = 3000;
// It fades in and out on its place (user 2026-12-10: sliding down from the
// screen's edge and back up came slowly and unevenly over a camera popup).
constexpr uint32_t kFadeInMs = 200;
constexpr uint32_t kFadeOutMs = 300;

panel_message::Message g_message{};
bool g_wanted = false;
uint32_t g_wanted_ms = 0;
lv_obj_t* g_box = nullptr;
uint32_t g_shown_ms = 0;
bool g_leaving = false;

void forget(lv_event_t* event) {
  if (lv_event_get_target(event) == g_box) g_box = nullptr;
}

// The box's opacity scales every part in it (LVGL's opa style multiplies
// down the tree), without a layer of its own.
void set_opa(void* object, int32_t value) {
  lv_obj_set_style_opa(static_cast<lv_obj_t*>(object), static_cast<lv_opa_t>(value), 0);
}

void fade(lv_obj_t* box, int32_t to, uint32_t duration, lv_anim_path_cb_t path, lv_anim_completed_cb_t done) {
  lv_anim_t anim;
  lv_anim_init(&anim);
  lv_anim_set_var(&anim, box);
  lv_anim_set_exec_cb(&anim, set_opa);
  lv_anim_set_values(&anim, lv_obj_get_style_opa(box, LV_PART_MAIN), to);
  lv_anim_set_duration(&anim, duration);
  lv_anim_set_path_cb(&anim, path);
  if (done) lv_anim_set_completed_cb(&anim, done);
  lv_anim_start(&anim);
}

void gone(lv_anim_t* anim) {
  lv_obj_t* box = static_cast<lv_obj_t*>(anim->var);
  if (box == g_box) lv_obj_delete(box);
}

// Fades out, then deleted.
void leave() {
  if (!g_box || g_leaving) return;
  g_leaving = true;
  lv_anim_delete(g_box, set_opa);
  fade(g_box, LV_OPA_TRANSP, kFadeOutMs, lv_anim_path_ease_in, gone);
}

void tapped(lv_event_t*) { leave(); }

lv_obj_t* plain(lv_obj_t* parent) {
  lv_obj_t* obj = lv_obj_create(parent);
  if (!obj) return nullptr;
  lv_obj_remove_style_all(obj);
  lv_obj_remove_flag(obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  return obj;
}

// Where a head's pile stands: the screen's middle, on the head's line, with
// the pile's count at its corner; the box reaches over the row by the
// badge's overhang.
void build() {
  const int width = LV_MIN(head_stack::full_width(), grid_layout::screen_w() - 2 * popup_layout::scale(16));
  const int height = head_stack::row_px();
  const int over = head_stack::badge_overhang();
  lv_obj_t* box = plain(lv_layer_top());
  if (!box) return;
  lv_obj_set_size(box, width + over, height + over);
  lv_obj_set_pos(box, (grid_layout::screen_w() - width) / 2, popup_layout::kHeaderCenterY - height / 2 - over);
  lv_obj_t* row = plain(box);
  if (!row) {
    lv_obj_delete(box);
    return;
  }
  lv_obj_set_size(row, width, height);
  lv_obj_set_pos(row, 0, over);
  if (!head_stack::message_row(row, width, g_message)) {
    lv_obj_delete(box);
    return;
  }
  // The pile counts the message that just came; the pill is one at least.
  const uint8_t count = head_stack::count();
  head_stack::count_badge(box, width, over, count ? count : 1);
  // Clear until it fades in.
  lv_obj_set_style_opa(box, LV_OPA_TRANSP, 0);
  lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(box, tapped, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(box, forget, LV_EVENT_DELETE, nullptr);
  g_box = box;
  g_leaving = false;
  g_shown_ms = millis();
  fade(box, LV_OPA_COVER, kFadeInMs, lv_anim_path_ease_out, nullptr);
}

}  // namespace

void show(const panel_message::Message& message) {
  g_message = message;
  g_wanted = true;
  g_wanted_ms = millis();
}

void hide() {
  g_wanted = false;
  if (!g_box) return;
  lv_anim_delete(g_box, set_opa);
  lv_obj_delete(g_box);
}

void service() {
  const bool popup = viewNavigationPopupOpen() && !camera_popup_is_full_screen() && !powerManager.isInSleep();
  if (g_box) {
    // The popup under it closed: the head shows the message again.
    if (!popup) {
      const bool again = g_wanted;
      hide();
      g_wanted = again;
    } else if (!g_leaving && millis() - g_shown_ms >= kShownMs) {
      leave();
    } else {
      // A popup that opened after it never covers it.
      lv_obj_move_foreground(g_box);
    }
  }
  if (!g_wanted) return;
  if (millis() - g_wanted_ms >= kWaitMs) {
    g_wanted = false;
    return;
  }
  if (!popup) return;
  // A newer message takes the older one's place.
  if (g_box) {
    lv_anim_delete(g_box, set_opa);
    lv_obj_delete(g_box);
  }
  g_wanted = false;
  build();
}

}  // namespace message_banner
