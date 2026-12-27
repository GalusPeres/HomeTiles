// These LVGL functions run for every widget change and every drawn object and
// mostly find nothing: the display's refresh request walked the whole callback
// list (30 % of opening Settings, callgrind on the Linux build, 2026-12-22),
// style lookups of unset properties went through four functions, and events
// without a receiver through the full send. lvgl_fast_paths.cpp answers those
// cases directly. Real LVGL: every built-in property of styled, nested and
// themed objects in every part and state reads the same value both ways, a
// paused refresh timer resumes on a change, and every callback is called as
// often and in the same order. LVGL also marks an object for drawing when a
// style or text is set to the value it already has (opening the Weather popup
// drew the whole popup twice): those are left out, everything else goes on.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n?/g, '\n');

// Both build paths link every board with the wrapper.
const wrapped = ['lv_display_send_event', 'lv_obj_get_style_prop_internal', 'lv_event_send', 'lv_obj_send_event', 'lv_obj_set_local_style_prop', 'lv_label_set_text', 'lv_obj_refresh_ext_draw_size'];
const fastPaths = read('src/core/display/lvgl_fast_paths.cpp');
for (const name of wrapped) assert.ok(fastPaths.includes(`__wrap_${name}(`) && fastPaths.includes(`__real_${name}(`), name);
// The layout walk's names follow them in the same list (test-layout-paths-lvgl.mjs).
const linked = [...wrapped, 'lv_obj_mark_layout_as_dirty', 'lv_obj_refresh_self_size', 'lv_obj_set_layout', 'lv_obj_refr_size',
  'lv_obj_set_parent', 'lv_obj_align_to', 'lv_obj_update_layout',
  // The unused drawing formats (test-lvgl-unused-formats.mjs).
  ...['color', 'image'].flatMap(kind => ['i1', 'rgb888', 'rgb565_swapped'].map(format => `lv_draw_sw_blend_${kind}_to_${format}`))];
assert.ok(read('.github/workflows/firmware.yml').includes(`\n          for lvgl_function in ${linked.join(' ')}; do\n` +
  '            elf_flags="${elf_flags} -Wl,--wrap=${lvgl_function}"\n          done\n          # Every ESP32-S3'),
  'release: outside every board condition');
assert.ok(new RegExp(`\\$elfFlags = \\$buildProfile\\.elfFlags\\n(?:#[^\\n]*\\n)+foreach \\(\\$lvglFunction in @\\('${linked.join("',\\s*'")}'\\)\\) \\{\\n` +
  ' {4}\\$elfFlags = \\("\\$elfFlags -Wl,--wrap=\\$lvglFunction"\\)\\.Trim\\(\\)\\n').test(read('tools/build-firmware-local.ps1')));

// Nothing in the firmware waits for the two events. The one that wants to know
// of an area is asked by name (area_hook.h).
const walk = dir => fs.readdirSync(path.join(root, dir), {withFileTypes: true}).flatMap(e =>
  e.isDirectory() ? walk(`${dir}/${e.name}`) : [`${dir}/${e.name}`]);
const listeners = [...walk('src'), 'HomeTiles.ino'].filter(f => /\.(cpp|h|c|ino)$/.test(f) && !f.endsWith('lvgl_fast_paths.cpp') && !f.endsWith('area_hook.h') &&
  /LV_EVENT_(REFR_REQUEST|INVALIDATE_AREA)/.test(read(f)));
assert.deepEqual(listeners, [], 'a callback for one of the two events would never be called');

const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: the fast path run needs LVGL and a host compiler (source checks passed)');
  process.exit(0);
}
// LVGL itself has one receiver, which resumes the refresh timer.
const library = host.flags[host.flags.indexOf('-I') + 1];
const display = fs.readFileSync(path.join(library, 'src/display/lv_display.c'), 'utf8').replace(/\r\n?/g, '\n');
assert.equal((display.match(/_add_event_cb\([^;]*LV_EVENT_REFR_REQUEST/g) ?? []).length, 1);
assert.match(display, /static void disp_event_cb\(lv_event_t \* e\)\n\{[\s\S]{0,320}?if\(disp->refr_timer\) \{\n\s*lv_timer_resume\(disp->refr_timer\);\n\s*\}\n\}/);

const cpp = String.raw`
#include <lvgl.h>
#include <lvgl_private.h>
#include "src/core/display/area_hook.h"
#include <cstdio>
#include <cstring>
#include <vector>
extern "C" {
lv_result_t __wrap_lv_display_send_event(lv_display_t*, lv_event_code_t, void*);
lv_style_value_t __wrap_lv_obj_get_style_prop_internal(const lv_obj_t*, lv_part_t, lv_style_prop_t);
lv_result_t __wrap_lv_event_send(lv_event_list_t*, lv_event_t*, bool);
void __wrap_lv_obj_set_local_style_prop(lv_obj_t*, lv_style_prop_t, lv_style_value_t, lv_style_selector_t);
void __wrap_lv_label_set_text(lv_obj_t*, const char*);
lv_result_t __wrap_lv_obj_send_event(lv_obj_t*, lv_event_code_t, void*);
// The test's linker has no --wrap: LVGL's own functions stand in for __real_.
static int g_real_style = 0, g_real_send = 0, g_real_set = 0, g_real_text = 0, g_real_obj = 0;
lv_result_t __real_lv_display_send_event(lv_display_t* d, lv_event_code_t code, void* param) { return lv_display_send_event(d, code, param); }
lv_style_value_t __real_lv_obj_get_style_prop_internal(const lv_obj_t* o, lv_part_t part, lv_style_prop_t prop) { ++g_real_style; return lv_obj_get_style_prop_internal(o, part, prop); }
lv_result_t __real_lv_event_send(lv_event_list_t* l, lv_event_t* e, bool pre) { ++g_real_send; return lv_event_send(l, e, pre); }
void __real_lv_obj_set_local_style_prop(lv_obj_t* o, lv_style_prop_t p, lv_style_value_t v, lv_style_selector_t s) { ++g_real_set; lv_obj_set_local_style_prop(o, p, v, s); }
lv_result_t __real_lv_obj_send_event(lv_obj_t* o, lv_event_code_t c, void* p) { ++g_real_obj; return LV_RESULT_OK; }
void __real_lv_label_set_text(lv_obj_t* o, const char* t) { ++g_real_text; lv_label_set_text(o, t); }
}
static int g_ready = 0, g_requests = 0;
static void ready(lv_event_t*) { ++g_ready; }
static void all(lv_event_t* e) { if (lv_event_get_code(e) == LV_EVENT_REFR_REQUEST) ++g_requests; }

static std::vector<int> g_calls;
static void note(lv_event_t* e) { g_calls.push_back(static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)))); }

int main() {
  lv_init();
  lv_display_t* d = lv_display_create(320, 240);
  static uint8_t band[320 * 40 * 4 + 64];
  lv_display_set_buffers(d, lv_draw_buf_align(band, lv_display_get_color_format(d)), nullptr, 320 * 40 * 4, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(d, [](lv_display_t* disp, const lv_area_t*, uint8_t*) { lv_display_flush_ready(disp); });
  lv_display_set_theme(d, lv_theme_default_init(d, lv_color_hex(0x26A69A), lv_color_hex(0xC14444), false, LV_FONT_DEFAULT));
  lv_display_add_event_cb(d, ready, LV_EVENT_REFR_READY, nullptr);
  lv_display_add_event_cb(d, all, LV_EVENT_ALL, nullptr);
  lv_timer_t* timer = lv_display_get_refr_timer(d);
  lv_timer_pause(timer);
  g_requests = 0;
  const int paused = lv_timer_get_paused(timer);
  const int ok = __wrap_lv_display_send_event(d, LV_EVENT_REFR_REQUEST, nullptr) == LV_RESULT_OK;
  const int resumed = !lv_timer_get_paused(timer);
  lv_area_t a = {1, 2, 3, 4};
  const int kept = __wrap_lv_display_send_event(d, LV_EVENT_INVALIDATE_AREA, &a) == LV_RESULT_OK &&
                   a.x1 == 1 && a.y1 == 2 && a.x2 == 3 && a.y2 == 4;
  // A list that scrolls makes it smaller.
  area_hook::g_narrow = [](lv_area_t* area) { area->x2 = 2; };
  __wrap_lv_display_send_event(d, LV_EVENT_INVALIDATE_AREA, &a);
  area_hook::g_narrow = nullptr;
  if (a.x2 != 2) return 7;
  __wrap_lv_display_send_event(d, LV_EVENT_REFR_READY, nullptr);
  const int requests = g_requests, readies = g_ready;

  // Styles: themed widgets, bare objects, inherited texts, several states and parts.
  static lv_style_t shared;
  lv_style_init(&shared);
  lv_style_set_text_color(&shared, lv_color_hex(0x123456));
  lv_style_set_text_letter_space(&shared, 3);
  lv_style_set_bg_opa(&shared, LV_OPA_40);
  lv_obj_t* screen = lv_screen_active();
  std::vector<lv_obj_t*> objects = {screen};
  lv_obj_t* outer = lv_obj_create(screen);
  lv_obj_add_style(outer, &shared, 0);
  lv_obj_set_style_text_opa(outer, LV_OPA_70, LV_STATE_PRESSED);
  objects.push_back(outer);
  lv_obj_t* bare = lv_obj_create(outer);
  lv_obj_remove_style_all(bare);
  objects.push_back(bare);
  lv_obj_t* label = lv_label_create(bare);
  lv_label_set_text(label, "Text");
  objects.push_back(label);
  lv_obj_t* slider = lv_slider_create(bare);
  lv_obj_set_style_bg_color(slider, lv_color_hex(0xAA5500), LV_PART_INDICATOR);
  lv_obj_set_style_text_color(slider, lv_color_hex(0x00FF00), LV_PART_KNOB);
  lv_obj_set_style_shadow_width(slider, 9, LV_PART_KNOB | LV_STATE_PRESSED);
  objects.push_back(slider);
  lv_obj_t* button = lv_button_create(outer);
  objects.push_back(button);
  int props = 0, wrong = 0;
  const lv_part_t parts[] = {LV_PART_MAIN, LV_PART_INDICATOR, LV_PART_KNOB, LV_PART_SCROLLBAR};
  for (int state = 0; state < 3; ++state) {
    for (lv_obj_t* o : objects) {
      if (state == 1) lv_obj_add_state(o, LV_STATE_PRESSED);
      if (state == 2) { lv_obj_remove_state(o, LV_STATE_PRESSED); lv_obj_add_state(o, LV_STATE_DISABLED); }
    }
    lv_anim_refr_now();
    for (lv_obj_t* o : objects) for (lv_part_t part : parts) for (int p = 1; p < LV_STYLE_NUM_BUILT_IN_PROPS; ++p) {
      const lv_style_prop_t prop = static_cast<lv_style_prop_t>(p);
      const lv_style_value_t real = lv_obj_get_style_prop_internal(o, part, prop);
      const lv_style_value_t fast = __wrap_lv_obj_get_style_prop_internal(o, part, prop);
      ++props;
      if (real.num != fast.num || real.ptr != fast.ptr) ++wrong;
    }
  }

  // Events: receivers for one code, for all, before the class, none.
  lv_obj_t* target = lv_obj_create(screen);
  lv_obj_add_event_cb(target, note, LV_EVENT_CLICKED, reinterpret_cast<void*>(1));
  lv_obj_add_event_cb(target, note, static_cast<lv_event_code_t>(LV_EVENT_CLICKED | LV_EVENT_PREPROCESS), reinterpret_cast<void*>(2));
  lv_obj_add_event_cb(target, note, LV_EVENT_VALUE_CHANGED, reinterpret_cast<void*>(3));
  lv_obj_add_event_cb(target, note, LV_EVENT_CLICKED, reinterpret_cast<void*>(4));
  lv_event_list_t* list = &target->spec_attr->event_list;
  std::vector<int> calls[2];
  int sends = 0, answered = 0;
  for (int fast = 0; fast < 2; ++fast) {
    g_calls.clear();
    for (int round = 0; round < 2; ++round) {
      if (round && !fast) lv_obj_add_event_cb(target, note, LV_EVENT_ALL, reinterpret_cast<void*>(5));
      if (round == 0 && fast) lv_obj_remove_event_cb_with_user_data(target, note, reinterpret_cast<void*>(5));
      if (round && fast) lv_obj_add_event_cb(target, note, LV_EVENT_ALL, reinterpret_cast<void*>(5));
      for (int code = LV_EVENT_PRESSED; code <= LV_EVENT_VALUE_CHANGED; ++code) for (int pre = 0; pre < 2; ++pre) {
        lv_event_t e;
        memset(&e, 0, sizeof(e));
        e.code = static_cast<lv_event_code_t>(code);
        e.current_target = e.original_target = target;
        const int before = g_real_send;
        const lv_result_t res = fast ? __wrap_lv_event_send(list, &e, pre) : lv_event_send(list, &e, pre);
        if (res != LV_RESULT_OK) g_calls.push_back(-1);
        if (fast) { ++sends; answered += g_real_send == before; }
      }
    }
    calls[fast] = g_calls;
  }
  lv_event_t gone;
  memset(&gone, 0, sizeof(gone));
  gone.deleted = 1;
  const int deleted = __wrap_lv_event_send(list, &gone, false) == LV_RESULT_INVALID && __wrap_lv_event_send(nullptr, &gone, false) == LV_RESULT_OK;

  // Values that are there already, new ones, and what always goes to LVGL.
  int sets[9] = {};
  const auto set = [](lv_obj_t* o, lv_style_prop_t p, lv_style_value_t v, lv_style_selector_t s) {
    const int before = g_real_set;
    __wrap_lv_obj_set_local_style_prop(o, p, v, s);
    return g_real_set - before;
  };
  lv_obj_t* box = lv_obj_create(screen);
  lv_style_value_t red = {}, blue = {}, five = {}, six = {}, font = {};
  red.color = lv_color_hex(0xFF0000);
  blue.color = lv_color_hex(0x0000FF);
  five.num = 5;
  six.num = 6;
  font.ptr = LV_FONT_DEFAULT;
  sets[0] = set(box, LV_STYLE_BG_COLOR, red, 0);                        // new
  sets[1] = set(box, LV_STYLE_BG_COLOR, red, 0);                        // the same
  sets[2] = set(box, LV_STYLE_BG_COLOR, red, LV_STATE_PRESSED);         // another state
  sets[3] = set(box, LV_STYLE_BG_COLOR, blue, 0);                       // changed
  sets[4] = set(box, LV_STYLE_PAD_TOP, five, 0) + set(box, LV_STYLE_PAD_TOP, five, 0) + set(box, LV_STYLE_PAD_TOP, six, 0);
  sets[5] = set(box, LV_STYLE_TEXT_FONT, font, 0) + set(box, LV_STYLE_TEXT_FONT, font, 0);  // a pointer
  lv_obj_remove_local_style_prop(box, LV_STYLE_BG_COLOR, 0);
  sets[6] = set(box, LV_STYLE_BG_COLOR, blue, 0);                       // was removed
  const bool applied = lv_color_eq(lv_obj_get_style_bg_color(box, LV_PART_MAIN), blue.color) && lv_obj_get_style_pad_top(box, LV_PART_MAIN) == 6;
  // The same value marks nothing, a new one marks the object.
  lv_refr_now(d);
  set(box, LV_STYLE_BG_COLOR, blue, 0);
  sets[7] = static_cast<int>(d->inv_p);
  set(box, LV_STYLE_BG_COLOR, red, 0);
  sets[8] = d->inv_p > 0;
  // A running transition covers the local value: setting it ends the transition.
  static const lv_style_prop_t moving[] = {LV_STYLE_BG_COLOR, 0};
  static lv_style_transition_dsc_t transition;
  lv_style_transition_dsc_init(&transition, moving, lv_anim_path_linear, 500, 0, nullptr);
  lv_obj_set_style_transition(box, &transition, 0);
  lv_obj_set_style_transition(box, &transition, LV_STATE_PRESSED);
  lv_obj_set_style_bg_color(box, lv_color_hex(0x00FF00), LV_STATE_PRESSED);
  lv_refr_now(d);
  lv_obj_add_state(box, LV_STATE_PRESSED);
  const int covered = set(box, LV_STYLE_BG_COLOR, red, 0);

  lv_obj_t* words = lv_label_create(screen);
  int texts[5] = {};
  const auto say = [](lv_obj_t* o, const char* t) { const int before = g_real_text; __wrap_lv_label_set_text(o, t); return g_real_text - before; };
  texts[0] = say(words, "21.5");
  texts[1] = say(words, "21.5");
  texts[2] = say(words, "21.6");
  lv_obj_set_size(words, 40, 20);  // one line: a text too long gets dots
  lv_label_set_long_mode(words, LV_LABEL_LONG_MODE_DOTS);
  texts[3] = say(words, "A text that does not fit into forty pixels");
  lv_obj_update_layout(words);
  // Shortened with dots the label holds "A te...": its own text and the whole
  // one both go to LVGL.
  texts[4] = say(words, lv_label_get_text(words));
  lv_obj_update_layout(words);
  texts[4] += say(words, "A text that does not fit into forty pixels");

  // The begin and end of a drawing: only where somebody receives them; the
  // drawings themselves only where they can draw (test-lvgl-empty-draws.mjs).
  const auto edges = [](lv_obj_t* o) {
    const int before = g_real_obj;
    for (lv_event_code_t code : {LV_EVENT_DRAW_MAIN_BEGIN, LV_EVENT_DRAW_MAIN, LV_EVENT_DRAW_MAIN_END,
                                 LV_EVENT_DRAW_POST_BEGIN, LV_EVENT_DRAW_POST, LV_EVENT_DRAW_POST_END}) {
      __wrap_lv_obj_send_event(o, code, nullptr);
    }
    return g_real_obj - before;
  };
  lv_obj_t* plain = lv_obj_create(screen);
  lv_obj_remove_style_all(plain);
  int edge[6] = {};
  edge[0] = edges(plain) + edges(lv_label_create(screen));  // the text's main drawing alone
  lv_obj_add_event_cb(plain, note, LV_EVENT_DRAW_MAIN_END, nullptr);
  edge[1] = edges(plain);
  lv_obj_add_event_cb(plain, note, LV_EVENT_CLICKED, nullptr);
  edge[2] = edges(plain);
  lv_obj_add_event_cb(plain, note, LV_EVENT_ALL, nullptr);
  edge[3] = edges(plain);
  lv_obj_t* blurred = lv_obj_create(screen);
  lv_obj_remove_style_all(blurred);
  lv_obj_set_style_blur_radius(blurred, 8, 0);
  edge[4] = edges(blurred);
  edge[5] = edges(lv_qrcode_create(screen));

  printf("{\"edge\":[%d,%d,%d,%d,%d,%d],\"sets\":[%d,%d,%d,%d,%d,%d,%d,%d,%d],\"applied\":%d,\"covered\":%d,\"texts\":[%d,%d,%d,%d,%d],"
         "\"paused\":%d,\"ok\":%d,\"resumed\":%d,\"kept\":%d,\"ready\":%d,\"requests\":%d,\"props\":%d,\"wrong\":%d,"
         "\"short\":%d,\"sameCalls\":%d,\"calls\":%d,\"sends\":%d,\"answered\":%d,\"deleted\":%d}\n",
         edge[0], edge[1], edge[2], edge[3], edge[4], edge[5], sets[0], sets[1], sets[2], sets[3], sets[4], sets[5], sets[6], sets[7], sets[8], applied ? 1 : 0, covered,
         texts[0], texts[1], texts[2], texts[3], texts[4], paused, ok, resumed, kept, readies, requests, props, wrong, props - g_real_style, calls[0] == calls[1] ? 1 : 0,
         static_cast<int>(calls[1].size()), sends, answered, deleted);
}
`;
const out = path.join(root, 'build/tests/lvgl-fast-paths');
fs.mkdirSync(out, {recursive: true});
const source = path.join(out, 'test.cpp');
fs.writeFileSync(source, cpp);
const binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
// The weak declaration is for the firmware's linker; here the name exists.
const wrapper = path.join(out, 'wrapper.cpp');
fs.writeFileSync(wrapper, read('src/core/display/lvgl_fast_paths.cpp').replace(/\n\s*__attribute__\(\(weak\)\);/g, ';'));
let result = spawnSync(host.cxx, [...host.flags, '-std=c++17', '-O1', '-w', source, wrapper, host.archive, '-o', binary], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
result = spawnSync(binary, [], {encoding: 'utf8', timeout: 20000});
assert.equal(result.status, 0, result.stdout + result.stderr);
const run = JSON.parse(result.stdout.trim().split('\n').at(-1));
const shown = JSON.stringify(run);
assert.deepEqual([run.paused, run.ok, run.resumed, run.kept, run.ready, run.requests], [1, 1, 1, 1, 1, 0], shown);
assert.equal(run.wrong, 0, `every property reads the same ${shown}`);
assert.ok(run.short > run.props / 2, `most lookups get the short answer ${shown}`);
assert.equal(run.sameCalls, 1, `the same callbacks in the same order ${shown}`);
assert.deepEqual(run.edge, [1, 1, 1, 6, 5, 6], `begin and end go only to a receiver ${shown}`);
assert.deepEqual(run.sets, [1, 0, 1, 1, 2, 2, 1, 0, 1], `only a value that is there already is left out ${shown}`);
assert.deepEqual([run.applied, run.covered], [1, 1], shown);
assert.deepEqual(run.texts, [1, 0, 1, 1, 2], `only the same whole text is left out ${shown}`);
assert.ok(run.calls > 0 && run.answered > 0 && run.deleted === 1, shown);
console.log(`PASS: LVGL's short answers equal its own ${shown}`);
