// The camera popup's own code from the popup to the full screen and back, once as
// on the P4 (the panel's framebuffers, in every turn; the view that ends stays
// until the other's first picture, b68) and once as on the S3 (LVGL draws both,
// the last picture moves over at the tap, b67). After every step the whole screen
// is looked at: no black where a picture stood, the last picture where the next
// one lands, nothing lost or freed twice.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {repoRoot} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const popup = fs.readFileSync(path.join(repoRoot, 'src/ui/popups/camera/camera_popup.cpp'), 'utf8').replace(/\r\n/g, '\n');
const cut = (from, to) => {
  const start = popup.indexOf(from), end = popup.indexOf(to, start);
  assert.ok(start >= 0 && end > start, `${from} .. ${to}`);
  return popup.slice(start, end);
};
const helpers = cut('// A native RGB565 picture for LVGL', "// The picture's size until the Bridge tells it");
const views = cut('// ---- From one view to the other', 'lv_obj_t* plain_part(lv_obj_t* parent);');
assert.match(popup, /if \(g_camera_popup->returning\) \{\s*process_return\(g_camera_popup\);\s*\} else\s*#endif\s*camera_stream_process_ui\(/);
assert.match(popup, /if \(g_camera_popup->full\) process_full_start\(g_camera_popup\);/);

const harness = String.raw`
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>
#include "src/types/camera/picture_layout.h"
#include "src/ui/screensaver/wallpaper_cover.h"
#include "src/video/picture_fit.h"

// ---- Memory that is counted ----
std::set<void*> g_memory;
void* counted(size_t bytes) { void* p = std::malloc(bytes); std::memset(p, 0xEE, bytes); g_memory.insert(p); return p; }
void release(void* p) {
  if (!p) return;
  if (!g_memory.erase(p)) { std::printf("freed twice or not ours\n"); std::exit(1); }
  std::free(p);
}
constexpr int MALLOC_CAP_INTERNAL = 1, MALLOC_CAP_8BIT = 2, MALLOC_CAP_SPIRAM = 4;
bool g_no_memory = false;
void* heap_caps_malloc(size_t bytes, int caps) { return g_no_memory && (caps & MALLOC_CAP_SPIRAM) ? nullptr : counted(bytes); }
void heap_caps_free(void* p) { release(p); }
#define malloc counted
#define free release

// ---- The parts of LVGL and the firmware the code uses ----
struct String : std::string { using std::string::string; };
struct { void println(const char*) {} template <typename... A> void printf(const char*, A...) {} } Serial;
uint32_t g_ms = 5;
uint32_t millis() { return g_ms; }
constexpr int LV_IMAGE_HEADER_MAGIC = 0x19, LV_COLOR_FORMAT_RGB565 = 0x12, LV_OBJ_FLAG_HIDDEN = 1, LV_OBJ_FLAG_CLICKABLE = 2;
struct lv_image_dsc_t { struct { uint32_t magic, cf, w, h, stride; } header; uint32_t data_size; const uint8_t* data; };
struct lv_area_t { int32_t x1, y1, x2, y2; };
struct lv_obj_t { bool hidden = false; const void* src = nullptr; lv_area_t at{}; };
struct lv_display_t { int32_t w, h; int enabled = 1; };
lv_display_t g_display{1280, 800};
std::vector<const lv_obj_t*> g_drawn_again;
lv_display_t* lv_display_get_default() { return &g_display; }
lv_display_t* lv_obj_get_display(const lv_obj_t*) { return &g_display; }
bool lv_display_is_invalidation_enabled(lv_display_t* d) { return d->enabled > 0; }
void lv_display_enable_invalidation(lv_display_t* d, bool on) { d->enabled += on ? 1 : -1; }
int32_t lv_display_get_horizontal_resolution(const lv_display_t* d) { return d->w; }
int32_t lv_display_get_vertical_resolution(const lv_display_t* d) { return d->h; }
void lv_image_set_src(lv_obj_t* o, const void* src) { o->src = src; }
void lv_image_cache_drop(const void*) {}
void lv_obj_add_flag(lv_obj_t* o, int flag) { if (flag == LV_OBJ_FLAG_HIDDEN) o->hidden = true; }
void lv_obj_clear_flag(lv_obj_t* o, int flag) { if (flag == LV_OBJ_FLAG_HIDDEN) o->hidden = false; }
void lv_obj_remove_flag(lv_obj_t* o, int flag) { lv_obj_clear_flag(o, flag); }
void lv_obj_move_foreground(lv_obj_t*) {}
void lv_obj_invalidate(const lv_obj_t* o) { if (g_display.enabled > 0) g_drawn_again.push_back(o); }
void lv_obj_invalidate_area(const lv_obj_t*, const lv_area_t*) {}
void lv_obj_get_coords(const lv_obj_t* o, lv_area_t* a) { *a = o->at; }
lv_obj_t g_screen;
lv_obj_t* lv_screen_active() { return &g_screen; }
void (*g_refresh)() = nullptr;
void lv_refr_now(lv_display_t*) { if (g_refresh) g_refresh(); }
namespace ui_surface_style { int32_t radius(int32_t r) { return r; } }
namespace camera_geometry {
inline constexpr uint16_t kCornerRadius = 20, kSoftFullWidth = 480, kSoftFullHeight = 480;
inline constexpr uint8_t kFps = 30;
inline constexpr const char* kFullFit = "contain";
}
constexpr uint32_t kFullScreenResponseTimeoutMs = 10000;
[[maybe_unused]] constexpr uint32_t kSwitchStillMs = 250;
struct CameraPicture { const uint16_t* pixels = nullptr; uint16_t* owned = nullptr; uint16_t width = 0, height = 0, stride = 0; bool swapped = false; };

struct CameraPopupContext {
  String entity_id = "camera.door";
  uint32_t surface_color = 0xF800F8;
  lv_obj_t *overlay = nullptr, *title_label = nullptr, *icon_label = nullptr, *close_button = nullptr, *value_label = nullptr;
  lv_obj_t *card, *image, *video, *kept_image, *full_touch;
  lv_image_dsc_t* kept_dsc = nullptr;
  uint8_t frame_count = 0;
  uint16_t frame_w, frame_h, full_width = 0, full_height = 0, full_turn = 0;
  uint8_t full_request = 0;
  uint32_t bridge_response_deadline_ms = 0;
  bool visible = true, full = false, resuming = false, shell_skipped = false, close_on_leave = false, open_full = false, waiting_for_bridge = false, switch_frame_logged = true;
  String pending_url;
#if defined(DEVICE_ESP32_S3_RGB_480)
  lv_obj_t *soft_full, *soft_full_image;
  lv_image_dsc_t* soft_still = nullptr;
#else
  CameraPicture last_picture;
  uint32_t still_at_ms = 0;
  bool returning = false;
#endif
};
CameraPopupContext* g_camera_popup = nullptr;
std::string g_said;
void note_switch(CameraPopupContext*, const char* step) { g_said = step; }
void set_playing(CameraPopupContext*, bool) {}
void open_popup_stream(CameraPopupContext*);
static void reveal_skipped_popup(CameraPopupContext*);
void show_popup_shell(lv_obj_t*, lv_obj_t*, lv_obj_t*, lv_obj_t*, lv_obj_t*, lv_obj_t*, lv_obj_t*) {}

// ---- The stream: its picture is taken before it is stopped, asked for after ----
CameraPicture g_on_screen;
std::string g_order;
bool camera_stream_take_shown(CameraPicture& p) { g_order += 't'; p = g_on_screen; g_on_screen = {}; return p.pixels != nullptr; }
void camera_stream_stop() { g_order += 's'; if (g_on_screen.owned) free(g_on_screen.owned); g_on_screen = {}; }
void mqttPublishCameraFullScreenOpen(const char*, uint8_t, uint16_t, uint16_t, uint16_t) { g_order += 'f'; }
void open_popup_stream(CameraPopupContext*) { g_order += 'p'; }
// A picture of the popup's new stream that is not on the panel yet.
CameraPicture g_ready;
bool g_error = false, g_active = false;
uint32_t g_first_ms = 0;
bool camera_stream_is_active() { return g_active; }
bool camera_stream_status_is_error() { return g_error; }
uint32_t camera_stream_first_frame_ms() { return g_first_ms; }
bool camera_stream_show_first(lv_obj_t* image, CameraPicture& p) {
  p = {};
  if (!g_ready.pixels) return false;
  image->src = g_ready.pixels; image->hidden = false;
  p = g_on_screen = g_ready;
  p.owned = nullptr;
  g_ready = {};
  g_first_ms = g_ms;
  return true;
}

namespace Device {
bool displayFullFrameInfo(uint16_t& w, uint16_t& h, uint16_t& turn);
bool displayBeginFullFrames(bool keep_shown);
bool displayPaintFullFrame(void (*paint)(uint16_t*, void*), void* context);
void displayReadyUi();
void displayPrepareFramePreview();
void displayEndFullFrames(void (*paint)(uint16_t*, void*), void* context);
}

${helpers}
${views}

#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s (said: %s)\n", __LINE__, #x, g_said.c_str()); std::exit(1); } } while (0)
constexpr uint16_t kCard = 0xF81F;  // surface_color in RGB565
// A picture one can tell from every other and find every place in.
uint16_t scene(int which, double fx, double fy) {
  return static_cast<uint16_t>(static_cast<int>(4 + fx * 24) << 11 | static_cast<int>(8 + fy * 48) << 5 | (which ? 25 : 6));
}
bool like(uint16_t p, uint16_t q) {
  return std::abs((p >> 11) - (q >> 11)) <= 2 && std::abs((p >> 5 & 63) - (q >> 5 & 63)) <= 3 && std::abs((p & 31) - (q & 31)) <= 1;
}
uint16_t* popup_frame(int which, int w, int h, int stride, bool swapped) {
  auto* p = static_cast<uint16_t*>(counted(static_cast<size_t>(stride) * h * 2));
  const int r = camera_geometry::kCornerRadius, d = 2 * r;
  for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
    uint16_t c = scene(which, (x + 0.5) / w, (y + 0.5) / h);
    const int ex = x < r ? x : x >= w - r ? w - 1 - x : r, ey = y < r ? y : y >= h - r ? h - 1 - y : r;
    const int dx = d - 1 - 2 * ex, dy = d - 1 - 2 * ey;
    if (ex < r && ey < r && dx * dx + dy * dy > d * d) c = kCard;
    p[y * stride + x] = swapped ? static_cast<uint16_t>(c << 8 | c >> 8) : c;
  }
  return p;
}
void reset() { g_order.clear(); g_drawn_again.clear(); g_said.clear(); }

#if !defined(DEVICE_ESP32_S3_RGB_480)
// ---- P4: what the panel scans is one of these ----
struct Panel { int pw, ph, rows, turn; std::vector<uint16_t> shown, ui; bool full = false; bool fails = false; } g_panel;
constexpr int kVideoX = 264, kVideoY = 130;
size_t memory_at(int x, int y) {  // the upright pixel on the whole panel
  const int W = g_display.w, H = g_display.h;
  switch (g_panel.turn) {
    case 90: return static_cast<size_t>(x) * g_panel.pw + (H - 1 - y);
    case 180: return static_cast<size_t>(H - 1 - y) * g_panel.pw + (W - 1 - x);
    case 270: return static_cast<size_t>(W - 1 - x) * g_panel.pw + y;
    default: return static_cast<size_t>(y) * g_panel.pw + x;
  }
}
int top() { return (g_panel.ph - g_panel.rows) / 2; }
namespace Device {
bool displayFullFrameInfo(uint16_t& w, uint16_t& h, uint16_t& turn) { w = static_cast<uint16_t>(g_panel.pw); h = static_cast<uint16_t>(g_panel.rows); turn = static_cast<uint16_t>(g_panel.turn); return true; }
bool displayBeginFullFrames(bool keep_shown) {
  g_order += 'b';
  if (g_panel.fails) return false;
  CHECK(!g_panel.full && g_display.enabled == 0);
  g_panel.ui = g_panel.shown;
  if (!keep_shown) g_panel.shown.assign(g_panel.shown.size(), 0);
  return g_panel.full = true;
}
bool displayPaintFullFrame(void (*paint)(uint16_t*, void*), void* context) {
  g_order += 'q';
  CHECK(g_panel.full);
  std::vector<uint16_t> next(g_panel.shown.size(), 0);
  // Every pixel of the frame is the painter's.
  for (int i = 0; i < g_panel.pw * g_panel.rows; ++i) next[top() * g_panel.pw + i] = 0xABCD;
  paint(next.data() + top() * g_panel.pw, context);
  g_panel.shown = next;
  return true;
}
void displayReadyUi() { g_order += 'r'; CHECK(g_panel.full); }
void displayPrepareFramePreview() { g_order += 'n'; CHECK(!g_panel.full); }
void displayEndFullFrames(void (*paint)(uint16_t*, void*), void* context) {
  g_order += 'e';
  CHECK(g_panel.full);
  g_panel.full = false;
  if (paint) paint(g_panel.ui.data(), context);
  g_panel.shown = g_panel.ui;
}
}
// The full screen shows this scene, whole, black beside it.
bool full_shows(int which) {
  const int W = g_display.w, H = g_display.h;
  const bool lies = g_panel.turn == 90 || g_panel.turn == 270;
  const int cut = top();
  // The picture as FFmpeg places it: 16:9 as wide as the screen, in the frame's own rows.
  const int hh = lies ? W * 9 / 16 : g_panel.rows * 16 >= W * 9 ? W * 9 / 16 : g_panel.rows;
  const int y0 = (H - hh) / 2;
  (void)cut;
  for (int y = 0; y < H; y += 3) for (int x = 0; x < W; x += 3) {
    const uint16_t p = g_panel.shown[memory_at(x, y)];
    if (y < y0 - 1 || y > y0 + hh) { if (p) return false; continue; }
    if (y < y0 + 1 || y > y0 + hh - 2) continue;
    // The popup's corners were cut: there the picture goes on sideways.
    const bool corner = (x < 45 || x >= W - 45) && (y < y0 + 45 || y >= y0 + hh - 45);
    const uint16_t want = scene(which, (x + 0.5) / W, (y - y0 + 0.5) / hh);
    if (corner ? (p == kCard || p == 0 || std::abs((p >> 5 & 63) - (want >> 5 & 63)) > 3) : !like(p, want)) { std::printf("%d,%d is %04x not %04x\n", x, y, p, want); return false; }
  }
  return true;
}
uint16_t ui_pixel(int x, int y) { return static_cast<uint16_t>(0x8000 | (x * 7 + y * 13) % 1000); }
bool popup_shows(const CameraPopupContext& ctx, int which) {
  for (int y = 0; y < g_display.h; y += 1) for (int x = 0; x < g_display.w; x += 1) {
    const int vx = x - kVideoX, vy = y - kVideoY;
    const uint16_t p = g_panel.shown[memory_at(x, y)];
    if (vx < 0 || vy < 0 || vx >= ctx.frame_w || vy >= ctx.frame_h) { if (p != ui_pixel(x, y)) return false; continue; }
    const bool corner = (vx < 20 || vx >= ctx.frame_w - 20) && (vy < 20 || vy >= ctx.frame_h - 20);
    if (corner) continue;  // the card's color, or mixed with it
    if (which < 0 ? p != 0 : !like(p, scene(which, (vx + 0.5) / ctx.frame_w, (vy + 0.5) / ctx.frame_h))) { std::printf("%d,%d is %04x\n", vx, vy, p); return false; }
  }
  return true;
}
void put_popup(const CameraPopupContext& ctx, const CameraPicture& picture) {
  for (int y = 0; y < g_display.h; ++y) for (int x = 0; x < g_display.w; ++x) {
    const int vx = x - kVideoX, vy = y - kVideoY;
    uint16_t p = ui_pixel(x, y);
    if (vx >= 0 && vy >= 0 && vx < ctx.frame_w && vy < ctx.frame_h) {
      p = picture.pixels ? picture.pixels[vy * picture.stride + vx] : 0;
      if (picture.swapped) p = static_cast<uint16_t>(p << 8 | p >> 8);
    }
    g_panel.shown[memory_at(x, y)] = p;
  }
}
// The stream's own full frame, as the Bridge turns it, into the framebuffer.
void show_full_frame(int which) {
  const bool lies = g_panel.turn == 90 || g_panel.turn == 270;
  const picture_fit::Plane plane{lies ? g_panel.rows : g_panel.pw, lies ? g_panel.pw : g_panel.rows, g_panel.pw, static_cast<uint16_t>(g_panel.turn)};
  const picture_fit::Rect at = picture_fit::contained(16, 9, plane.w, plane.h);
  const picture_fit::Walk walk = picture_fit::walk(plane);
  // The board blackens the rows beside it (Presenter::acquireFullFrame).
  std::fill(g_panel.shown.begin(), g_panel.shown.end(), 0);
  uint16_t* frame = g_panel.shown.data() + top() * g_panel.pw;
  for (int y = 0; y < plane.h; ++y) for (int x = 0; x < plane.w; ++x) {
    const bool in = y >= at.y && y < at.y + at.h;
    frame[walk.first + x * walk.across + y * walk.down] = in ? scene(which, (x + 0.5) / at.w, (y - at.y + 0.5) / at.h) : 0;
  }
  g_on_screen = {frame, nullptr, static_cast<uint16_t>(g_panel.pw), static_cast<uint16_t>(g_panel.rows), static_cast<uint16_t>(g_panel.pw), false};
}

int run(int pw, int ph, int turn, int frame_w, int frame_h) {
  const bool lies = turn == 90 || turn == 270;
  g_display = {lies ? ph : pw, lies ? pw : ph};
  g_panel = {pw, ph, ph / 16 * 16, turn, std::vector<uint16_t>(static_cast<size_t>(pw) * ph), {}};
  lv_obj_t card, image, video, kept, touch;
  kept.hidden = touch.hidden = true;
  CameraPopupContext ctx;
  ctx.card = &card; ctx.image = &image; ctx.video = &video; ctx.kept_image = &kept; ctx.full_touch = &touch;
  ctx.frame_w = static_cast<uint16_t>(frame_w); ctx.frame_h = static_cast<uint16_t>(frame_h);
  video.at = {kVideoX, kVideoY, kVideoX + frame_w - 1, kVideoY + frame_h - 1};
  g_camera_popup = &ctx;
  const int stride = (frame_w + 15) & ~15;
  const auto popup_picture = [&](int which) {
    uint16_t* p = popup_frame(which, frame_w, frame_h, stride, true);
    return CameraPicture{p, p, static_cast<uint16_t>(frame_w), static_cast<uint16_t>(frame_h), static_cast<uint16_t>(stride), true};
  };
  const auto stream_popup = [&](int which) {
    if (g_on_screen.owned) free(g_on_screen.owned);
    g_on_screen = popup_picture(which);
    image.src = g_on_screen.pixels; image.hidden = false;
    put_popup(ctx, g_on_screen);
    hide_kept_picture(&ctx, false);
    ctx.resuming = false;
  };
  // The loop, as process_camera_popup() goes, some ms later.
  const auto loop = [&](uint32_t ms) {
    g_ms += ms;
    if (ctx.returning) process_return(&ctx);
    if (ctx.full) process_full_start(&ctx);
    if (!image.hidden) { hide_kept_picture(&ctx, false); ctx.resuming = false; }
    CHECK(g_display.enabled == (ctx.full || ctx.returning ? 0 : 1));
  };
  const auto first_full = [&](int which) { show_full_frame(which); g_first_ms = g_ms; g_active = true; };
  const auto begin = [&] { reset(); g_first_ms = 0; };
  // What LVGL owed is drawn while the popup's picture is there.
  static CameraPopupContext* now; now = &ctx;
  g_refresh = [] { CHECK(now->image->hidden || (now->image->src && g_on_screen.pixels)); };

  stream_popup(0);
  CHECK(popup_shows(ctx, 0));
  for (int round = 0; round < 2; ++round) {
    // There: the popup stays until the full screen's first picture.
    begin(); enter_full_screen();
    CHECK(ctx.full && g_order == "tsfb" && g_drawn_again.empty() && !touch.hidden);
    for (int i = 0; i < 4; ++i) { loop(40); CHECK(popup_shows(ctx, round)); }
    first_full(1 - round); loop(5);
    CHECK(full_shows(1 - round) && !ctx.last_picture.pixels && g_order == "tsfb");
    loop(400);
    CHECK(full_shows(1 - round));
    // And back: the full screen stays until the popup's first picture, which is
    // in it at once, the rest as it was.
    begin(); leave_full_screen(true);
    CHECK(!ctx.full && ctx.returning && g_order == "tspr");
    for (int i = 0; i < 4; ++i) { loop(40); CHECK(full_shows(1 - round)); }
    g_ready = popup_picture(round); loop(5);
    CHECK(!ctx.returning && !ctx.resuming && g_order == "tspren" && popup_shows(ctx, round) && touch.hidden);
    CHECK(g_drawn_again.empty() && kept.hidden && !ctx.kept_dsc && image.src);
    stream_popup(round ? 0 : 1);
  }
  // A Bridge that takes longer: the last picture moves over, once.
  begin(); enter_full_screen(); loop(249); CHECK(popup_shows(ctx, 0));
  loop(1); CHECK(full_shows(0) && g_order == "tsfbq" && g_said == "full screen with the last picture");
  loop(3000); CHECK(full_shows(0) && g_order == "tsfbq");
  first_full(1); loop(5); CHECK(full_shows(1));
  begin(); leave_full_screen(true); loop(249); CHECK(full_shows(1));
  loop(1); CHECK(!ctx.returning && popup_shows(ctx, 1) && g_said == "popup with the last picture");
  CHECK(!kept.hidden && kept.src == ctx.kept_dsc && g_drawn_again.empty());
  stream_popup(0); loop(5); CHECK(kept.hidden && !ctx.kept_dsc && popup_shows(ctx, 0));
  // An error meanwhile: at once, its words need the popup.
  begin(); enter_full_screen(); loop(10); first_full(1); loop(5); begin(); leave_full_screen(true); g_error = true; loop(5); g_error = false;
  CHECK(!ctx.returning && popup_shows(ctx, 1));
  // Back before the full screen had a picture: the popup as it was.
  stream_popup(0); begin(); enter_full_screen(); loop(50); leave_full_screen(true);
  CHECK(!ctx.returning && g_said == "popup as it was" && popup_shows(ctx, 0) && g_drawn_again.empty());
  // Closed or stopped from the full screen, before or on the way back: no old
  // picture stays in the popup.
  for (const bool on_the_way : {false, true}) {
    stream_popup(0); begin(); enter_full_screen(); first_full(1); loop(5);
    if (on_the_way) { leave_full_screen(true); loop(50); }
    reset(); leave_full_screen(false);
    CHECK(!ctx.resuming && !ctx.returning && !ctx.full && g_order == (on_the_way ? "e" : "tse"));
    CHECK(g_drawn_again.size() == 1 && g_drawn_again[0] == &video && g_display.enabled == 1);
    if (g_on_screen.owned) free(g_on_screen.owned);
    g_on_screen = {};
  }
  // Nothing to show yet: black; back with the full screen's picture.
  hide_kept_picture(&ctx); put_popup(ctx, {});
  image.src = nullptr; image.hidden = true;
  begin(); enter_full_screen(); loop(400);
  CHECK(g_said == "full screen black" && g_order == "tsfb");
  for (uint16_t p : g_panel.shown) CHECK(p == 0);
  first_full(1); loop(5); begin(); leave_full_screen(true); loop(250);
  CHECK(popup_shows(ctx, 1));
  // From a still camera's kept picture, whose own stream is not there yet.
  begin(); enter_full_screen(); loop(100); CHECK(popup_shows(ctx, 1)); loop(150);
  CHECK(g_said == "full screen with the last picture" && full_shows(1));
  leave_full_screen(true);
  CHECK(popup_shows(ctx, 1));
  // A tile opened the full screen, the popup was never drawn: LVGL draws it, with the picture.
  begin(); enter_full_screen(); first_full(0); loop(5); ctx.shell_skipped = true;
  const auto kept_ui = g_panel.ui;
  reset(); leave_full_screen(true);
  CHECK(!ctx.shell_skipped && !ctx.returning && g_panel.shown == kept_ui && !kept.hidden && ctx.kept_dsc && g_drawn_again.size() == 2);
  // Short of memory: black, nothing breaks.
  stream_popup(0); begin(); enter_full_screen(); first_full(1); loop(5); g_no_memory = true;
  begin(); leave_full_screen(true); loop(250); g_no_memory = false;
  CHECK(g_said == "popup with black video" && !ctx.kept_dsc && g_drawn_again.size() == 1);
  // No full screen: the popup stays, its stream again.
  stream_popup(0); g_panel.fails = true; begin(); enter_full_screen(); g_panel.fails = false;
  CHECK(!ctx.full && g_order == "tsfbp" && g_display.enabled == 1);
  hide_kept_picture(&ctx);
  CHECK(g_memory.empty());
  g_active = false;
  return 0;
}
int main() {
  run(800, 1280, 90, 752, 424);   // the V2, both ways round
  run(800, 1280, 270, 752, 424);
  run(1024, 600, 0, 552, 310);    // JC1060: frames of 592 rows
  run(1024, 600, 180, 552, 310);
  std::puts("ok");
}
#else
// ---- S3: LVGL draws what is not hidden ----
std::vector<uint16_t> g_seen;
constexpr int kVideoX = 16, kVideoY = 114;
void put(const lv_obj_t* o, int x0, int y0) {
  const auto* d = static_cast<const lv_image_dsc_t*>(o->src);
  if (o->hidden || !d) return;
  CHECK(d->header.magic == LV_IMAGE_HEADER_MAGIC && d->header.cf == LV_COLOR_FORMAT_RGB565 && d->header.stride == d->header.w * 2);
  for (uint32_t y = 0; y < d->header.h; ++y) for (uint32_t x = 0; x < d->header.w; ++x) g_seen[(y0 + y) * 480 + x0 + x] = reinterpret_cast<const uint16_t*>(d->data)[y * d->header.w + x];
}
void look(const CameraPopupContext& ctx) {
  g_seen.assign(480 * 480, 0x5555);
  for (int y = 0; y < 252; ++y) for (int x = 0; x < 448; ++x) g_seen[(kVideoY + y) * 480 + kVideoX + x] = 0;
  put(ctx.kept_image, kVideoX, kVideoY);
  put(ctx.image, kVideoX, kVideoY);
  if (ctx.soft_full->hidden) return;
  g_seen.assign(480 * 480, 0);
  const auto* d = static_cast<const lv_image_dsc_t*>(ctx.soft_full_image->src);
  if (d) put(ctx.soft_full_image, (480 - d->header.w) / 2, (480 - d->header.h) / 2);
}
bool shows(int which, int x0, int y0, int w, int h, uint16_t beside) {
  for (int y = 0; y < 480; ++y) for (int x = 0; x < 480; ++x) {
    const uint16_t p = g_seen[y * 480 + x];
    if (x < x0 || y < y0 || x >= x0 + w || y >= y0 + h) { if (p != beside) return false; continue; }
    const bool corner = (x < x0 + 24 || x >= x0 + w - 24) && (y < y0 + 24 || y >= y0 + h - 24);
    const uint16_t want = scene(which, (x - x0 + 0.5) / w, (y - y0 + 0.5) / h);
    if (corner && beside) continue;  // the card's color, or mixed with it
    if (corner ? (p == kCard || p == 0) : !like(p, want)) { std::printf("%d,%d is %04x not %04x\n", x, y, p, want); return false; }
  }
  return true;
}
bool full_shows(const CameraPopupContext& ctx, int which) { look(ctx); return shows(which, 0, 105, 480, 270, 0); }
bool popup_shows(const CameraPopupContext& ctx, int which) { look(ctx); return shows(which, kVideoX, kVideoY, 448, 252, 0x5555); }
namespace Device {
bool displayFullFrameInfo(uint16_t&, uint16_t&, uint16_t&) { return false; }
bool displayBeginFullFrames(bool) { return false; }
void displayEndFullFrames(void (*)(uint16_t*, void*), void*) {}
}
int main() {
  g_display = {480, 480};
  lv_obj_t card, image, video, kept, touch, soft, soft_image;
  CameraPopupContext ctx;
  ctx.card = &card; ctx.image = &image; ctx.video = &video; ctx.kept_image = &kept; ctx.full_touch = &touch; ctx.soft_full = &soft; ctx.soft_full_image = &soft_image;
  soft.hidden = soft_image.hidden = kept.hidden = true;
  ctx.frame_w = 448; ctx.frame_h = 252;
  g_camera_popup = &ctx;
  lv_image_dsc_t frame{};
  const auto stream = [&](lv_obj_t* on, int which, int w, int h) {
    if (g_on_screen.owned) free(g_on_screen.owned);
    uint16_t* p = popup_frame(which, w, h, w, false);
    if (w == 480) for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) p[y * w + x] = scene(which, (x + 0.5) / w, (y + 0.5) / h);
    g_on_screen = {p, p, static_cast<uint16_t>(w), static_cast<uint16_t>(h), static_cast<uint16_t>(w), false};
    frame.header = {LV_IMAGE_HEADER_MAGIC, LV_COLOR_FORMAT_RGB565, static_cast<uint32_t>(w), static_cast<uint32_t>(h), static_cast<uint32_t>(w) * 2};
    frame.data = reinterpret_cast<const uint8_t*>(p);
    on->src = &frame; on->hidden = false;
  };
  const auto stream_popup = [&](int which) { stream(&image, which, 448, 252); hide_kept_picture(&ctx, false); };
  const auto stream_full = [&](int which) { stream(&soft_image, which, 480, 270); drop_picture(ctx.soft_still); };
  stream_popup(0);
  CHECK(popup_shows(ctx, 0));
  for (int round = 0; round < 2; ++round) {
    reset(); enter_full_screen();
    CHECK(ctx.full && g_order == "tsf" && g_said == "full screen with the last picture" && ctx.soft_still);
    CHECK(full_shows(ctx, round));
    stream_full(1 - round);
    CHECK(full_shows(ctx, 1 - round) && !ctx.soft_still);
    reset(); leave_full_screen(true);
    CHECK(!ctx.full && ctx.resuming && g_order == "tsp" && g_said == "popup with the last picture");
    CHECK(popup_shows(ctx, 1 - round));
    stream_popup(1 - round);
    CHECK(popup_shows(ctx, 1 - round) && !ctx.kept_dsc);
  }
  // Back before the full screen had a picture, and there again before the popup had one.
  stream_popup(1);
  reset(); enter_full_screen(); CHECK(full_shows(ctx, 1));
  leave_full_screen(true); CHECK(popup_shows(ctx, 1) && !ctx.soft_still);
  enter_full_screen(); CHECK(full_shows(ctx, 1));
  leave_full_screen(true); CHECK(popup_shows(ctx, 1));
  // Closed from the full screen, with the last picture still there.
  stream_popup(0); enter_full_screen();
  reset(); leave_full_screen(false);
  CHECK(!ctx.soft_still && !ctx.resuming && g_order == "s");
  // Nothing to show yet, and no memory: black as before.
  hide_kept_picture(&ctx); image.src = nullptr; image.hidden = true;
  enter_full_screen(); CHECK(g_said == "full screen black"); leave_full_screen(true);
  CHECK(g_said == "popup with black video");
  stream_popup(0); g_no_memory = true; enter_full_screen(); CHECK(g_said == "full screen black" && !ctx.soft_still);
  g_no_memory = false; stream_full(0); g_no_memory = true; leave_full_screen(true); g_no_memory = false;
  CHECK(g_said == "popup with black video" && !ctx.kept_dsc);
  CHECK(g_memory.empty());
  std::puts("ok");
}
#endif
`;
for (const [name, define] of [['P4', ''], ['S3', '#define DEVICE_ESP32_S3_RGB_480 1\n']]) {
  const ran = compileAndRun({label: `The camera's two views, ${name}`, harness: `${define}${harness}`});
  if (ran !== null) assert.match(ran, /^ok$/m, name);
}
console.log('Camera popup <-> full screen: the last picture stands until the next one, on P4 and S3');
