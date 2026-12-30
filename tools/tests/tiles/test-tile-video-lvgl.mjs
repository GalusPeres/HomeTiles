// A Camera tile's video (types/camera/tile_video.*, picture.cpp): the two real
// files run here on real LVGL, the decoder on a thread of its own, the Bridge's
// side as tile_video.py paces it. The newest picture is always the one shown and
// none goes back in time, the Bridge hears of every picture exactly once and is
// never left waiting, two pictures at most are kept, nothing is decoded under a
// popup, a finger or a page that moves with it (and the Bridge sends nothing then
// and is asked for nothing), a tile deleted while its picture is
// being decoded leaves nothing behind, and the picture lies on the card with the
// card's corners although it is larger than the card.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {readRepoFile, repoRoot} from '../../lib/admin-source.mjs';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const read = file => readRepoFile(file).replace(/\r\n/g, '\n');
// The firmware's side of the wire: one message per picture, none stored, no log
// line each, and a video never counts as a burst of messages.
assert.match(read('src/network/bridge/bridge_images.cpp'),
  /if \(every == kEveryLive\) \{\s*camera_picture::video_arrived\([^;]+;\s*return true;\s*\}\s*uint8_t\* jpeg/);
assert.equal((read('src/network/mqtt/mqtt_handlers.cpp').match(/if \(!bridge_images::isVideoTopic\(topic\)\) g_last_inbound_ms = millis\(\);/g) || []).length, 2);
assert.match(read('src/network/mqtt/mqtt_handlers.cpp'),
  /mqttEnqueuePublish\(\(mqttTopics\.deviceBase\(\) \+ "\/stat\/tile_video"\)\.c_str\(\), topic, false\);/);

const host = await lvglHost(repoRoot);
if (!host) { console.log('SKIP: the tile video needs clang/gcc and LVGL 9.6.0'); process.exit(0); }
const out = path.join(repoRoot, 'build/tests/tile-video');
const shim = path.join(out, 'shim');
const shims = {
  'Arduino.h': `#pragma once
#if defined(_WIN32)
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
uint32_t millis();
struct String {
  std::string text;
  String(const char* t = "") : text(t ? t : "") {}
  size_t length() const { return text.size(); }
  const char* c_str() const { return text.c_str(); }
  bool startsWith(const char* t) const { return text.rfind(t, 0) == 0; }
  bool equalsIgnoreCase(const char* t) const { return strcasecmp(text.c_str(), t) == 0; }
  bool equalsIgnoreCase(const String& t) const { return equalsIgnoreCase(t.c_str()); }
  bool operator!=(const char* t) const { return text != t; }
};
struct SerialShim { template <typename... A> void printf(const char*, A...) { ++lines; } int lines = 0; };
extern SerialShim Serial;
`,
  'esp_heap_caps.h': `#pragma once
#include <cstddef>
#include <cstdint>
constexpr uint32_t MALLOC_CAP_SPIRAM = 2, MALLOC_CAP_8BIT = 4;
void* heap_caps_aligned_alloc(size_t alignment, size_t bytes, uint32_t caps);
void heap_caps_free(void* memory);
size_t heap_caps_get_free_size(uint32_t);
`,
  'src/core/power/power_manager.h': '#pragma once\nstruct Power { bool sleep = false; bool isInSleep() const { return sleep; } };\nextern Power powerManager;\n',
  'src/core/display/display_manager.h': '#pragma once\nstruct DisplayManager { static bool isTouchHeld(); };\n',
  'src/network/bridge/bridge_images.h': `#pragma once
#include <Arduino.h>
#include "src/network/bridge/bridge_images_core.h"
namespace bridge_images {
struct Picture { char key[kKeyLength + 1] = ""; uint8_t* jpeg = nullptr; size_t length = 0; };
inline void service() {}
inline const Picture* find(const char*, uint16_t, uint16_t, uint8_t) { return nullptr; }
}
`,
  'src/network/bridge/ha_bridge_config.h': '#pragma once\nstruct Bridge { bool video = true; bool supportsTileVideo() const { return video; } };\nextern Bridge haBridgeConfig;\n',
  'src/network/mqtt/mqtt_handlers.h': '#pragma once\n#include <Arduino.h>\nvoid mqttSetTilePictures(const String*, const String*, size_t);\nvoid mqttPublishTileVideoShown(const char*);\n',
  'src/network/network_manager.h': '#pragma once\nstruct Net { bool linkConfigured() const { return true; } };\nextern Net networkManager;\n',
  'src/tiles/config/tile_config.h': `#pragma once
#include <Arduino.h>
enum TileType { TILE_CAMERA = 18 };
struct Tile { TileType type = TILE_CAMERA; String sensor_entity; uint8_t sensor_display_mode = 1, sensor_decimals = 0, key_code = 0, key_modifier = 0; int32_t sensor_gauge_min = 0; uint16_t image_slideshow_sec = 1; float col = 0, row = 0, span_w = 2, span_h = 1.5f; };
constexpr int GRID_CELL_W = 194, GRID_CELL_H = 194, GRID_GAP = 16;
`,
  'src/tiles/config/tile_geometry.h': '#pragma once\nnamespace tile_geometry { inline int extent(float, float span, int cell, int gap) { return static_cast<int>(span * (cell + gap)) - gap; } }\n',
  'src/tiles/icons/mdi_icons.h': '#pragma once\n#include <lvgl.h>\n',
  'src/tiles/runtime/tile_icon_disc.h': `#pragma once
#include <lvgl.h>
namespace tile_icon_disc {
constexpr uint32_t kMdiReferenceGlyph = 'A';
inline int radius_baseline() { return 20; }
inline void shrink_corner_disc(lv_obj_t*) {}
inline void mark_surface(lv_obj_t*) {}
inline void mark_card_color(lv_obj_t*) {}
inline uint32_t card_state_color(lv_obj_t*, bool) { return 0x202020; }
inline int inset() { return 4; }
inline int header_diameter(int) { return 64; }
inline int corner_shrink() { return 2; }
inline lv_obj_t* disc_of(lv_obj_t*) { return nullptr; }
}
`,
  'src/tiles/runtime/tile_icon_source.h': '#pragma once\n#include <lvgl.h>\nnamespace tile_icon_source { inline void refresh_controls(lv_obj_t*) {} }\n',
  'src/tiles/runtime/tile_renderer_fonts.h': '#pragma once\n#include <lvgl.h>\ninline const lv_font_t* FONT_MDI_ICONS = nullptr;\nnamespace tile_layout { inline int scale_480(int v) { return v; } }\n',
  'src/types/vacuum/vacuum_map.h': '#pragma once\n#include <Arduino.h>\n#include <vector>\nnamespace vacuum_map { inline void collect_topics(std::vector<String>&, std::vector<String>&) {} inline void service() {} }\n',
  'src/ui/navigation/page_slide.h': '#pragma once\nnamespace page_slide { bool active(); }\n',
  'src/ui/popups/camera/camera_popup.h': '#pragma once\nbool camera_popup_is_busy();\n',
  'src/ui/popups/popup_shell.h': '#pragma once\nbool popup_shell_active();\n',
  'src/ui/screensaver/image_screensaver.h': '#pragma once\n#include <cstddef>\n#include <cstdint>\ninline bool image_screensaver_covers_ui() { return false; }\ninline uint16_t* image_screensaver_decode_picture(const uint8_t*, size_t, uint16_t, uint16_t, uint16_t&, uint16_t&) { return nullptr; }\n',
  'src/ui/shared/title_label.h': '#pragma once\n#include <lvgl.h>\n#include <string>\nnamespace hometiles_title { struct State { std::string text; bool single_line = false; }; inline State* state_for(lv_obj_t*) { return nullptr; } inline void render(lv_obj_t*, State*) {} }\n',
  'src/ui/shared/ui_surface_style.h': '#pragma once\n#include <lvgl.h>\nnamespace ui_surface_style { inline void apply_radius(lv_obj_t* o, int r, int) { lv_obj_set_style_radius(o, r, 0); } inline void draw_frame_over_children(lv_obj_t*) {} }\n',
};
for (const [file, text] of Object.entries(shims)) {
  fs.mkdirSync(path.dirname(path.join(shim, file)), {recursive: true});
  fs.writeFileSync(path.join(shim, file), text);
}
fs.writeFileSync(path.join(out, 'test.cpp'), String.raw`
#include <atomic>
#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <thread>
#include "src/types/camera/picture.cpp"
#include "src/types/camera/tile_video.cpp"

static uint32_t g_now = 1000;
uint32_t millis() { return g_now; }
SerialShim Serial; Power powerManager; Bridge haBridgeConfig; Net networkManager;
static bool g_touch = false, g_page = false, g_popup = false, g_stream = false;
bool DisplayManager::isTouchHeld() { return g_touch; }
bool page_slide::active() { return g_page; }
bool popup_shell_active() { return g_popup; }
bool camera_popup_is_busy() { return g_stream; }
static void expect(bool ok, const char* what) { if (!ok) { std::printf("FAILED: %s\n", what); std::fflush(stdout); std::_Exit(1); } }

// The JPEG buffers: what is freed is spoiled first.
static std::mutex g_heap;
static std::map<void*, size_t> g_blocks;
static size_t g_psram = 8u << 20;
void* heap_caps_aligned_alloc(size_t, size_t bytes, uint32_t) { void* p = std::malloc(bytes); std::lock_guard<std::mutex> l(g_heap); g_blocks[p] = bytes; return p; }
void heap_caps_free(void* p) { if (!p) return; { std::lock_guard<std::mutex> l(g_heap); expect(g_blocks.count(p), "freed twice"); std::memset(p, 0xDD, g_blocks[p]); g_blocks.erase(p); } std::free(p); }
size_t heap_caps_get_free_size(uint32_t) { return g_psram; }

// The decoder: a picture's bytes all carry its number, so do its pixels.
static std::atomic<int> g_stage{0}, g_pixel_blocks{0}, g_starts{0};
static bool g_ok = false; static uint32_t g_took_us = 4000; static std::atomic<bool> g_slow{false};
static bool g_rested = false;
namespace tile_video_decoder {
uint16_t* allocPixels(uint16_t w, uint16_t h) { ++g_pixel_blocks; return static_cast<uint16_t*>(std::malloc(w * h * 2)); }
bool busy() { return g_stage != 0; }
bool start(const Job& job) {
  if (busy()) return false;
  ++g_starts; g_stage = 1;
  std::thread([job] {
    const uint8_t number = job.jpeg[0];
    for (int pass = 0; pass < 2; ++pass) {
      for (size_t i = 0; i < job.length; ++i) if (job.jpeg[i] != number) expect(false, "the picture's bytes changed while it was decoded");
      if (g_slow) std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
    g_ok = number % 11 != 10;  // one that cannot be decoded
    if (g_ok) { for (int i = 0; i < job.width * job.height; ++i) job.pixels[i] = static_cast<uint16_t>(0x8000 | number); job.finish(job.pixels, job.user); }
    g_stage = 2;
  }).detach();
  return true;
}
bool finished(bool& ok, uint32_t& us) { if (g_stage != 2) return false; ok = g_ok; us = g_took_us; g_stage = 0; return true; }
void rest() { if (!busy()) g_rested = true; }
}

// The Bridge as tile_video.py: at most two on their way, the newest picture.
static std::string g_topic; static int g_on_way = 0, g_answers = 0; static size_t g_topics = 0;
void mqttSetTilePictures(const String*, const String* suffixes, size_t count) { g_topics = count; const std::string next = count ? suffixes[0].text : ""; if (next != g_topic) { g_topic = next; g_on_way = 0; } }
void mqttPublishTileVideoShown(const char* topic) { expect(std::string(topic).find("/live") != std::string::npos, "the answer names the topic"); ++g_answers; if (g_on_way) --g_on_way; }
static void send(uint8_t number) {
  static std::mt19937 random(7);
  std::vector<uint8_t> jpeg(5000 + random() % 20000, number);
  ++g_on_way;
  camera_picture::video_arrived("ha/statestream/camera/door/image/416x304/live", "camera.door", 416, 304, 0, jpeg.data(), jpeg.size());
}
static uint16_t frame[640 * 480];
static uint16_t draw[640 * 60];
static void flush(lv_display_t* d, const lv_area_t* a, uint8_t* px) {
  for (int y = a->y1; y <= a->y2; ++y) { std::memcpy(frame + y * 640 + a->x1, px, (a->x2 - a->x1 + 1) * 2); px += (a->x2 - a->x1 + 1) * 2; }
  lv_display_flush_ready(d);
}
static void pass(uint32_t ms = 10) { g_now += ms; lv_tick_inc(ms); camera_picture::service(); }
static void settle() { for (int i = 0; i < 400 && g_stage == 1; ++i) std::this_thread::sleep_for(std::chrono::microseconds(200)); }
static uint16_t at(int x, int y) { return frame[y * 640 + x]; }
static lv_obj_t* card_with(lv_obj_t* screen, const Tile& tile) {
  lv_obj_t* card = lv_obj_create(screen);
  lv_obj_remove_style_all(card);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_pos(card, 100, 80); lv_obj_set_size(card, 404, 299);
  lv_obj_set_style_bg_color(card, lv_color_hex(0x202020), 0); lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(card, 24, 0);
  lv_obj_set_style_pad_all(card, 12, 0);
  lv_obj_t* title = lv_label_create(card); lv_label_set_text(title, "Door");
  camera_picture::attach(card, nullptr, title, tile, tile.sensor_entity);
  return card;
}

int main() {
  lv_init();
  lv_display_t* d = lv_display_create(640, 480);
  lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(d, draw, nullptr, sizeof(draw), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(d, flush);
  lv_obj_t* screen = lv_screen_active();
  lv_obj_set_style_bg_color(screen, lv_color_hex(0x0000F8), 0); lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
  const uint16_t behind = camera_picture_layout::rgb565(0x0000F8);
  // The popup's and the full screen's picture has an interval of its own, whatever the
  // tile shows; one of v0.9.14b40 (0) takes the tile's, beside a video the default.
  {
    auto large = [](uint8_t flags, int32_t own, uint16_t every) {
      Tile t; t.sensor_entity = "camera.door"; t.key_modifier = flags; t.sensor_gauge_min = own; t.image_slideshow_sec = every;
      return static_cast<int>(camera_picture::large_picture_every(t));
    };
    expect(large(0, 5, 60) == 0, "the video without the option");
    expect(large(16, 5, 60) == 5 && large(16, 5, 1) == 5, "its own interval");
    expect(large(16, 0, 60) == 60 && large(16, 0, 1) == 10 && large(16, 61, 20) == 20, "no interval of its own");
  }
  Tile tile; tile.sensor_entity = "camera.door";
  lv_obj_t* card = card_with(screen, tile);
  lv_refr_now(d);

  // 404 x 299 asks for the next steps of 16.
  pass();
  expect(g_topic == "image/416x304/live", g_topic.c_str());
  send(1); pass(); settle(); pass();
  expect(g_answers == 1, "shown, the Bridge may send the next");
  lv_refr_now(d);
  const uint16_t one = 0x8001;
  expect(at(300, 250) == one, "the picture is on the card");
  expect(at(100 + 403, 80 + 150) == one && at(100, 80 + 150) == one && at(300, 80 + 298) == one, "up to the card's edges");
  expect(at(99, 230) == behind && at(504, 230) == behind && at(300, 379) == behind && at(300, 79) == behind, "and no further");
  expect(at(100 + 403, 80 + 298) == behind && at(100, 80 + 298) == behind && at(100 + 403, 80) == behind, "its corners are the card's");

  // One is decoded, one waits. A third takes the waiting one's place.
  send(2); pass(100); send(3); send(4);
  expect(g_answers == 2, "the one that made room is answered");
  settle(); pass(); expect(g_answers == 3, "the first shown");
  pass(100); settle(); pass();
  lv_refr_now(d);
  expect(at(300, 250) == 0x8004 && g_answers == 4 && g_on_way == 0, "the newest is shown and every picture answered once");
  expect(g_pixel_blocks == 2, "two pictures of pixels take turns");

  // Not faster than its pace.
  int starts = g_starts;
  send(6); pass(100); settle(); send(7); pass(); settle(); pass(); settle();
  expect(g_starts == starts + 1, "the next one waits for its time");
  pass(100); settle(); pass();
  expect(g_starts == starts + 2, "and comes then");

  // A decoder that is slower gives the panel more time in between: 80 ms a
  // picture, the next one starts after 120.
  g_took_us = 80000; send(15); pass(200); settle(); pass(); starts = g_starts;
  send(16); pass(90); settle(); expect(g_starts == starts, "110 ms after the last start: not yet");
  g_took_us = 4000; pass(20); settle(); pass(); expect(g_starts == starts + 1, "after 120 ms it comes");

  // A finger, a page that moves with it and a popup come first, on every chip.
  starts = g_starts;
  g_touch = true; send(8); pass(200); settle(); pass(200);
  expect(g_starts == starts, "no decoding under a finger");
  g_touch = false; pass(200); settle(); pass();
  // The page moves while one picture is being decoded: it is not drawn into it,
  // the ones that still come make room for each other, and the Bridge, which
  // always has two on their way, sends nothing more until the page stands.
  lv_refr_now(d); const uint16_t before = at(300, 250);
  int told = g_answers;
  send(17); pass(100); starts = g_starts; g_page = true; g_touch = true; settle(); send(18);
  for (int i = 0; i < 20; ++i) { pass(); if (g_on_way < 2) send(19); }
  lv_refr_now(d);
  expect(g_starts == starts && at(300, 250) == before, "nothing is decoded or drawn while a page moves");
  expect(g_answers == told && g_on_way == 2, "and the Bridge is silent");
  g_page = g_touch = false; pass(200); settle(); pass(100); settle(); pass();
  expect(g_on_way == 0, "it hears of all of them afterwards");
  // None being decoded as the finger comes down: two more arrive, one of them
  // makes room and is answered only when the video goes on.
  g_touch = true; told = g_answers; send(5); send(9); pass(200); pass(200);
  expect(g_answers == told && g_on_way == 2, "the answer waits, too");
  g_touch = false; pass(200); settle(); pass();
  expect(g_answers == told + 2 && g_on_way == 0, "each is answered once");
  lv_refr_now(d); expect(at(300, 250) == 0x8009, "it goes on after");
  // A page that moves changes no topic; it does once it stands.
  g_page = true; haBridgeConfig.video = false; pass(600);
  expect(g_topic == "image/416x304/live", "nothing is asked for while a page moves");
  haBridgeConfig.video = true; g_page = false; pass(600);
  g_popup = true; starts = g_starts; send(12); pass(100); pass(600);
  expect(g_starts == starts && g_topics == 0, "a popup ends the video, nothing is loaded under it");
  expect(g_blocks.empty() && g_rested, "nothing of it is kept but the picture shown");
  lv_refr_now(d); expect(at(300, 250) == 0x8009, "the last picture stays");
  g_popup = false; pass(600); expect(g_topic == "image/416x304/live", "closed: it comes back");
  camera_picture::video_arrived("x/camera/door/image/400x304/live", "camera.door", 400, 304, 0, reinterpret_cast<const uint8_t*>("aaaa"), 4);
  camera_picture::video_arrived("x/camera/yard/image/416x304/live", "camera.yard", 416, 304, 0, reinterpret_cast<const uint8_t*>("aaaa"), 4);
  expect(g_blocks.empty(), "another size or camera is not this tile's");

  // The design changed: the corners follow the color behind the card.
  lv_obj_set_style_bg_color(screen, lv_color_hex(0x00FC00), 0);
  pass(); lv_refr_now(d);
  expect(at(100 + 403, 80 + 298) == camera_picture_layout::rgb565(0x00FC00) && at(300, 250) == 0x8009, "corners in the new color");

  // No memory for the pixels: answered, tried again later, the tile keeps its picture.
  g_popup = true; pass(600); g_popup = false; pass(600);
  g_psram = 100000; int answers = g_answers; send(13); pass(100);
  expect(g_answers == answers + 1 && g_stage == 0, "no memory: answered, not decoded");
  send(14); pass(500); expect(g_answers == answers + 1, "and not tried at once again");
  g_psram = 8u << 20; pass(3000); settle(); pass(); lv_refr_now(d);
  expect(at(300, 250) == 0x800E, "it goes on when there is some");

  // Any order of events: never an older picture after a newer one, never a
  // Bridge that waits for an answer.
  g_slow = true;
  std::mt19937 random(3);
  uint32_t sent = 20, shown = 0; bool popup = false;
  for (int i = 0; i < 6000; ++i) {
    if (g_topic.size() && g_on_way < 2 && random() % 3 == 0) { ++sent; send(static_cast<uint8_t>(sent)); }
    if (random() % 400 == 0) popup = !popup;
    g_popup = popup; g_page = random() % 50 == 0; g_touch = random() % 40 == 0;
    if (random() % 300 == 0) { lv_obj_delete(card); card = card_with(screen, tile); }
    if (random() % 200 == 0) camera_picture::show_entity(card, "camera.door");
    pass(1 + random() % 30);
    if (random() % 4 == 0) std::this_thread::sleep_for(std::chrono::microseconds(random() % 900));
    if (random() % 5 == 0) {
      lv_refr_now(d);
      const uint16_t px = at(300, 250);
      if (px & 0x8000) { const uint8_t step = static_cast<uint8_t>(static_cast<uint8_t>(px) - static_cast<uint8_t>(shown)); expect(step < 200, "no older picture after a newer one"); shown = px & 0xFF; }
      expect(at(100 + 403, 80 + 298) == camera_picture_layout::rgb565(0x00FC00), "the corners are never square");
    }
  }
  g_popup = g_page = g_touch = popup = false;
  pass(600); settle(); pass(100); settle(); pass(100); settle(); pass(100);
  ++sent; if (static_cast<uint8_t>(sent) % 11 == 10) ++sent;
  expect(g_on_way == 0, "the Bridge is never left waiting");
  send(static_cast<uint8_t>(sent)); pass(100); settle(); pass(); lv_refr_now(d);
  expect(at(300, 250) == (0x8000 | static_cast<uint8_t>(sent)), "and the last picture is shown");

  // Deleted while its picture is being decoded: nothing is left.
  send(1); pass(100); expect(g_stage != 0, "being decoded");
  lv_obj_delete(card); lv_refr_now(d);
  settle(); pass(); pass(11000); pass(600);
  expect(g_blocks.empty() && g_stage == 0, "a deleted tile leaves nothing behind");
  expect(g_topics == 0, "and asks for nothing");

  // A Bridge without video: stills as often as it can.
  haBridgeConfig.video = false;
  card = card_with(screen, tile); pass(600);
  expect(g_topic == "image/416x304/3s", g_topic.c_str());
  haBridgeConfig.video = true; pass(600);
  expect(g_topic == "image/416x304/live", "video as soon as the Bridge offers it");
  powerManager.sleep = true; pass(600); expect(g_topics == 0, "asleep it ends");
  powerManager.sleep = false; g_stream = true; pass(600); expect(g_topics == 0, "beside the popup's stream too");
  std::printf("tile video: ok, %d pictures decoded\n", g_starts.load());
  std::fflush(stdout); std::_Exit(0);
}
`);
for (const target of ['CONFIG_IDF_TARGET_ESP32P4', 'CONFIG_IDF_TARGET_ESP32S3']) {
  const exe = path.join(out, target + (process.platform === 'win32' ? '.exe' : ''));
  const compile = spawnSync(host.cxx, ['-std=c++17', '-O1', `-D${target}=1`, '-I', shim, '-I', path.join(host.library, 'src'), ...host.flags, '-w', path.join(out, 'test.cpp'),
    host.archive, '-o', exe, ...(process.platform === 'win32' ? [] : ['-lm', '-lpthread'])], {encoding: 'utf8'});
  assert.equal(compile.status, 0, compile.stderr);
  const run = spawnSync(exe, {encoding: 'utf8', timeout: 120000});
  assert.equal(run.status, 0, target + ': ' + run.stdout + run.stderr);
  console.log(target.slice(18) + ' ' + run.stdout.trim());
}
