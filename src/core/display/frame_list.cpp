#include "src/core/display/frame_list.h"

#include <lvgl_private.h>
#include <string.h>

#include "src/core/display/display_flush_gate.h"
#include "src/ui/shared/rounded_corners.h"

namespace frame_list {
namespace {

struct Entry {
  lv_draw_task_t* task;
  int16_t x1, y1, x2, y2;  // the task's clip area
};

lv_display_t* g_display = nullptr;
uint8_t* g_band[2] = {nullptr, nullptr};
size_t g_band_bytes = 0;
uint8_t g_next_band = 0;
bool (*g_blocked)() = nullptr;

// The frame under way.
bool g_active = false;
bool g_flushing = false;        // a band of this module is in the flush callback
lv_layer_t* g_layer = nullptr;  // the display's own layer
uint8_t* g_real_data = nullptr;
uint32_t g_real_size = 0;
Stats g_stats = {};

// In LVGL's heap (PSRAM on the panels), kept from frame to frame.
Entry* g_entries = nullptr;
uint32_t g_count = 0;
uint32_t g_capacity = 0;
uint16_t* g_order = nullptr;  // entry numbers, band after band
uint32_t g_order_capacity = 0;
constexpr int kMaxBands = 128;

bool reserve_entries(uint32_t wanted) {
  if (wanted <= g_capacity) return true;
  const uint32_t capacity = LV_MAX(wanted, g_capacity ? g_capacity * 2 : 256U);
  Entry* grown = static_cast<Entry*>(lv_realloc(g_entries, capacity * sizeof(Entry)));
  if (!grown) return false;
  g_entries = grown;
  g_capacity = capacity;
  return true;
}

// Moves the layer's tasks into the list. While LVGL walks, the last one stays:
// a layer with a task makes LVGL ask for its drawing at the end of the walk.
void collect(lv_layer_t* layer, bool all) {
  lv_draw_task_t* task = layer->draw_task_head;
  while (task && (all || task->next)) {
    if (g_count >= 0xFFFF || !reserve_entries(g_count + 1)) {
      // No memory for the list: this frame is drawn without the task.
      lv_draw_task_t* lost = task;
      task = task->next;
      if (lost->type != LV_DRAW_TASK_TYPE_LAYER) lost->state = LV_DRAW_TASK_STATE_FINISHED;
      lv_draw_cleanup_task(lost);
      continue;
    }
    Entry& entry = g_entries[g_count++];
    entry.task = task;
    entry.x1 = static_cast<int16_t>(task->clip_area.x1);
    entry.y1 = static_cast<int16_t>(task->clip_area.y1);
    entry.x2 = static_cast<int16_t>(task->clip_area.x2);
    entry.y2 = static_cast<int16_t>(task->clip_area.y2);
    // Fills and lines never leave their own area (shadows, texts and turned
    // images can).
    if (task->type == LV_DRAW_TASK_TYPE_FILL || task->type == LV_DRAW_TASK_TYPE_BORDER) {
      entry.y1 = static_cast<int16_t>(LV_MAX(static_cast<int32_t>(entry.y1), task->area.y1));
      entry.y2 = static_cast<int16_t>(LV_MIN(static_cast<int32_t>(entry.y2), task->area.y2));
    }
    lv_draw_task_t* next = task->next;
    task->next = nullptr;
    task = next;
  }
  layer->draw_task_head = task;
}

// Layers of their own (rounded clips, turned icons) are drawn by LVGL into
// their own buffers; all of them have to be done before their picture is drawn.
void finish_child_layers() {
  if (!g_layer->next) return;
  display_flush_gate::settle();
  for (int guard = 0; guard < 100000; ++guard) {
    bool waiting = false;
    for (lv_layer_t* layer = g_layer->next; layer; layer = layer->next) {
      if (!layer->draw_task_head) continue;
      waiting = true;
      lv_draw_dispatch_layer(g_display, layer);
    }
    if (!waiting) return;
  }
}

// lv_draw_sw.c execute_drawing(), with the kept corners and shadows first.
void draw(lv_draw_task_t* task) {
  if (rounded_corners::draw_kept(task)) return;
  switch (task->type) {
    case LV_DRAW_TASK_TYPE_FILL:
      lv_draw_sw_fill(task, static_cast<lv_draw_fill_dsc_t*>(task->draw_dsc), &task->area);
      break;
    case LV_DRAW_TASK_TYPE_BORDER:
      lv_draw_sw_border(task, static_cast<lv_draw_border_dsc_t*>(task->draw_dsc), &task->area);
      break;
    case LV_DRAW_TASK_TYPE_BOX_SHADOW:
      lv_draw_sw_box_shadow(task, static_cast<lv_draw_box_shadow_dsc_t*>(task->draw_dsc), &task->area);
      break;
    case LV_DRAW_TASK_TYPE_LETTER:
      lv_draw_sw_letter(task, static_cast<lv_draw_letter_dsc_t*>(task->draw_dsc), &task->area);
      break;
    case LV_DRAW_TASK_TYPE_LABEL:
      lv_draw_sw_label(task, static_cast<lv_draw_label_dsc_t*>(task->draw_dsc), &task->area);
      break;
    case LV_DRAW_TASK_TYPE_IMAGE:
      lv_draw_sw_image(task, static_cast<lv_draw_image_dsc_t*>(task->draw_dsc), &task->area);
      break;
    case LV_DRAW_TASK_TYPE_ARC:
      lv_draw_sw_arc(task, static_cast<lv_draw_arc_dsc_t*>(task->draw_dsc), &task->area);
      break;
    case LV_DRAW_TASK_TYPE_LINE:
      lv_draw_line_iterate(task, static_cast<lv_draw_line_dsc_t*>(task->draw_dsc), lv_draw_sw_line);
      break;
    case LV_DRAW_TASK_TYPE_BLUR:
      lv_draw_sw_blur(task, static_cast<lv_draw_blur_dsc_t*>(task->draw_dsc), &task->area);
      break;
    case LV_DRAW_TASK_TYPE_TRIANGLE:
      lv_draw_sw_triangle(task, static_cast<lv_draw_triangle_dsc_t*>(task->draw_dsc));
      break;
    case LV_DRAW_TASK_TYPE_LAYER:
      lv_draw_sw_layer(task, static_cast<lv_draw_image_dsc_t*>(task->draw_dsc), &task->area);
      break;
    case LV_DRAW_TASK_TYPE_MASK_RECTANGLE:
      lv_draw_sw_mask_rect(task, static_cast<lv_draw_mask_rect_dsc_t*>(task->draw_dsc));
      break;
    default:
      break;
  }
}

bool opaque_fill(const lv_draw_task_t* task) {
  if (task->type != LV_DRAW_TASK_TYPE_FILL) return false;
  const auto* fill = static_cast<const lv_draw_fill_dsc_t*>(task->draw_dsc);
  return fill->opa >= LV_OPA_MAX && fill->grad.dir == LV_GRAD_DIR_NONE;
}

int32_t covered_radius(const lv_draw_task_t* task) {
  const auto* fill = static_cast<const lv_draw_fill_dsc_t*>(task->draw_dsc);
  if (fill->radius <= 0) return 0;
  const int32_t half = LV_MIN(lv_area_get_width(&task->area), lv_area_get_height(&task->area)) / 2;
  return LV_MIN(static_cast<int32_t>(fill->radius), half);
}

// The rows of `area` an opaque fill covers over their full width: nothing
// drawn before it is seen there.
bool covered_rows(const Entry& entry, const lv_area_t& area, int32_t* first, int32_t* last) {
  const lv_draw_task_t* task = entry.task;
  if (!opaque_fill(task)) return false;
  if (entry.x1 > area.x1 || entry.x2 < area.x2 || task->area.x1 > area.x1 || task->area.x2 < area.x2) return false;
  const int32_t radius = covered_radius(task);
  *first = LV_MAX(static_cast<int32_t>(entry.y1), task->area.y1 + radius);
  *last = LV_MIN(static_cast<int32_t>(entry.y2), task->area.y2 - radius);
  return *first <= *last;
}

// The ground of a band (the fill that covers all of it) without the parts
// later opaque boxes of the same band paint over anyway: on a page that is
// most of it. On the P4 a fill costs its memory traffic, not its code (V2
// b13: 9 ms for 582,528 px).
constexpr int kMaxHoles = 24;
constexpr int32_t kMinHoleWidth = 48;  // below, the extra blends cost more than the pixels
constexpr int32_t kMinHoleRows = 4;

int add_hole(lv_area_t* holes, int count, const lv_area_t& box, const lv_area_t& clip) {
  lv_area_t hole;
  if (count >= kMaxHoles || box.x1 > box.x2 || box.y1 > box.y2 || !lv_area_intersect(&hole, &box, &clip) ||
      lv_area_get_width(&hole) < kMinHoleWidth || lv_area_get_height(&hole) < kMinHoleRows) {
    return count;
  }
  holes[count] = hole;
  return count + 1;
}

void draw_ground(lv_draw_task_t* ground, const lv_area_t& band, const uint16_t* order, uint32_t count) {
  lv_area_t holes[kMaxHoles];
  int hole_count = 0;
  for (uint32_t n = 0; n < count && hole_count < kMaxHoles; ++n) {
    const Entry& entry = g_entries[order[n]];
    if (!opaque_fill(entry.task)) continue;
    const lv_area_t own = {entry.x1, entry.y1, entry.x2, entry.y2};
    lv_area_t clip;
    if (!lv_area_intersect(&clip, &own, &band)) continue;
    // A rounded box is full in the cross between its corners.
    const lv_area_t& a = entry.task->area;
    const int32_t r = covered_radius(entry.task);
    hole_count = add_hole(holes, hole_count, {a.x1, a.y1 + r, a.x2, a.y2 - r}, clip);
    if (r) hole_count = add_hole(holes, hole_count, {a.x1 + r, a.y1, a.x2 - r, a.y2}, clip);
  }
  const auto* fill = static_cast<const lv_draw_fill_dsc_t*>(ground->draw_dsc);
  lv_draw_sw_blend_dsc_t blend;
  lv_memzero(&blend, sizeof(blend));
  blend.color = fill->color;
  blend.opa = LV_OPA_COVER;
  lv_area_t part;
  blend.blend_area = &part;
  // Rows between two edges of holes share the same holes.
  int32_t y = band.y1;
  while (y <= band.y2) {
    int32_t end = band.y2;
    for (int i = 0; i < hole_count; ++i) {
      if (holes[i].y1 > y) end = LV_MIN(end, holes[i].y1 - 1);
      if (holes[i].y2 >= y) end = LV_MIN(end, holes[i].y2);
    }
    int32_t x = band.x1;
    while (x <= band.x2) {
      // The hole at x ends the run of ground; the next one to its right starts the next.
      int32_t next = band.x2 + 1;
      int32_t past = x;
      for (int i = 0; i < hole_count; ++i) {
        if (holes[i].y1 > y || holes[i].y2 < y || holes[i].x2 < x) continue;
        if (holes[i].x1 <= x) past = LV_MAX(past, holes[i].x2 + 1);
        else next = LV_MIN(next, holes[i].x1);
      }
      if (past > x) {
        x = past;
        continue;
      }
      part = {x, y, next - 1, end};
      lv_draw_sw_blend(ground, &blend);
      g_stats.ground_px += static_cast<uint32_t>((next - x) * (end - y + 1));
      x = next;
    }
    y = end + 1;
  }
}

void flush_band(const lv_area_t& band, uint8_t* pixels, bool last) {
  lv_area_t area = band;
  lv_area_move(&area, g_display->offset_x, g_display->offset_y);
  g_display->flushing = 1;
  g_display->flushing_last = last ? 1 : 0;
  g_flushing = true;
  lv_display_send_event(g_display, LV_EVENT_FLUSH_START, &area);
  const uint32_t started = display_flush_gate::clock_us();
  if (g_display->flush_cb) g_display->flush_cb(g_display, &area, pixels);
  g_stats.flush_us += display_flush_gate::clock_us() - started;
  lv_display_send_event(g_display, LV_EVENT_FLUSH_FINISH, &area);
  g_flushing = false;
}

// Draws and flushes the walked area band by band, then gives LVGL's tasks back.
void draw_area(lv_layer_t* layer) {
  collect(layer, true);
  finish_child_layers();

  const lv_area_t area = layer->buf_area;
  const int32_t width = lv_area_get_width(&area);
  const int32_t height = lv_area_get_height(&area);
  const lv_color_format_t format = layer->color_format;
  const uint32_t stride = lv_draw_buf_width_to_stride(width, format);
  const int32_t rows = LV_MAX(1, LV_MIN(height, static_cast<int32_t>(g_band_bytes / stride)));
  const int32_t bands = (height + rows - 1) / rows;

  // Where each band starts in the list: at the last opaque fill covering it.
  uint16_t start[kMaxBands];
  bool grounded[kMaxBands];
  uint16_t amount[kMaxBands + 1];
  const int32_t listed = LV_MIN(bands, kMaxBands);
  memset(start, 0, sizeof(start));
  memset(grounded, 0, sizeof(grounded));
  memset(amount, 0, sizeof(amount));
  const auto band_of = [&](int32_t y) { return LV_CLAMP(0, (y - area.y1) / rows, listed - 1); };
  for (uint32_t i = 0; i < g_count; ++i) {
    int32_t first = 0;
    int32_t last = 0;
    if (!covered_rows(g_entries[i], area, &first, &last)) continue;
    for (int32_t b = band_of(LV_MAX(first, area.y1)); b <= band_of(LV_MIN(last, area.y2)); ++b) {
      const int32_t y1 = area.y1 + b * rows;
      const int32_t y2 = LV_MIN(y1 + rows - 1, area.y2);
      if (first > y1 || last < y2) continue;
      start[b] = static_cast<uint16_t>(i);
      grounded[b] = true;
    }
  }
  uint32_t total = 0;
  for (uint32_t i = 0; i < g_count; ++i) {
    const Entry& entry = g_entries[i];
    if (entry.y1 > entry.y2 || entry.y2 < area.y1 || entry.y1 > area.y2) continue;
    const int32_t to = band_of(LV_MIN(static_cast<int32_t>(entry.y2), area.y2));
    for (int32_t b = band_of(LV_MAX(static_cast<int32_t>(entry.y1), area.y1)); b <= to; ++b) {
      if (i < start[b]) {
        ++g_stats.kept_out;
        continue;
      }
      ++amount[b + 1];
      ++total;
    }
  }
  bool ordered = bands <= kMaxBands && total <= 0xFFFF;
  if (ordered && total > g_order_capacity) {
    uint16_t* grown = static_cast<uint16_t*>(lv_realloc(g_order, total * 2 * sizeof(uint16_t)));
    if (grown) {
      g_order = grown;
      g_order_capacity = total * 2;
    } else {
      ordered = false;
    }
  }
  if (ordered) {
    uint16_t at[kMaxBands];
    for (int32_t b = 0; b < listed; ++b) {
      amount[b + 1] = static_cast<uint16_t>(amount[b + 1] + amount[b]);
      at[b] = amount[b];
    }
    for (uint32_t i = 0; i < g_count; ++i) {
      const Entry& entry = g_entries[i];
      if (entry.y1 > entry.y2 || entry.y2 < area.y1 || entry.y1 > area.y2) continue;
      const int32_t to = band_of(LV_MIN(static_cast<int32_t>(entry.y2), area.y2));
      for (int32_t b = band_of(LV_MAX(static_cast<int32_t>(entry.y1), area.y1)); b <= to; ++b) {
        if (i >= start[b]) g_order[at[b]++] = static_cast<uint16_t>(i);
      }
    }
  }

  lv_draw_buf_t* const walked = layer->draw_buf;
  lv_draw_buf_t picture;
  for (int32_t b = 0; b < bands; ++b) {
    lv_area_t band = {area.x1, area.y1 + b * rows, area.x2, LV_MIN(area.y1 + (b + 1) * rows - 1, area.y2)};
    uint8_t* pixels = g_band[g_next_band];
    if (g_band[1]) {
      g_next_band ^= 1U;
    } else {
      display_flush_gate::settle();  // the only band may still be copied
    }
    const uint32_t started = display_flush_gate::clock_us();
    lv_draw_buf_init(&picture, width, lv_area_get_height(&band), format, stride, pixels, g_band_bytes);
    layer->draw_buf = &picture;
    layer->buf_area = band;
    layer->phy_clip_area = band;
    layer->_clip_area = band;
    const uint32_t from = ordered ? amount[b] : 0;
    const uint32_t to = ordered ? amount[b + 1] : g_count;
    for (uint32_t n = from; n < to; ++n) {
      const Entry& entry = g_entries[ordered ? g_order[n] : n];
      const lv_area_t clip = {entry.x1, entry.y1, entry.x2, entry.y2};
      if (!lv_area_intersect(&entry.task->clip_area, &clip, &band)) continue;
      if (ordered && n == from && grounded[b]) {
        draw_ground(entry.task, band, g_order + from + 1, to - from - 1);
      } else {
        draw(entry.task);
      }
      ++g_stats.drawn;
    }
    g_stats.draw_us += display_flush_gate::clock_us() - started;
    ++g_stats.bands;
    flush_band(band, pixels, g_display->last_area && b == bands - 1);
  }
  g_stats.tasks += g_count;

  layer->draw_buf = walked;
  layer->buf_area = area;
  layer->phy_clip_area = area;
  layer->_clip_area = area;
  for (uint32_t i = 0; i < g_count; ++i) {
    g_entries[i].task->state = LV_DRAW_TASK_STATE_FINISHED;
    lv_draw_cleanup_task(g_entries[i].task);
  }
  g_count = 0;
}

// Any area of this frame needs more than one band.
bool needs_bands(const lv_display_t* display) {
  for (uint32_t i = 0; i < display->inv_p; ++i) {
    if (display->inv_area_joined[i]) continue;
    const lv_area_t& area = display->inv_areas[i];
    const uint32_t stride = lv_draw_buf_width_to_stride(lv_area_get_width(&area), display->color_format);
    if (stride * static_cast<uint32_t>(lv_area_get_height(&area)) > g_band_bytes) return true;
  }
  return false;
}

void render_start(lv_event_t*) {
  g_active = false;
  lv_draw_buf_t* buffer = g_display->buf_act;
  const lv_draw_unit_t* unit = LV_GLOBAL_DEFAULT()->draw_info.unit_head;
  if (!g_band[0] || !buffer || buffer != g_display->buf_1 || g_display->buf_2 || buffer->data != g_band[0] ||
      g_display->render_mode != LV_DISPLAY_RENDER_MODE_PARTIAL || !unit || unit->next ||
      lv_color_format_has_alpha(g_display->color_format) || !g_display->layer_head || !needs_bands(g_display) ||
      (g_blocked && g_blocked())) {
    return;
  }
  // The band may still be copied from the last frame; LVGL's own frames wait
  // for that in the draw dispatch, this one before its first band.
  g_active = true;
  g_layer = g_display->layer_head;
  g_real_data = buffer->data;
  g_real_size = buffer->data_size;
  buffer->data = nullptr;
  buffer->data_size = lv_draw_buf_width_to_stride(lv_display_get_horizontal_resolution(g_display),
                                                  g_display->color_format) *
                          static_cast<uint32_t>(lv_display_get_vertical_resolution(g_display)) +
                      LV_DRAW_BUF_ALIGN;
  g_count = 0;
  g_next_band = 0;
  const uint32_t frames = g_stats.frames + 1;
  g_stats = Stats{};
  g_stats.frames = frames;
}

void render_ready(lv_event_t*) {
  if (!g_active) return;
  lv_draw_buf_t* buffer = g_display->buf_1;
  buffer->data = g_real_data;
  buffer->data_size = g_real_size;
  g_active = false;
}

int32_t (*g_next_dispatch)(lv_draw_unit_t*, lv_layer_t*) = nullptr;

int32_t list_dispatch(lv_draw_unit_t* unit, lv_layer_t* layer) {
  int32_t result = 0;
  return take(layer, &result) ? result : g_next_dispatch(unit, layer);
}

}  // namespace

void set_bands(void* first, void* second, size_t bytes) {
  g_band[0] = static_cast<uint8_t*>(first);
  g_band[1] = first ? static_cast<uint8_t*>(second) : nullptr;
  g_band_bytes = first ? bytes : 0;
  g_next_band = 0;
}

void set_blocked(bool (*blocked)()) { g_blocked = blocked; }

void attach(lv_display_t* display) {
  if (!display || g_display) return;
  lv_draw_unit_t* unit = LV_GLOBAL_DEFAULT()->draw_info.unit_head;
  if (!unit || unit->next || !unit->dispatch_cb) return;
  g_display = display;
  g_next_dispatch = unit->dispatch_cb;
  unit->dispatch_cb = list_dispatch;
  lv_display_add_event_cb(display, render_start, LV_EVENT_RENDER_START, nullptr);
  lv_display_add_event_cb(display, render_ready, LV_EVENT_RENDER_READY, nullptr);
}

bool take(lv_layer_t* layer, int32_t* result) {
  if (!g_active || layer != g_layer) return false;
  *result = LV_DRAW_UNIT_IDLE;
  if (layer->all_tasks_added) {
    draw_area(layer);
  } else {
    collect(layer, false);
  }
  return true;
}

bool flushed(const uint8_t* pixels) { return g_active && !g_flushing && !pixels; }

bool whole_area_event() { return g_active && !g_flushing; }

const Stats& stats() { return g_stats; }

}  // namespace frame_list
