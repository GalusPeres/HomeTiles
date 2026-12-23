#include "src/core/display/layout_paths.h"

#include <lvgl.h>
#include <lvgl_private.h>
#include <string.h>

extern "C" {
// Weak: a build without the linker options has no such names.
void __real_lv_obj_mark_layout_as_dirty(lv_obj_t* obj) __attribute__((weak));
bool __real_lv_obj_refresh_self_size(lv_obj_t* obj) __attribute__((weak));
void __real_lv_obj_set_layout(lv_obj_t* obj, uint32_t layout) __attribute__((weak));
bool __real_lv_obj_refr_size(lv_obj_t* obj) __attribute__((weak));
void __real_lv_obj_set_parent(lv_obj_t* obj, lv_obj_t* parent) __attribute__((weak));
void __real_lv_obj_align_to(lv_obj_t* obj, const lv_obj_t* base, lv_align_t align, int32_t x_ofs, int32_t y_ofs)
    __attribute__((weak));
void __real_lv_obj_update_layout(const lv_obj_t* obj) __attribute__((weak));
}

namespace layout_paths {
namespace {

// Objects on the ways to the changed ones. Only compared, never read: an
// object may be gone by the time of the walk.
struct Paths {
  static constexpr uint32_t kSlots = 128;  // a power of two
  static constexpr uint32_t kFull = 96;
  const lv_obj_t* slot[kSlots];
  uint8_t used;
  bool all;  // too many: the whole screen

  static uint32_t place(const lv_obj_t* obj) {
    const uint32_t at = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(obj)) >> 2;
    return (at * 2654435761u) >> 25;
  }
  bool noted(const lv_obj_t* obj) const {
    for (uint32_t i = place(obj); slot[i]; i = (i + 1) & (kSlots - 1)) {
      if (slot[i] == obj) return true;
    }
    return false;
  }
  // True when it was noted already.
  bool add(const lv_obj_t* obj) {
    if (all) return true;
    uint32_t i = place(obj);
    for (; slot[i]; i = (i + 1) & (kSlots - 1)) {
      if (slot[i] == obj) return true;
    }
    if (used >= kFull) {
      all = true;
      return true;
    }
    slot[i] = obj;
    ++used;
    return false;
  }
  // The object and everything above it. An object at the address of a deleted
  // one may be noted without its parents, so two noted in a row end the way:
  // LVGL marks every new object, its parent first.
  void add_way(const lv_obj_t* obj) {
    bool noted = false;
    for (; obj && !all; obj = obj->parent) {
      const bool before = add(obj);
      if (before && noted) return;
      noted = before;
    }
  }
  void clear() {
    if (used) memset(slot, 0, sizeof(slot));
    used = 0;
    all = false;
  }
};
static_assert(Paths::kSlots == 128, "place() returns seven bits");

// The screens with changed objects: the active one, the top layer, one that is
// not shown. Free again (no root) once it is laid out. Without a free place a
// screen is not noted and LVGL walks it itself. 0.5 KB each.
struct Screen {
  const lv_obj_t* root;
  Paths ways;
};
constexpr int kScreens = 3;
Screen g_screens[kScreens];
Paths g_later;  // ways the next walk needs, noted during this one
Stats g_stats = {};
bool g_enabled = true;
bool g_walking = false;
bool g_checking = false;
// Every so many walks one visits everything: an object no way led to would
// stay unplaced only until then, and is counted (Stats::missed).
constexpr uint32_t kCheckEvery = 64;

const lv_obj_t* root_of(const lv_obj_t* obj) {
  while (obj && obj->parent) obj = obj->parent;
  return obj;
}

bool has_changes(const lv_obj_t* root) { return root && root->scr_layout_inv; }

// A screen deleted before it was laid out leaves its place taken.
bool exists(const lv_obj_t* root) {
  for (lv_display_t* d = lv_display_get_next(nullptr); d; d = lv_display_get_next(d)) {
    for (uint32_t i = 0; i < d->screen_cnt; ++i) {
      if (d->screens[i] == root) return true;
    }
  }
  return false;
}

// `changed_before`: the screen had marks already. If they are not noted here,
// everything has to be visited.
Screen* screen_of(const lv_obj_t* root, bool changed_before) {
  for (Screen& s : g_screens) {
    if (s.root == root) return &s;
  }
  for (Screen& s : g_screens) {
    if (s.root && exists(s.root)) continue;
    s.root = root;
    s.ways.clear();
    s.ways.all = changed_before;
    return &s;
  }
  return nullptr;
}

void note(const lv_obj_t* obj, bool changed_before) {
  if (!obj || !g_enabled) return;
  if (Screen* screen = screen_of(root_of(obj), changed_before)) screen->ways.add_way(obj);
}

bool has_notes(const lv_obj_t* root) {
  for (const Screen& s : g_screens) {
    if (s.root == root) return true;
  }
  return false;
}

// Every changed object from here down.
void note_changed(const lv_obj_t* obj) {
  if (obj->layout_inv || obj->readjust_scroll_after_layout) note(obj, true);
  const uint32_t count = lv_obj_get_child_count(obj);
  for (uint32_t i = 0; i < count; ++i) note_changed(obj->spec_attr->children[i]);
}

// lv_obj_readjust_scroll() pulls back an object scrolled too far; one that is
// not scrolled has nothing to pull (LVGL adds up its children first).
bool is_scrolled(const lv_obj_t* obj) {
  return (obj->spec_attr && (obj->spec_attr->scroll.x || obj->spec_attr->scroll.y)) ||
         lv_obj_get_style_base_dir(obj, LV_PART_MAIN) == LV_BASE_DIR_RTL;
}

// lv_obj_pos.c layout_update_core(), without the children no way leads to.
void walk(const Paths& ways, lv_obj_t* obj) {
  ++g_stats.visited;
  const uint32_t count = lv_obj_get_child_count(obj);
  for (uint32_t i = 0; i < count; ++i) {
    lv_obj_t* child = obj->spec_attr->children[i];
    if (ways.all || g_checking || ways.noted(child)) walk(ways, child);
  }
  if (g_checking && !ways.all && (obj->layout_inv || obj->readjust_scroll_after_layout) && !ways.noted(obj)) {
    ++g_stats.missed;
  }
  if (obj->layout_inv) {
    obj->layout_inv = 0;
    __real_lv_obj_refr_size(obj);
    lv_obj_refr_pos(obj);
    if (count > 0) lv_layout_apply(obj);
  }
  if (obj->readjust_scroll_after_layout) {
    obj->readjust_scroll_after_layout = 0;
    if (is_scrolled(obj)) lv_obj_readjust_scroll(obj, LV_ANIM_OFF);
  }
}

}  // namespace

const Stats& stats() { return g_stats; }

void set_enabled(bool enabled) {
  g_enabled = enabled;
  g_later.clear();
  for (Screen& s : g_screens) {
    s.root = nullptr;
    s.ways.clear();
  }
}

}  // namespace layout_paths

using namespace layout_paths;

extern "C" {

void __wrap_lv_obj_mark_layout_as_dirty(lv_obj_t* obj) {
  const bool before = has_changes(root_of(obj));
  __real_lv_obj_mark_layout_as_dirty(obj);
  note(obj, before);
}

// These mark inside lv_obj_pos.c, past the wrapper above.
bool __wrap_lv_obj_refresh_self_size(lv_obj_t* obj) {
  const bool before = has_changes(root_of(obj));
  const bool changed = __real_lv_obj_refresh_self_size(obj);
  if (changed) note(obj, before);
  return changed;
}

void __wrap_lv_obj_set_layout(lv_obj_t* obj, uint32_t layout) {
  const bool before = has_changes(root_of(obj));
  __real_lv_obj_set_layout(obj, layout);
  note(obj, before);
}

// A flex or grid container sizes a child after the walk has passed it; LVGL
// looks after the child's scroll position in the next walk.
bool __wrap_lv_obj_refr_size(lv_obj_t* obj) {
  const bool before = has_changes(root_of(obj));
  const bool changed = __real_lv_obj_refr_size(obj);
  if (changed && obj->readjust_scroll_after_layout) {
    note(obj, before);
    if (g_walking) g_later.add_way(obj);
  }
  return changed;
}

// On another screen the ways of the changed objects inside it are not noted
// (the popups' shell and bodies move between the active screen and the top
// layer).
void __wrap_lv_obj_set_parent(lv_obj_t* obj, lv_obj_t* parent) {
  const lv_obj_t* from = root_of(obj);
  const bool changed = has_changes(from) || has_notes(from);
  const bool before = has_changes(root_of(parent));
  __real_lv_obj_set_parent(obj, parent);
  if (!obj) return;
  note(obj, before);
  if (changed && root_of(obj) != from) note_changed(obj);
}

// Lays out inside lv_obj_pos.c; nothing is left to do there after this.
void __wrap_lv_obj_align_to(lv_obj_t* obj, const lv_obj_t* base, lv_align_t align, int32_t x_ofs, int32_t y_ofs) {
  if (obj) lv_obj_update_layout(obj);
  __real_lv_obj_align_to(obj, base, align, x_ofs, y_ofs);
}

void __wrap_lv_obj_update_layout(const lv_obj_t* obj) {
  if (!obj || LV_GLOBAL_DEFAULT()->layout_update_mutex || !g_enabled) {
    __real_lv_obj_update_layout(obj);
    return;
  }
  lv_obj_t* root = lv_obj_get_screen(obj);
  Screen* screen = nullptr;
  if (root->scr_layout_inv) {
    for (Screen& s : g_screens) {
      if (s.root == root) screen = &s;
    }
  }
  if (screen) {  // not noted at all: LVGL's own walk below
    LV_GLOBAL_DEFAULT()->layout_update_mutex = true;
    g_walking = true;
    g_checking = ++g_stats.updates % kCheckEvery == 0;
    // A screen that does not settle is left to LVGL and its report.
    for (int pass = 0; root->scr_layout_inv && pass < 8; ++pass) {
      root->scr_layout_inv = 0;
      if (screen->ways.all) ++g_stats.full;
      walk(screen->ways, root);
    }
    g_walking = g_checking = false;
    LV_GLOBAL_DEFAULT()->layout_update_mutex = false;
    if (!root->scr_layout_inv) {
      screen->ways.clear();
      if (g_later.used || g_later.all) {
        screen->ways = g_later;
      } else {
        screen->root = nullptr;
      }
    }
    g_later.clear();
  }
  // Tells the display that the layout is done.
  __real_lv_obj_update_layout(obj);
}

}  // extern "C"
