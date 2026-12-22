#pragma once

// The maintainer's test builds measure every opening too (user 2026-10-14:
// the Weather popup still felt slow, the log showed no drawing time).
// HOMETILES_CAMERA_BETA is the Tab5's test-build switch: without it its logs
// carried no flush times (v0.9.11b3).
#if (defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA) || defined(HOMETILES_CAMERA_BETA)) && \
    !defined(HOMETILES_POPUP_TIMING)
#define HOMETILES_POPUP_TIMING
#endif

#if defined(HOMETILES_POPUP_TIMING)
#include <Arduino.h>
#include <lvgl.h>
#include <lvgl_private.h>
#include <stdlib.h>
#include "src/core/display/frame_list.h"
#include "src/fonts/glyph_cache.h"
#include "src/ui/popups/popup_shell.h"
#include "src/ui/shared/card_cover.h"

// Diagnostic builds only: one current touch, no history, buffers or timers.
// Report after the first refresh following a click, outside the measured work.
namespace popup_timing {
struct Sample {
  uint32_t pressed = 0, released = 0, clicked = 0;
  uint32_t frame_started = 0, flush_started = 0, flush_us = 0;
  uint32_t press_frame_us = 0, press_frame_max_us = 0, press_flush_us = 0;
  uint32_t pixels = 0, flushes = 0, press_frames = 0;
  int32_t width = 0, height = 0;
  bool active = false, click_pending = false, in_frame = false;
  bool press_layout = false;
  // A popup was open at the press: a click that leaves none closed it.
  bool popup_open = false;
};
inline Sample sample;

// The glyph cache over one measured frame (S3 b711: a Weather day column of
// eleven labels took 13 ms, 3 ms on the V2 with more pixels): drawn from the
// cache, unpacked anew, and how often the full cache started over.
inline glyph_cache_stats_t glyphs_at_start = {};
inline const char* glyphs_text() {
  static char text[176];
  const glyph_cache_stats_t now = glyph_cache_stats();
  snprintf(text, sizeof(text), " glyph_hits=%lu glyph_unpacked=%lu glyph_clears=%lu glyphs_kept=%lu glyph_kb=%lu clears_since_boot=%lu%s dsc_hits=%lu dsc_lookups=%lu dsc_lookup_us=%lu",
           static_cast<unsigned long>(now.hits - glyphs_at_start.hits),
           static_cast<unsigned long>(now.misses - glyphs_at_start.misses),
           static_cast<unsigned long>(now.clears - glyphs_at_start.clears),
           static_cast<unsigned long>(now.glyphs), static_cast<unsigned long>(now.bytes / 1024),
           static_cast<unsigned long>(now.clears), now.off ? " off" : "",
           static_cast<unsigned long>(now.dsc_hits - glyphs_at_start.dsc_hits),
           static_cast<unsigned long>(now.dsc_misses - glyphs_at_start.dsc_misses),
           static_cast<unsigned long>(now.dsc_miss_us - glyphs_at_start.dsc_miss_us));
  return text;
}

// Where an opening's first frame spends its drawing time: the screen under
// the popup, its overlay, the overlay's children (frame, body, header) and
// every block of the body. LVGL draws one object after the other here
// (LV_OS_NONE, one software draw unit), so a block's time runs from its
// DRAW_MAIN_BEGIN to the next marked object's or to its band's flush.
constexpr int kMaxSegments = 96;
struct Segment {
  lv_obj_t* obj;
  char kind;  // 'u' under the popup, 'v' overlay, 'o' overlay child, 'B' body, 'b' body child, 'd' drawn on closing
  uint32_t us;
};
inline Segment segments[kMaxSegments];
inline int segment_count = 0;
inline bool closing_marks = false;
inline int open_segment = -1;
inline uint32_t open_since = 0;
inline int unmarked = 0;
inline void close_segment(uint32_t now) {
  if (open_segment >= 0) segments[open_segment].us += now - open_since;
  open_segment = -1;
}
inline void open_segment_at(int index, uint32_t now) {
  close_segment(now);
  open_segment = index;
  open_since = now;
}
inline void mark_event(lv_event_t* event) {
  open_segment_at(static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(event))), micros());
}
inline void add_mark(lv_obj_t* obj, char kind) {
  if (segment_count >= kMaxSegments) {
    ++unmarked;
    return;
  }
  segments[segment_count] = {obj, kind, 0};
  lv_obj_add_event_cb(obj, mark_event, LV_EVENT_DRAW_MAIN_BEGIN,
                      reinterpret_cast<void*>(static_cast<intptr_t>(segment_count)));
  ++segment_count;
}
inline uint32_t descendants(lv_obj_t* obj) {
  uint32_t count = 0;
  for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
    count += 1 + descendants(lv_obj_get_child(obj, static_cast<int32_t>(i)));
  }
  return count;
}
// A card on the top layer (the status card, the pages' overview; S3 b708:
// 92 and 110 ms for a frame smaller than a popup's, with no split): what is
// drawn before it, the card, its children and their children.
inline void mark_card(lv_obj_t* card) {
  segments[segment_count++] = {nullptr, 'u', 0};
  add_mark(card, 'v');
  for (uint32_t i = 0; i < lv_obj_get_child_count(card); ++i) {
    lv_obj_t* child = lv_obj_get_child(card, static_cast<int32_t>(i));
    if (lv_obj_is_hidden(child)) continue;
    add_mark(child, 'o');
    for (uint32_t k = 0; k < lv_obj_get_child_count(child); ++k) {
      lv_obj_t* inner = lv_obj_get_child(child, static_cast<int32_t>(k));
      if (!lv_obj_is_hidden(inner)) add_mark(inner, 'b');
    }
  }
}
inline void mark_popup() {
  segment_count = unmarked = 0;
  open_segment = -1;
  closing_marks = false;
  lv_obj_t* body = popup_shell_body();
  lv_obj_t* overlay = body ? lv_obj_get_parent(body) : nullptr;
  if (!overlay) {
    if (lv_obj_t* card = card_cover::shown_card()) mark_card(card);
    return;
  }
  segments[segment_count++] = {nullptr, 'u', 0};
  add_mark(overlay, 'v');
  for (uint32_t i = 0; i < lv_obj_get_child_count(overlay); ++i) {
    lv_obj_t* child = lv_obj_get_child(overlay, static_cast<int32_t>(i));
    add_mark(child, child == body ? 'B' : 'o');
  }
  for (uint32_t i = 0; i < lv_obj_get_child_count(body); ++i) {
    lv_obj_t* block = lv_obj_get_child(body, static_cast<int32_t>(i));
    add_mark(block, 'b');
    // A big block is split once more (S3 b708: the Weather popup's card,
    // 101 objects, took 110 ms of a 212 ms frame as one number).
    if (lv_obj_is_hidden(block) || descendants(block) < 30) continue;
    for (uint32_t k = 0; k < lv_obj_get_child_count(block); ++k) {
      lv_obj_t* part = lv_obj_get_child(block, static_cast<int32_t>(k));
      if (!lv_obj_is_hidden(part)) add_mark(part, 'c');
    }
  }
}
// Closing (user 2026-10-31: closing a popup over the screensaver redrew
// 664000 px in ~128 ms, opening took ~90 ms): the first frame after a click
// that closed the popup, split by the objects drawn there down to the tiles
// three levels below the screen or the top layer (the screensaver's overlay,
// wallpaper, clock, tile grid and every tile).
inline void mark_drawn(lv_obj_t* parent, int depth) {
  for (uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i) {
    lv_obj_t* child = lv_obj_get_child(parent, static_cast<int32_t>(i));
    if (lv_obj_is_hidden(child)) continue;
    add_mark(child, 'd');
    if (depth > 1) mark_drawn(child, depth - 1);
  }
}
inline void mark_closing(lv_display_t* display) {
  segment_count = unmarked = 0;
  open_segment = -1;
  closing_marks = true;
  segments[segment_count++] = {nullptr, 'u', 0};
  for (lv_obj_t* root : {lv_display_get_screen_active(display), lv_display_get_layer_top(display)}) {
    if (root && !lv_obj_is_hidden(root)) mark_drawn(root, 3);
  }
}
inline void unmark_popup() {
  for (int i = 0; i < segment_count; ++i) {
    if (segments[i].obj) lv_obj_remove_event_cb(segments[i].obj, mark_event);
  }
  segment_count = 0;
  open_segment = -1;
  closing_marks = false;
}
// One line: each part's time in ms (blocks under 0.5 ms left out), its size
// and how many objects it holds.
inline void report_segments() {
  // In the heap (PSRAM on the S3), not in internal RAM (psram_static.h).
  constexpr size_t kLineBytes = 2048;
  static char* const line = static_cast<char*>(malloc(kLineBytes));
  if (!line) return;
  size_t used = snprintf(line, kLineBytes, closing_marks ? "[CloseDraw] before=%lu.%lu" : "[PopupDraw] under=%lu.%lu",
                         static_cast<unsigned long>(segments[0].us / 1000),
                         static_cast<unsigned long>(segments[0].us / 100 % 10));
  int overlay_child = 0, body_child = 0, block = 0, part = 0;
  for (int i = 1; i < segment_count && used < kLineBytes; ++i) {
    const Segment& s = segments[i];
    char name[12];
    if (s.kind == 'v') snprintf(name, sizeof(name), popup_shell_body() ? "overlay" : "card");
    else if (s.kind == 'B') snprintf(name, sizeof(name), "body");
    else if (s.kind == 'o') snprintf(name, sizeof(name), "o%d", overlay_child++);
    else if (s.kind == 'c') snprintf(name, sizeof(name), "b%d.%d", block, part++);
    else {
      block = body_child;
      part = 0;
      snprintf(name, sizeof(name), "b%d", body_child++);
    }
    if (s.us < 500) continue;
    if (s.kind == 'd') {
      // Drawn on closing: where it lies tells which tile it is.
      lv_area_t at;
      lv_obj_get_coords(s.obj, &at);
      used += snprintf(line + used, kLineBytes - used, " | %ldx%ld@%ld,%ld n=%lu %lu.%lu",
                       static_cast<long>(lv_area_get_width(&at)), static_cast<long>(lv_area_get_height(&at)),
                       static_cast<long>(at.x1), static_cast<long>(at.y1),
                       static_cast<unsigned long>(descendants(s.obj)), static_cast<unsigned long>(s.us / 1000),
                       static_cast<unsigned long>(s.us / 100 % 10));
      continue;
    }
    used += snprintf(line + used, kLineBytes - used, " | %s %ldx%ld n=%lu %lu.%lu", name,
                     static_cast<long>(lv_obj_get_width(s.obj)), static_cast<long>(lv_obj_get_height(s.obj)),
                     static_cast<unsigned long>(descendants(s.obj)), static_cast<unsigned long>(s.us / 1000),
                     static_cast<unsigned long>(s.us / 100 % 10));
  }
  if (unmarked && used < kLineBytes) snprintf(line + used, kLineBytes - used, " | %d unmarked", unmarked);
  Serial.printf("%s\n", line);
}

inline void input_event(lv_event_t* event) {
  const auto code = lv_event_get_code(event);
  const uint32_t now = micros();
  if (code == LV_EVENT_PRESSED) {
    sample = {};
    auto* source = static_cast<lv_obj_t*>(lv_event_get_param(event));
    if (!source) return;
    sample.active = true;
    sample.popup_open = popup_shell_body() != nullptr;
    sample.pressed = now;
    sample.width = lv_obj_get_width(source);
    sample.height = lv_obj_get_height(source);
    const auto state = lv_obj_get_state(source);
    sample.press_layout = lv_obj_style_state_compare(
        source, state, static_cast<lv_state_t>(state | LV_STATE_PRESSED), nullptr) ==
        LV_STYLE_STATE_CMP_DIFF_LAYOUT;
  } else if (sample.active && code == LV_EVENT_RELEASED) {
    sample.released = now;
  } else if (sample.active &&
             (code == LV_EVENT_SHORT_CLICKED || code == LV_EVENT_LONG_PRESSED)) {
    sample.clicked = now;
    sample.click_pending = true;
  }
}

// Scrolling (user 2026-10-19: the Media library stuttered on the V2, the
// Settings dropdown did not): one line per scroll of any object, so both are
// measured alike. While the touch drags or throws an object (the input's
// scroll object): the frames that drew, their time and the longest wait
// between two of them, the flushed pixels and their flush time.
struct ScrollSample {
  lv_obj_t* obj = nullptr;
  int32_t width = 0, height = 0;
  uint32_t started = 0, frame_started = 0, flush_started = 0, last_frame = 0;
  uint32_t frames = 0, frame_us = 0, frame_max_us = 0, gap_max_us = 0;
  uint32_t flush_us = 0, flushes = 0, pixels = 0, frame_flushes = 0;
  // Between two drawn frames (user 2026-12-16, V2 Settings: frames of 26 ms
  // came only every 34 ms): the time from a frame's end to the next one's
  // start, the part of it the loop spent outside lv_timer_handler, the
  // handler calls, and the refresh passes that drew nothing.
  uint32_t last_ready = 0, idle_us = 0, out_us = 0, passes = 0, empty = 0;
  bool in_frame = false;
};
inline ScrollSample scroll;
inline uint32_t handler_left = 0;
// Around the loop's lv_timer_handler call.
inline void loop_handler(bool entering) {
  const uint32_t now = micros();
  if (!entering) {
    handler_left = now;
    return;
  }
  if (!scroll.obj || !scroll.last_ready || !handler_left) return;
  scroll.out_us += now - handler_left;
  ++scroll.passes;
}
inline lv_indev_t* scroll_input = nullptr;

inline void report_scroll(uint32_t now) {
  if (scroll.frames) {
    Serial.printf(
        "[ScrollPerf] obj=%ldx%ld ms=%lu frames=%lu frame_avg_us=%lu frame_max_us=%lu gap_max_us=%lu "
        "flush_avg_us=%lu flushes_avg=%lu px_avg=%lu idle_us=%lu out_us=%lu passes=%lu empty=%lu\n",
        static_cast<long>(scroll.width), static_cast<long>(scroll.height),
        static_cast<unsigned long>((now - scroll.started) / 1000), static_cast<unsigned long>(scroll.frames),
        static_cast<unsigned long>(scroll.frame_us / scroll.frames), static_cast<unsigned long>(scroll.frame_max_us),
        static_cast<unsigned long>(scroll.gap_max_us), static_cast<unsigned long>(scroll.flush_us / scroll.frames),
        static_cast<unsigned long>(scroll.flushes / scroll.frames), static_cast<unsigned long>(scroll.pixels / scroll.frames),
        static_cast<unsigned long>(scroll.idle_us), static_cast<unsigned long>(scroll.out_us),
        static_cast<unsigned long>(scroll.passes), static_cast<unsigned long>(scroll.empty));
  }
  scroll = {};
}

inline void scroll_display_event(lv_event_code_t code, lv_event_t* event, uint32_t now) {
  if (code == LV_EVENT_REFR_START) {
    lv_obj_t* obj = scroll_input ? lv_indev_get_scroll_obj(scroll_input) : nullptr;
    if (obj != scroll.obj) {
      if (scroll.obj) report_scroll(now);
      if (obj) {
        scroll.obj = obj;
        scroll.width = lv_obj_get_width(obj);
        scroll.height = lv_obj_get_height(obj);
        scroll.started = now;
      }
    }
    if (!scroll.obj) return;
    scroll.in_frame = true;
    scroll.frame_started = now;
    scroll.frame_flushes = 0;
  } else if (!scroll.in_frame) {
    return;
  } else if (code == LV_EVENT_FLUSH_START) {
    scroll.flush_started = now;
    ++scroll.frame_flushes;
    const auto* area = static_cast<const lv_area_t*>(lv_event_get_param(event));
    if (area) scroll.pixels += lv_area_get_size(area);
  } else if (code == LV_EVENT_FLUSH_FINISH) {
    scroll.flush_us += now - scroll.flush_started;
  } else if (code == LV_EVENT_REFR_READY) {
    scroll.in_frame = false;
    if (!scroll.frame_flushes) {  // a timer pass that drew nothing
      if (scroll.last_ready) ++scroll.empty;
      return;
    }
    if (scroll.last_ready) scroll.idle_us += scroll.frame_started - scroll.last_ready;
    scroll.last_ready = now;
    const uint32_t frame_us = now - scroll.frame_started;
    ++scroll.frames;
    scroll.frame_us += frame_us;
    scroll.flushes += scroll.frame_flushes;
    if (frame_us > scroll.frame_max_us) scroll.frame_max_us = frame_us;
    if (scroll.last_frame && scroll.frame_started - scroll.last_frame > scroll.gap_max_us) {
      scroll.gap_max_us = scroll.frame_started - scroll.last_frame;
    }
    scroll.last_frame = scroll.frame_started;
  }
}

// A swipe that turned the page (user 2026-12-09: swiping must get faster on
// the P4 and the S3; the log had the switch's steps but no frame): from the
// finger coming down to the swipe being recognised, the switch itself, the
// wait for the frame and the first frame that draws.
struct SwipeSample {
  uint32_t pressed = 0, recognised = 0, switched = 0;
  uint32_t frame_started = 0, flush_started = 0, flush_us = 0, flushes = 0, pixels = 0;
  bool armed = false, in_frame = false;
};
inline SwipeSample swipe;
inline void swipe_recognised() {
  swipe = {};
  swipe.armed = true;
  swipe.recognised = micros();
  swipe.pressed = sample.active ? sample.pressed : swipe.recognised;
}
inline void swipe_switched() {
  if (swipe.armed) swipe.switched = micros();
}
inline void swipe_display_event(lv_event_code_t code, lv_event_t* event, uint32_t now) {
  if (!swipe.armed || !swipe.switched) return;
  if (code == LV_EVENT_REFR_START) {
    glyphs_at_start = glyph_cache_stats();
    swipe.frame_started = now;
    swipe.flush_us = swipe.flushes = swipe.pixels = 0;
    swipe.in_frame = true;
  } else if (!swipe.in_frame) {
    return;
  } else if (code == LV_EVENT_FLUSH_START) {
    swipe.flush_started = now;
    ++swipe.flushes;
    const auto* area = static_cast<const lv_area_t*>(lv_event_get_param(event));
    if (area) swipe.pixels += lv_area_get_size(area);
  } else if (code == LV_EVENT_FLUSH_FINISH) {
    swipe.flush_us += now - swipe.flush_started;
  } else if (code == LV_EVENT_REFR_READY) {
    swipe.in_frame = false;
    if (!swipe.flushes) return;
    swipe.armed = false;
    Serial.printf("[SwipePerf] press_to_swipe_us=%lu switch_us=%lu wait_us=%lu frame_us=%lu flush_us=%lu flushes=%lu "
                  "pixels=%lu total_us=%lu%s\n",
                  static_cast<unsigned long>(swipe.recognised - swipe.pressed),
                  static_cast<unsigned long>(swipe.switched - swipe.recognised),
                  static_cast<unsigned long>(swipe.frame_started - swipe.switched),
                  static_cast<unsigned long>(now - swipe.frame_started), static_cast<unsigned long>(swipe.flush_us),
                  static_cast<unsigned long>(swipe.flushes), static_cast<unsigned long>(swipe.pixels),
                  static_cast<unsigned long>(now - swipe.pressed), glyphs_text());
  }
}

// When each band of the measured frame went to the panel, since the frame's
// start: the head strip of an opening popup stood alone for some 40 ms before
// the rest followed (V2 video 2026-12-09).
inline uint16_t band_at_tenths[40];
inline int16_t band_y[40];
inline int16_t band_x[40];
// Frame start to LVGL's first drawing: layouts and the display's handlers.
inline uint32_t render_started_us = 0;

inline void display_event(lv_event_t* event) {
  const auto code = lv_event_get_code(event);
  if ((code == LV_EVENT_FLUSH_START || code == LV_EVENT_FLUSH_FINISH) && frame_list::whole_area_event()) return;
  const uint32_t now = micros();
  scroll_display_event(code, event, now);
  swipe_display_event(code, event, now);
  if (!sample.active) return;
  if (code == LV_EVENT_REFR_START) {
    glyphs_at_start = glyph_cache_stats();
    sample.frame_started = now;
    sample.flush_us = sample.flushes = sample.pixels = 0;
    sample.in_frame = true;
    if (sample.click_pending) {
      if (sample.popup_open && !popup_shell_body())
        mark_closing(static_cast<lv_display_t*>(lv_event_get_target(event)));
      else
        mark_popup();
    }
  } else if (sample.in_frame && code == LV_EVENT_RENDER_START) {
    render_started_us = now - sample.frame_started;
    if (segment_count) open_segment_at(0, now);
  } else if (sample.in_frame && code == LV_EVENT_FLUSH_START) {
    if (segment_count) close_segment(now);
    sample.flush_started = now;
    ++sample.flushes;
    const auto* area = static_cast<const lv_area_t*>(lv_event_get_param(event));
    if (area) sample.pixels += lv_area_get_size(area);
    if (sample.flushes <= 40) {
      const uint32_t tenths = (now - sample.frame_started) / 100;
      band_at_tenths[sample.flushes - 1] = tenths > 65535 ? 65535 : static_cast<uint16_t>(tenths);
      band_y[sample.flushes - 1] = area ? static_cast<int16_t>(area->y1) : -1;
      band_x[sample.flushes - 1] = area ? static_cast<int16_t>(area->x1) : -1;
    }
  } else if (sample.in_frame && code == LV_EVENT_FLUSH_FINISH) {
    sample.flush_us += now - sample.flush_started;
    if (segment_count) open_segment_at(0, now);
  } else if (sample.in_frame && code == LV_EVENT_REFR_READY) {
    sample.in_frame = false;
    // The open "under" segment after the last flush drew nothing.
    open_segment = -1;
    const uint32_t frame_us = now - sample.frame_started;
    if (!sample.click_pending) {
      if (sample.flushes) {
        ++sample.press_frames;
        sample.press_frame_us += frame_us;
        sample.press_flush_us += sample.flush_us;
        if (frame_us > sample.press_frame_max_us) sample.press_frame_max_us = frame_us;
      }
      return;
    }
    // Ignore timer passes that did not draw; the next dirty frame is the result.
    if (!sample.flushes) {
      unmark_popup();
      return;
    }
    sample.active = false;
    Serial.printf(
        "[PopupPerf] source=%ldx%ld hold_us=%lu release_to_click_us=%lu "
        "click_to_frame_us=%lu frame_us=%lu flush_us=%lu flushes=%lu pixels=%lu "
        "press_frames=%lu press_frame_us=%lu press_flush_us=%lu press_max_frame_us=%lu press_layout=%u%s\n",
        static_cast<long>(sample.width), static_cast<long>(sample.height),
        static_cast<unsigned long>((sample.released ? sample.released : sample.clicked) - sample.pressed),
        static_cast<unsigned long>(sample.released ? sample.clicked - sample.released : 0),
        static_cast<unsigned long>(sample.frame_started - sample.clicked),
        static_cast<unsigned long>(frame_us), static_cast<unsigned long>(sample.flush_us),
        static_cast<unsigned long>(sample.flushes), static_cast<unsigned long>(sample.pixels),
        static_cast<unsigned long>(sample.press_frames),
        static_cast<unsigned long>(sample.press_frame_us),
        static_cast<unsigned long>(sample.press_flush_us),
        static_cast<unsigned long>(sample.press_frame_max_us), sample.press_layout ? 1u : 0u, glyphs_text());
    if (sample.flushes > 8) {
      char line[420];
      int used = snprintf(line, sizeof(line), "[PopupBands] render start %lu us, flush start ms@x,y:",
                          static_cast<unsigned long>(render_started_us));
      for (uint32_t i = 0; i < sample.flushes && i < 40 && used < static_cast<int>(sizeof(line)) - 20; ++i) {
        used += snprintf(line + used, sizeof(line) - used, " %u.%u@%d,%d", band_at_tenths[i] / 10,
                         band_at_tenths[i] % 10, band_x[i], band_y[i]);
      }
      Serial.printf("%s\n", line);
    }
    if (segment_count) {
      report_segments();
      unmark_popup();
    }
  }
}

inline void attach(lv_display_t* display, lv_indev_t* input) {
  scroll_input = input;
  lv_display_add_event_cb(display, display_event, LV_EVENT_ALL, nullptr);
  lv_indev_add_event_cb(input, input_event, LV_EVENT_ALL, nullptr);
}
}  // namespace popup_timing
#endif
