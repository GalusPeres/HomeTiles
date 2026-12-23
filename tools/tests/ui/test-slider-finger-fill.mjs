// A bar's fill goes with the finger pixel by pixel (user 2026-12-23: the
// sliders are jerky, the graph's cursor is not): a percent is 2 to 5 pixels,
// and the fill jumped from one to the next. It stands where the finger put it
// as long as that place reads as the value, so the value, its commands and a
// new state from Home Assistant stay whole percents and lifting the finger
// moves nothing. The tiles' bars: test-bar-orientation.mjs.
import assert from 'node:assert/strict';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n/g, '\n');
const settings = read('src/ui/tabs/settings/settings_parts.cpp');
const light = read('src/ui/popups/light/light_popup.cpp');
const cover = read('src/ui/popups/cover/cover_popup.cpp');
const fn = (source, name) => {
  const found = cppFunctionDefinitions(source).find(f => f.name === name);
  assert.ok(found, name);
  return found.source;
};
const harness = `
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
struct lv_point_t { int32_t x, y; };
struct lv_area_t { int32_t x1, y1, x2, y2; };
struct lv_obj_t { lv_area_t area; };
using lv_coord_t = int32_t;
using SliderCallback = void (*)(lv_obj_t*, int32_t, bool);
inline int32_t lv_area_get_height(const lv_area_t* a) { return a->y2 - a->y1 + 1; }
inline void lv_obj_get_coords(lv_obj_t* o, lv_area_t* a) { *a = o->area; }
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\\n", __LINE__, #x); return 1; } } while (0)
${settings.match(/struct SliderState \{[\s\S]*?\n};/)[0]}
${fn(settings, 'slider_value_at')}
${fn(settings, 'fill_width')}
constexpr int kVerticalSliderRadius = 40, kVerticalSliderHeight = 420, kBrightnessOffDragThreshold = 30;
${fn(light, 'brightness_value_from_point')}
${fn(light, 'brightness_center_y_for_value')}
struct CoverSliderView { lv_obj_t* track; int16_t finger_y = -1; };
${fn(cover, 'slider_center_y_for_value')}
${fn(cover, 'slider_value_from_point')}
${fn(cover, 'slider_center_y')}
int main() {
  for (const int width : {268, 426, 300}) for (const int height : {32, 48}) {
    SliderState s{0, 100, 0, 0, 0, nullptr};
    CHECK(s.finger == -1);
    const int travel = width - height;
    for (int x = 0; x <= travel; ++x) {
      s.finger = x;
      s.value = slider_value_at(s, x, travel);
      CHECK(fill_width(s, width, height) == height + x);  // under the finger, every pixel
      const int with_finger = fill_width(s, width, height);
      s.finger = -1;
      CHECK(std::abs(fill_width(s, width, height) - with_finger) <= travel / 200 + 1);
      s.finger = x;
      s.value = s.value > 50 ? s.value - 3 : s.value + 3;  // another value from elsewhere
      const int other = fill_width(s, width, height);
      s.finger = -1;
      CHECK(fill_width(s, width, height) == other);
    }
  }
  lv_obj_t track{{100, 60, 199, 60 + kVerticalSliderHeight - 1}};
  CoverSliderView view{&track};
  const int low = kVerticalSliderHeight - kVerticalSliderRadius;
  for (int y = kVerticalSliderRadius; y <= low; ++y) {
    const uint8_t value = slider_value_from_point(&track, {150, track.area.y1 + y});
    view.finger_y = static_cast<int16_t>(y);
    CHECK(slider_center_y(view, value) == y);
    CHECK(std::abs(slider_center_y_for_value(value) - y) <= 3);
    const uint8_t other = value > 50 ? value - 3 : value + 3;
    CHECK(slider_center_y(view, other) == slider_center_y_for_value(other));
    const uint8_t bright = brightness_value_from_point(track.area, {150, track.area.y1 + y});
    CHECK(std::abs(brightness_center_y_for_value(kVerticalSliderHeight, bright) - y) <= 3);
  }
  view.finger_y = -1;
  CHECK(slider_center_y(view, 37) == slider_center_y_for_value(37));
  std::puts("The fill is under the finger at every pixel, the value stays a whole percent");
  return 0;
}
`;
const out = compileAndRun({label: 'slider fill', harness});
if (out !== null) process.stdout.write(out);
// The Light popup asks the same before it goes by the value.
assert.match(fn(light, 'update_brightness_fill'), /brightness_value_from_point\(track_area, finger\) == value;[\s\S]*at_finger \? ctx->brightness_finger_y : brightness_center_y_for_value\(track_height, value\)/);
// Every control that is dragged keeps step with the panel (drag_frames.h).
for (const [file, count] of Object.entries({
  'src/tiles/runtime/level_bar.h': 1, 'src/ui/tabs/settings/settings_parts.cpp': 1, 'src/ui/popups/light/light_popup.cpp': 3,
  'src/ui/popups/cover/cover_popup.cpp': 2, 'src/ui/popups/device/device_popup.cpp': 1, 'src/ui/popups/climate/climate_popup.cpp': 1,
  'src/ui/popups/camera/camera_popup.cpp': 1, 'src/types/value/value_control.cpp': 1, 'src/ui/shared/slider_follow.h': 1,
  'src/ui/popups/popup_graph_readout.h': 1,
})) assert.equal(read(file).split('drag_frames::attach(').length - 1, count, file);
