// A P4's camera frames go to the panel past LVGL. What opens over the camera
// popup (status card, pages' overview, message, Assist, timer) was painted over
// by the next frame (user 2026-12-25, Waveshare 4B): while something lies over
// the picture it stands still. The rule itself (upper_layers.h) runs here on
// real LVGL, with the layers as the firmware builds them.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {repoRoot} from '../../lib/admin-source.mjs';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const read = file => fs.readFileSync(path.join(repoRoot, file), 'utf8').replace(/\r\n/g, '\n');
const popup = read('src/ui/popups/camera/camera_popup.cpp');
assert.match(popup, /#if defined\(CONFIG_IDF_TARGET_ESP32P4\)\s*const bool under_card = !g_camera_popup->full && !g_camera_popup->returning &&\s*upper_layers::cover\(g_camera_popup->image\);\s*#else\s*constexpr bool under_card = false;\s*#endif\s*if \(g_camera_popup->menu_open \|\| under_card\) \{\s*\} else/);
// The full screen has no head to pull a card from.
assert.match(read('src/ui/ui_manager.cpp'), /void UIManager::processHeadPullMotion[\s\S]*?if \(camera_popup_is_full_screen\(\)\) return;[\s\S]*?status_menu::open/);
// Every card that opens over a popup lies on the top layer and brings a surface
// or a dim of its own: that is what the rule looks for.
for (const [file, dim] of [['src/ui/assist/assist_card.cpp', /bg_opa\(g_card\.backdrop, kBackdropOpa/], ['src/ui/timers/timer_ui.cpp', /bg_opa\(g_alert\.backdrop, kBackdropOpa/],
  ['src/ui/status/message_banner.cpp', /bg_opa\(dim, kBackdropOpa/], ['src/ui/status/status_menu.cpp', /bg_opa\(card, LV_OPA_COVER/], ['src/ui/tabs/tiles/page_preview.cpp', /bg_opa\(card, LV_OPA_COVER/]]) {
  assert.match(read(file), /lv_layer_top\(\)/, file);
  assert.match(read(file), dim, file);
}

const host = await lvglHost(repoRoot);
if (!host) { console.log('SKIP: the camera under a card needs clang/gcc and LVGL 9.6.0'); process.exit(0); }
const out = path.join(repoRoot, 'build/tests/camera-under-card');
fs.mkdirSync(out, {recursive: true});
fs.writeFileSync(path.join(out, 'test.cpp'), String.raw`
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include "src/ui/shared/upper_layers.h"

static void expect(bool ok, const char* what) { if (!ok) { std::printf("FAILED: %s\n", what); std::exit(1); } }
static lv_obj_t* box(lv_obj_t* parent, int x, int y, int w, int h, lv_opa_t opa) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, x, y); lv_obj_set_size(o, w, h);
  lv_obj_set_style_bg_opa(o, opa, 0);
  return o;
}
static uint8_t buffer[720 * 40 * 4];
int main() {
  lv_init();
  lv_display_t* d = lv_display_create(720, 720);
  lv_display_set_buffers(d, buffer, nullptr, sizeof(buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(d, [](lv_display_t* x, const lv_area_t*, uint8_t*) { lv_display_flush_ready(x); });
  lv_obj_t* screen = lv_screen_active();
  // The popup's shell on the screen, the picture in its card.
  lv_obj_t* shell = box(screen, 0, 0, 720, 720, LV_OPA_50);
  lv_obj_t* card = box(shell, 0, 0, 720, 720, LV_OPA_COVER);
  lv_obj_t* image = box(card, 24, 170, 672, 378, LV_OPA_COVER);
  // What always lies on the top layer: hidden popups' clear holders with their
  // hidden cards, a clear holder that is not hidden, the head's camera mark, the
  // corners of the light theme.
  lv_obj_t* holder = box(lv_layer_top(), 0, 0, 720, 720, LV_OPA_TRANSP);
  lv_obj_t* other = box(holder, 60, 60, 600, 600, LV_OPA_COVER);
  lv_obj_add_flag(other, LV_OBJ_FLAG_HIDDEN);
  lv_obj_t* mark = lv_canvas_create(lv_layer_top());
  lv_obj_set_pos(mark, 300, 10); lv_obj_set_size(mark, 60, 20);
  lv_obj_t* frame = box(lv_layer_top(), 0, 0, 720, 720, LV_OPA_TRANSP);
  lv_obj_set_style_outline_width(box(frame, 0, 0, 720, 720, LV_OPA_TRANSP), 2, 0);
  for (int i = 0; i < 4; ++i) box(lv_layer_sys(), (i & 1) ? 670 : 0, (i & 2) ? 670 : 0, 50, 50, LV_OPA_COVER);
  lv_obj_update_layout(screen); lv_obj_update_layout(lv_layer_top()); lv_obj_update_layout(lv_layer_sys());
  expect(!upper_layers::cover(image), "nothing over the picture: the video runs");
  expect(!upper_layers::cover(nullptr), "no picture");

  // The status card: a clear catcher over the screen, the card in it (4B, his
  // picture: from x 104 on, over the right of the video).
  lv_obj_t* catcher = box(lv_layer_top(), 0, 0, 720, 720, LV_OPA_TRANSP);
  lv_obj_add_flag(catcher, LV_OBJ_FLAG_HIDDEN);
  lv_obj_t* status = box(catcher, 104, 16, 600, 624, LV_OPA_COVER);
  lv_obj_update_layout(lv_layer_top());
  expect(!upper_layers::cover(image), "the kept status card is hidden");
  lv_obj_remove_flag(catcher, LV_OBJ_FLAG_HIDDEN);
  expect(upper_layers::cover(image), "the open status card stops the video");
  lv_obj_set_pos(status, 104, 16); lv_obj_set_size(status, 600, 100);
  lv_obj_update_layout(lv_layer_top());
  expect(!upper_layers::cover(image), "a card beside the picture lets it run");
  lv_obj_add_flag(catcher, LV_OBJ_FLAG_HIDDEN);
  expect(!upper_layers::cover(image), "closed: the video goes on");

  // A message, the Assist card, the timer: a dim over the whole screen.
  lv_obj_t* dim = box(lv_layer_top(), 0, 0, 720, 720, LV_OPA_50);
  lv_obj_update_layout(lv_layer_top());
  expect(upper_layers::cover(image), "a message stops the video");
  lv_obj_set_style_opa(dim, LV_OPA_TRANSP, 0);
  expect(!upper_layers::cover(image), "one that is faded out does not");
  lv_obj_delete(dim);
  expect(!upper_layers::cover(image), "a deleted one does not");

  // Text without a surface counts, and a part that stands out of its parent.
  lv_obj_t* text = lv_label_create(lv_layer_top());
  lv_label_set_text(text, "Hello"); lv_obj_set_pos(text, 200, 300);
  lv_obj_update_layout(lv_layer_top());
  expect(upper_layers::cover(image), "a text over the picture");
  lv_obj_delete(text);
  lv_obj_t* small = box(lv_layer_top(), 0, 0, 40, 40, LV_OPA_TRANSP);
  box(small, 100, 300, 60, 60, LV_OPA_COVER);
  lv_obj_update_layout(lv_layer_top());
  expect(!upper_layers::cover(image), "a cut off part is not seen");
  lv_obj_add_flag(small, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
  expect(upper_layers::cover(image), "a part that stands out is");
  lv_obj_delete(small);

  // Over the screensaver the popup itself lies on the top layer: what is under
  // it there (the screensaver) does not stop it, what comes after it does.
  box(lv_layer_top(), 0, 0, 720, 720, LV_OPA_COVER);
  lv_obj_set_parent(shell, lv_layer_top());
  lv_obj_move_foreground(shell);
  lv_obj_update_layout(lv_layer_top());
  expect(!upper_layers::cover(image), "over the screensaver the video runs");
  box(lv_layer_top(), 0, 0, 720, 720, LV_OPA_50);
  lv_obj_update_layout(lv_layer_top());
  expect(upper_layers::cover(image), "a message over it stops it");
  std::printf("camera under a card: ok\n");
}
`);
const exe = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
const compile = spawnSync(host.cxx, ['-std=c++17', ...host.flags, '-w', path.join(out, 'test.cpp'), host.archive, '-o', exe, ...(process.platform === 'win32' ? [] : ['-lm', '-lpthread'])], {encoding: 'utf8'});
assert.equal(compile.status, 0, compile.stderr);
const run = spawnSync(exe, {encoding: 'utf8'});
assert.equal(run.status, 0, run.stdout + run.stderr);
console.log(run.stdout.trim());
