#include "src/ui/shared/kept_shadow.h"

#include <lvgl_private.h>
#include <string.h>

namespace kept_shadow {

#if defined(LV_DRAW_SW_SHADOW_CACHE_SIZE) && LV_DRAW_SW_SHADOW_CACHE_SIZE > 0 && LV_DRAW_SW_COMPLEX

namespace {

// Shadows kept at once: the popup card's, a few menus' and the screensaver
// tiles' (whole and half rows).
constexpr int kMaxSets = 6;
// Rows of a side strip blended at once (a band is taller only on narrow areas).
constexpr int32_t kStripRows = 64;

// What the corners computed here depend on besides their size and radius
// (find()); all zero for a corner taken from LVGL's cache.
struct Shape {
  bool own;   // computed here, not taken from LVGL's cache
  bool cut;   // without the part under the card (a translucent card)
  int32_t w;  // the blurred box, no larger than its corners see
  int32_t h;
  int32_t width;
  int32_t spread;
  int32_t ofs_x;
  int32_t ofs_y;
  int32_t r_bg;
};

bool same(const Shape& a, const Shape& b) {
  return a.own == b.own && a.cut == b.cut && a.w == b.w && a.h == b.h && a.width == b.width &&
         a.spread == b.spread && a.ofs_x == b.ofs_x && a.ofs_y == b.ofs_y && a.r_bg == b.r_bg;
}

}  // namespace

// LVGL's corner blur of one shadow (lv_draw_sw_box_shadow's sh_buf, size x
// size) laid out as each part of the shadow reads it: top right as LVGL keeps
// it, bottom right with its rows from the end, the left corners mirrored, and
// the side strips as kStripRows copies of the row LVGL repeats on every line,
// `side` the value of each row of the top and bottom side, from its edge.
struct Set {
  int32_t size;
  int32_t radius;
  Shape shape;
  uint32_t used;
  uint8_t* data;
  const uint8_t* top_right;
  const uint8_t* bottom_right;
  const uint8_t* top_left;
  const uint8_t* bottom_left;
  const uint8_t* right;
  const uint8_t* left;
  const uint8_t* side;
};

namespace {

Set g_sets[kMaxSets] = {};
uint32_t g_use = 0;
Stats g_stats = {};

uint32_t set_bytes(int32_t size) {
  return static_cast<uint32_t>(size) * static_cast<uint32_t>(size) * 4U +
         (2U * static_cast<uint32_t>(kStripRows) + 1U) * static_cast<uint32_t>(size);
}

void release(Set& set) {
  if (!set.data) return;
  g_stats.bytes -= set_bytes(set.size);
  lv_free(set.data);
  set.data = nullptr;
}

bool build(Set& set, int32_t size, int32_t radius, const uint8_t* blur) {
  const uint32_t square = static_cast<uint32_t>(size) * static_cast<uint32_t>(size);
  uint8_t* data = static_cast<uint8_t*>(lv_malloc(set_bytes(size)));
  if (!data) return false;
  uint8_t* top_right = data;
  uint8_t* bottom_right = top_right + square;
  uint8_t* top_left = bottom_right + square;
  uint8_t* bottom_left = top_left + square;
  uint8_t* right = bottom_left + square;
  uint8_t* left = right + kStripRows * size;
  uint8_t* side = left + kStripRows * size;
  for (int32_t row = 0; row < size; ++row) {
    for (int32_t col = 0; col < size; ++col) {
      const uint8_t value = blur[row * size + col];
      top_right[row * size + col] = value;
      bottom_right[(size - 1 - row) * size + col] = value;
      top_left[row * size + (size - 1 - col)] = value;
      bottom_left[(size - 1 - row) * size + (size - 1 - col)] = value;
    }
    side[row] = blur[row * size];
  }
  for (int32_t row = 0; row < kStripRows; ++row) {
    memcpy(right + row * size, top_right + (size - 1) * size, size);
    memcpy(left + row * size, top_left + (size - 1) * size, size);
  }
  set.size = size;
  set.radius = radius;
  set.data = data;
  set.top_right = top_right;
  set.bottom_right = bottom_right;
  set.top_left = top_left;
  set.bottom_left = bottom_left;
  set.right = right;
  set.left = left;
  set.side = side;
  set.shape = {};
  g_stats.bytes += set_bytes(size);
  ++g_stats.built;
  return true;
}

// lv_draw_sw_box_shadow's shadow_blur_corner(): a box blur of the corner over
// `sw` pixels, first along the rows, then down the columns. `line` holds one
// row. Every rounding as in LVGL.
constexpr int32_t kUpscaleShift = 6;

void blur_corner(int32_t size, int32_t sw, uint16_t* buf, uint16_t* line) {
  int32_t s_left = sw >> 1;
  const int32_t s_right = sw >> 1;
  if ((sw & 1) == 0) s_left--;
  uint16_t* row = buf;
  for (int32_t y = 0; y < size; ++y, row += size) {
    int32_t v = row[size - 1] * sw;
    for (int32_t x = size - 1; x >= 0; --x) {
      line[x] = static_cast<uint16_t>(v);
      if (x + s_right < size) v -= row[x + s_right];
      v += x - s_left - 1 < 0 ? row[0] : row[x - s_left - 1];
    }
    memcpy(row, line, static_cast<size_t>(size) * sizeof(uint16_t));
  }
  const uint32_t max_v = static_cast<uint32_t>(LV_OPA_COVER) << kUpscaleShift;
  const uint32_t max_v_div = max_v / static_cast<uint32_t>(sw);
  for (int32_t i = 0; i < size * size; ++i) {
    if (buf[i] == 0) continue;
    buf[i] = static_cast<uint16_t>(buf[i] == max_v ? max_v_div : buf[i] / static_cast<uint32_t>(sw));
  }
  for (int32_t x = 0; x < size; ++x) {
    uint16_t* column = buf + x;
    int32_t v = column[0] * sw;
    for (int32_t y = 0; y < size; ++y) {
      line[y] = static_cast<uint16_t>(v < 0 ? 0 : (v >> kUpscaleShift));
      v -= y - s_right <= 0 ? column[y * size] : column[(y - s_right) * size];
      v += column[(y + s_left + 1 < size ? y + s_left + 1 : size - 1) * size];
    }
    for (int32_t y = 0; y < size; ++y) column[y * size] = line[y];
  }
}

// lv_draw_sw_box_shadow's shadow_draw_corner_buf(): the top right corner of a
// w x h box with radius r, blurred twice over half the shadow's width each.
// size * size values in the low bytes of `buf`.
bool draw_corner(int32_t w, int32_t h, int32_t width, int32_t r, int32_t size, uint16_t* buf) {
  uint16_t* line = static_cast<uint16_t*>(lv_malloc(static_cast<size_t>(size) * sizeof(uint16_t)));
  if (!line) return false;
  lv_area_t box;
  box.x2 = width / 2 + r - 1 - ((width & 1) ? 0 : 1);
  box.y1 = width / 2 + 1;
  box.x1 = box.x2 - w;
  box.y2 = box.y1 + h;
  lv_draw_sw_mask_radius_param_t mask;
  lv_draw_sw_mask_radius_init(&mask, &box, r, false);
  int32_t sw = width == 1 ? 1 : width >> 1;
  uint8_t* mask_line = reinterpret_cast<uint8_t*>(line);
  uint16_t* row = buf;
  for (int32_t y = 0; y < size; ++y, row += size) {
    memset(mask_line, 0xff, static_cast<size_t>(size));
    if (mask.dsc.cb(mask_line, 0, y, size, &mask) == LV_DRAW_SW_MASK_RES_TRANSP) {
      memset(row, 0, static_cast<size_t>(size) * sizeof(uint16_t));
      continue;
    }
    for (int32_t x = 0; x < size; ++x) row[x] = static_cast<uint16_t>((mask_line[x] << kUpscaleShift) / sw);
  }
  lv_draw_sw_mask_free_param(&mask);
  if (sw == 1) {
    for (int32_t i = 0; i < size * size; ++i) buf[i] = static_cast<uint16_t>(buf[i] >> kUpscaleShift);
    if (width == 1) {
      lv_free(line);
      return true;
    }
  } else {
    blur_corner(size, sw, buf, line);
    sw += width & 1;
    if (sw > 1) {
      const uint32_t max_v_div = (static_cast<uint32_t>(LV_OPA_COVER) << kUpscaleShift) / static_cast<uint32_t>(sw);
      for (int32_t i = 0; i < size * size; ++i) {
        if (buf[i] == 0) continue;
        buf[i] = static_cast<uint16_t>(buf[i] == LV_OPA_COVER ? max_v_div
                                                             : (static_cast<uint32_t>(buf[i]) << kUpscaleShift) /
                                                                   static_cast<uint32_t>(sw));
      }
      blur_corner(size, sw, buf, line);
    }
  }
  lv_free(line);
  return true;
}

// Takes the part under a translucent card out of one corner whose top left
// is at (x, y): LVGL masks every row of its shadow the same way.
void cut_corner(uint8_t* corner, int32_t size, int32_t x, int32_t y, void** masks) {
  for (int32_t row = 0; row < size; ++row, corner += size) {
    if (lv_draw_sw_mask_apply(masks, corner, x, y + row, size) == LV_DRAW_SW_MASK_RES_TRANSP) {
      memset(corner, 0, static_cast<size_t>(size));
    }
  }
}

// A set whose corners LVGL's cache does not give: too large for it, or cut
// for a translucent card. Both only depend on the shape.
bool build_own(Set& set, int32_t size, int32_t radius, const Shape& shape) {
  const int32_t count = size * size;
  uint16_t* wide = static_cast<uint16_t*>(lv_malloc(static_cast<size_t>(count) * sizeof(uint16_t)));
  if (!wide) return false;
  bool ok = draw_corner(shape.w, shape.h, shape.width, radius, size, wide);
  if (ok) {
    uint8_t* blur = reinterpret_cast<uint8_t*>(wide);
    for (int32_t i = 0; i < count; ++i) blur[i] = static_cast<uint8_t>(wide[i]);
    ok = build(set, size, radius, blur);
  }
  lv_free(wide);
  if (!ok) return false;
  set.shape = shape;
  if (!shape.cut) return true;
  // The blurred box at (0, 0), the shadow around it and the card in it.
  const int32_t edge = shape.width / 2 + 1;
  const lv_area_t a = {-edge, -edge, shape.w - 1 + edge, shape.h - 1 + edge};
  lv_area_t bg = {shape.spread - shape.ofs_x, shape.spread - shape.ofs_y, shape.w - 1 - shape.spread - shape.ofs_x,
                  shape.h - 1 - shape.spread - shape.ofs_y};
  lv_area_increase(&bg, -1, -1);
  lv_draw_sw_mask_radius_param_t mask;
  lv_draw_sw_mask_radius_init(&mask, &bg, shape.r_bg, true);
  void* masks[2] = {&mask, nullptr};
  cut_corner(const_cast<uint8_t*>(set.top_right), size, a.x2 - size + 1, a.y1, masks);
  cut_corner(const_cast<uint8_t*>(set.bottom_right), size, a.x2 - size + 1, a.y2 - size + 1, masks);
  cut_corner(const_cast<uint8_t*>(set.top_left), size, a.x1, a.y1, masks);
  cut_corner(const_cast<uint8_t*>(set.bottom_left), size, a.x1, a.y2 - size + 1, masks);
  lv_draw_sw_mask_free_param(&mask);
  return true;
}

// The geometry lv_draw_sw_box_shadow computes for a task.
struct Geometry {
  lv_area_t shadow;  // its bounding box
  lv_area_t bg;      // the background, 1 px smaller
  int32_t r_bg;
  int32_t r_sh;
  int32_t size;      // the corner size
  int32_t w_half;
  int32_t h_half;
};

int32_t clamp_radius(int32_t radius, const lv_area_t& area) {
  const int32_t short_side = LV_MIN(lv_area_get_width(&area), lv_area_get_height(&area));
  return radius > (short_side >> 1) ? (short_side >> 1) : radius;
}

Geometry geometry(const lv_draw_task_t* task) {
  const auto* dsc = static_cast<const lv_draw_box_shadow_dsc_t*>(task->draw_dsc);
  const lv_area_t& coords = task->area;
  const lv_area_t core = {coords.x1 + dsc->ofs_x - dsc->spread, coords.y1 + dsc->ofs_y - dsc->spread,
                          coords.x2 + dsc->ofs_x + dsc->spread, coords.y2 + dsc->ofs_y + dsc->spread};
  Geometry g;
  g.shadow = {core.x1 - dsc->width / 2 - 1, core.y1 - dsc->width / 2 - 1, core.x2 + dsc->width / 2 + 1,
              core.y2 + dsc->width / 2 + 1};
  g.bg = coords;
  lv_area_increase(&g.bg, -1, -1);
  g.r_bg = clamp_radius(dsc->radius, g.bg);
  g.r_sh = clamp_radius(dsc->radius, core);
  g.size = dsc->width + g.r_sh;
  g.w_half = g.shadow.x1 + lv_area_get_width(&g.shadow) / 2;
  g.h_half = g.shadow.y1 + lv_area_get_height(&g.shadow) / 2;
  return g;
}

// The largest corner kept (its four images take 4 x 96 x 96 bytes).
constexpr int32_t kMaxCorner = 96;

// Whether the card's edge runs straight along the shadow's sides, so what
// they show lies above, below or beside the card.
bool straight_sides(const Geometry& g) {
  const lv_area_t& a = g.shadow;
  return g.bg.x1 + g.r_bg <= a.x1 + g.size && g.bg.x2 - g.r_bg >= a.x2 - g.size &&
         g.bg.y1 + g.r_bg <= a.y1 + g.size && g.bg.y2 - g.r_bg >= a.y2 - g.size;
}

// What a corner computed here depends on. The box counts only as far as a
// corner can see it, so all tiles above that size share one set. False when a
// translucent card's edge is round where the shadow's sides run (a corner
// smaller than the card's): LVGL draws that.
bool own_shape(const lv_draw_box_shadow_dsc_t& dsc, const Geometry& g, Shape& shape) {
  const lv_area_t& a = g.shadow;
  const int32_t edge = dsc.width / 2 + 1;
  shape.own = true;
  shape.cut = !dsc.bg_cover;
  shape.width = dsc.width;
  if (shape.cut) {
    if (!straight_sides(g)) return false;
    shape.spread = dsc.spread;
    shape.ofs_x = dsc.ofs_x;
    shape.ofs_y = dsc.ofs_y;
    shape.r_bg = g.r_bg;
  }
  const int32_t far = 2 * g.size + 2 * LV_MAX(LV_ABS(dsc.ofs_x), LV_ABS(dsc.ofs_y)) + 2 * LV_ABS(dsc.spread) + 8;
  shape.w = LV_MIN(lv_area_get_width(&a) - 2 * edge, far);
  shape.h = LV_MIN(lv_area_get_height(&a) - 2 * edge, far);
  return true;
}

// A part of the shadow in the task's clip area, unless the background covers
// it (lv_draw_sw_box_shadow skips such parts).
bool shows(const lv_draw_task_t* task, const Geometry& g, const lv_area_t& part, lv_area_t& shown) {
  return lv_area_intersect(&shown, &part, &task->clip_area) && !lv_area_is_in(&shown, &g.bg, g.r_bg);
}

// A part blended in one step from its kept values, the image's top left at
// (x, y); LVGL blends the same values row by row.
void blend_masked(lv_draw_task_t* task, const lv_draw_box_shadow_dsc_t* dsc, const lv_area_t& shown,
                  const uint8_t* image, int32_t x, int32_t y, int32_t stride, int32_t rows) {
  const lv_area_t image_area = {x, y, x + stride - 1, y + rows - 1};
  lv_draw_sw_blend_dsc_t blend;
  lv_memzero(&blend, sizeof(blend));
  blend.color = dsc->color;
  blend.opa = dsc->opa;
  blend.mask_buf = image;
  blend.mask_area = &image_area;
  blend.mask_stride = stride;
  blend.mask_res = LV_DRAW_SW_MASK_RES_CHANGED;
  blend.blend_area = &shown;
  lv_draw_sw_blend(task, &blend);
}

// A side strip: the same row on every line, kStripRows lines per blend.
void blend_strip(lv_draw_task_t* task, const lv_draw_box_shadow_dsc_t* dsc, const lv_area_t& shown,
                 const uint8_t* strip, int32_t x, int32_t size) {
  for (int32_t y = shown.y1; y <= shown.y2; y += kStripRows) {
    const lv_area_t part = {shown.x1, y, shown.x2, LV_MIN(y + kStripRows - 1, shown.y2)};
    blend_masked(task, dsc, part, strip, x, y, size, kStripRows);
  }
}

// The top or bottom side: one value per row (the corner blur's first column,
// counted from that edge), blended as the row's opacity like LVGL does.
void blend_side(lv_draw_task_t* task, const lv_draw_box_shadow_dsc_t* dsc, const lv_area_t& shown,
                const uint8_t* side, int32_t edge_y, bool top) {
  const bool cover = dsc->opa > LV_OPA_MAX;
  lv_area_t row = shown;
  lv_draw_sw_blend_dsc_t blend;
  lv_memzero(&blend, sizeof(blend));
  blend.color = dsc->color;
  blend.blend_area = &row;
  for (int32_t y = shown.y1; y <= shown.y2; ++y) {
    const uint8_t value = side[top ? y - edge_y : edge_y - y];
    blend.opa = cover ? value : static_cast<lv_opa_t>((static_cast<int32_t>(value) * dsc->opa) >> 8);
    row.y1 = y;
    row.y2 = y;
    lv_draw_sw_blend(task, &blend);
  }
}

}  // namespace

const Set* find(const lv_draw_task_t* task) {
  if (task->type != LV_DRAW_TASK_TYPE_BOX_SHADOW) return nullptr;
  const auto* dsc = static_cast<const lv_draw_box_shadow_dsc_t*>(task->draw_dsc);
  if (!dsc || dsc->width <= 0) {
    ++g_stats.lvgl;
    return nullptr;
  }
  const Geometry g = geometry(task);
  // A centre the card does not cover LVGL draws with its own masks.
  const lv_area_t centre = {g.shadow.x1 + g.size, LV_MIN(g.shadow.y1 + g.size, g.h_half + 1), g.shadow.x2 - g.size,
                            LV_MAX(g.shadow.y2 - g.size, g.h_half)};
  if (g.size <= 0 || g.size > kMaxCorner ||
      (centre.x1 <= centre.x2 && centre.y1 <= centre.y2 && !lv_area_is_in(&centre, &g.bg, g.r_bg))) {
    ++g_stats.lvgl;
    return nullptr;
  }
  const lv_draw_sw_shadow_cache_t& cache = LV_GLOBAL_DEFAULT()->sw_shadow_cache;
  Shape shape = {};
  // LVGL keeps only corners that fit its cache and masks a translucent
  // card's shadow anew: the S3's cache holds 48 x 48, its screensaver tiles
  // need 56, so each of the 13 pieces of a frame blurred the corner again
  // (b6: 52 of 212 ms).
  if (!dsc->bg_cover || static_cast<uint32_t>(g.size) * static_cast<uint32_t>(g.size) >= sizeof(cache.cache)) {
    if (!own_shape(*dsc, g, shape)) {
      ++g_stats.lvgl;
      return nullptr;
    }
  }
  Set* oldest = nullptr;
  for (Set& set : g_sets) {
    if (set.data && set.size == g.size && set.radius == g.r_sh && same(set.shape, shape)) {
      set.used = ++g_use;
      return &set;
    }
    if (!oldest || !set.data || (oldest->data && set.used < oldest->used)) oldest = &set;
  }
  // The blur LVGL computed for this corner, once it has drawn a band of it.
  if (!shape.own && (cache.cache_size != g.size || cache.cache_r != g.r_sh)) {
    ++g_stats.lvgl;
    return nullptr;
  }
  release(*oldest);
  if (!(shape.own ? build_own(*oldest, g.size, g.r_sh, shape) : build(*oldest, g.size, g.r_sh, cache.cache))) {
    ++g_stats.lvgl;
    return nullptr;
  }
  oldest->used = ++g_use;
  return oldest;
}

// lv_draw_sw_box_shadow's parts in its order, each in one blend (the top and
// bottom side one per row, as LVGL); the bounds are LVGL's, so no part
// overlaps another and each pixel gets LVGL's value.
void draw(lv_draw_task_t* task, const Set& set) {
  ++g_stats.drawn;
  const auto* dsc = static_cast<const lv_draw_box_shadow_dsc_t*>(task->draw_dsc);
  const Geometry g = geometry(task);
  lv_area_t shown;
  if (!lv_area_intersect(&shown, &g.shadow, &task->clip_area)) return;
  const lv_area_t& a = g.shadow;
  const int32_t s = set.size;
  // Nothing of the shadow shows under the card: a translucent one has it cut
  // out, an opaque one is painted over it next. Three quarters of a popup
  // card's shadow lay there (V2: 6-8 % of an open popup's frame).
  const bool trim = set.shape.cut || (dsc->bg_cover && straight_sides(g));
  // A corner in two steps: the rows the card's edge is round or absent in,
  // then only what lies beside the card.
  const auto corner = [&](const lv_area_t& part, const uint8_t* image, int32_t x, int32_t y, bool top, bool right) {
    if (!shows(task, g, part, shown)) return;
    if (!trim) {
      blend_masked(task, dsc, shown, image, x, y, s, s);
      return;
    }
    lv_area_t outer = shown;
    lv_area_t beside = shown;
    if (top) {
      outer.y2 = LV_MIN(outer.y2, g.bg.y1 + g.r_bg);
      beside.y1 = LV_MAX(beside.y1, outer.y2 + 1);
    } else {
      outer.y1 = LV_MAX(outer.y1, g.bg.y2 - g.r_bg);
      beside.y2 = LV_MIN(beside.y2, outer.y1 - 1);
    }
    if (right) beside.x1 = LV_MAX(beside.x1, g.bg.x2 + 1);
    else beside.x2 = LV_MIN(beside.x2, g.bg.x1 - 1);
    if (outer.y1 <= outer.y2) blend_masked(task, dsc, outer, image, x, y, s, s);
    if (beside.y1 <= beside.y2 && beside.x1 <= beside.x2) blend_masked(task, dsc, beside, image, x, y, s, s);
  };
  corner({LV_MAX(a.x2 - s + 1, g.w_half), a.y1, a.x2, LV_MIN(a.y1 + s - 1, g.h_half)}, set.top_right, a.x2 - s + 1,
         a.y1, true, true);
  corner({LV_MAX(a.x2 - s + 1, g.w_half), LV_MAX(a.y2 - s + 1, g.h_half + 1), a.x2, a.y2}, set.bottom_right,
         a.x2 - s + 1, a.y2 - s + 1, false, true);
  if (shows(task, g, {a.x1 + s, a.y1, a.x2 - s, LV_MIN(a.y1 + s - 1, g.h_half)}, shown)) {
    if (trim) shown.y2 = LV_MIN(shown.y2, g.bg.y1 - 1);
    blend_side(task, dsc, shown, set.side, a.y1, true);
  }
  if (shows(task, g, {a.x1 + s, LV_MAX(a.y2 - s + 1, g.h_half + 1), a.x2 - s, a.y2}, shown)) {
    if (trim) shown.y1 = LV_MAX(shown.y1, g.bg.y2 + 1);
    blend_side(task, dsc, shown, set.side, a.y2, false);
  }
  if (shows(task, g, {LV_MAX(a.x2 - s + 1, g.w_half), LV_MIN(a.y1 + s, g.h_half + 1), a.x2, LV_MAX(a.y2 - s, g.h_half)},
            shown)) {
    if (trim) shown.x1 = LV_MAX(shown.x1, g.bg.x2 + 1);
    if (shown.x1 <= shown.x2) blend_strip(task, dsc, shown, set.right, a.x2 - s + 1, s);
  }
  if (shows(task, g, {a.x1, LV_MIN(a.y1 + s, g.h_half + 1), LV_MIN(a.x1 + s - 1, g.w_half - 1), LV_MAX(a.y2 - s, g.h_half)},
            shown)) {
    if (trim) shown.x2 = LV_MIN(shown.x2, g.bg.x1 - 1);
    if (shown.x1 <= shown.x2) blend_strip(task, dsc, shown, set.left, a.x1, s);
  }
  corner({a.x1, a.y1, LV_MIN(a.x1 + s - 1, g.w_half - 1), LV_MIN(a.y1 + s - 1, g.h_half)}, set.top_left, a.x1, a.y1,
         true, false);
  corner({a.x1, LV_MAX(a.y2 - s + 1, g.h_half + 1), LV_MIN(a.x1 + s - 1, g.w_half - 1), a.y2}, set.bottom_left, a.x1,
         a.y2 - s + 1, false, false);
}

Stats stats() {
  Stats out = g_stats;
  out.sets = 0;
  for (const Set& set : g_sets) out.sets += set.data ? 1 : 0;
  return out;
}

#else

struct Set {};

const Set* find(const lv_draw_task_t*) { return nullptr; }
void draw(lv_draw_task_t*, const Set&) {}
Stats stats() { return {}; }

#endif

}  // namespace kept_shadow
