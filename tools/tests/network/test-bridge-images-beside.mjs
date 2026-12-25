// The Bridge's pictures are decoded beside the display on the S3 and the S31
// (bridge_images.cpp, picture_decoder.cpp): the loop that reads the touch did
// it and stood still for about 100 ms with every new cover or vacuum map (S3
// logs 2026-12-23). The two real files run here, the decoder on a thread of its
// own, with a heap that spoils what is freed. Pictures of several tiles come,
// are replaced and cleared at random: nobody ever sees an older picture after
// a newer one, the last one of each always arrives, the pixels a tile takes are
// those of its picture, the decoder never reads bytes that were given back, and
// nothing is left over. A tile that asks at once never decodes in the loop.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n/g, '\n');
const files = {
  'Arduino.h': `#pragma once
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#define ARDUINO_RUNNING_CORE 1
uint32_t millis();
struct String {
  std::string text;
  String(const char* t = "") : text(t) {}
  size_t length() const { return text.size(); }
  const char* c_str() const { return text.c_str(); }
};
struct SerialShim { void printf(const char* format, ...); };
extern SerialShim Serial;
// A name of its own beside a C library that has one.
#define strlcpy shim_strlcpy
size_t strlcpy(char* out, const char* in, size_t size);
#if defined(_WIN32)
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif
`,
  'esp_heap_caps.h': `#pragma once
#include <cstddef>
#include <cstdint>
constexpr uint32_t MALLOC_CAP_INTERNAL = 1, MALLOC_CAP_SPIRAM = 2, MALLOC_CAP_8BIT = 4;
void* heap_caps_malloc(size_t bytes, uint32_t caps);
void heap_caps_free(void* memory);
inline size_t heap_caps_get_free_size(uint32_t) { return 60000; }
inline size_t heap_caps_get_minimum_free_size(uint32_t) { return 60000; }
`,
  'freertos/FreeRTOS.h': `#pragma once
#include <cstdint>
constexpr uint32_t portMAX_DELAY = 0xFFFFFFFFu;
constexpr int pdTRUE = 1, pdPASS = 1, tskIDLE_PRIORITY = 0;
`,
  'freertos/task.h': `#pragma once
#include <cstdint>
struct ShimTask;
using TaskHandle_t = ShimTask*;
void xTaskNotifyGive(TaskHandle_t);
void ulTaskNotifyTake(int, uint32_t);
`,
  'freertos/idf_additions.h': `#pragma once
#include "freertos/task.h"
int xTaskCreatePinnedToCoreWithCaps(void (*run)(void*), const char*, uint32_t, void*, int, TaskHandle_t* out, int, uint32_t);
`,
  'src/core/tasks/idle_gives_way.h': '#pragma once\nnamespace idle_gives_way { inline void rest() {} }\n',
  'src/network/mqtt/mqtt_handlers.h': '#pragma once\n#include <cstdint>\ninline uint32_t mqttLastMediaCommandMs() { return 0; }\n',
  'src/network/mqtt/mqtt_topics.h': '#pragma once\n#include <Arduino.h>\nstruct Topics { String prefix; const String& haPrefix() const { return prefix; } };\ninline Topics mqttTopics;\n',
  'src/tiles/config/grid_layout.h': '#pragma once\nnamespace grid_layout { inline int screen_w() { return 480; } inline int screen_h() { return 480; } }\n',
  'src/tiles/runtime/tile_renderer.h': '#pragma once\nvoid tile_renderer_media_picture_arrived(const char* entity);\n',
  'src/ui/popups/media/media_popup_layout.h': '#pragma once\nnamespace media_popup_layout { constexpr int kLeftCoverSide = 218; }\n',
  'src/ui/popups/popup_layout.h': '#pragma once\n',
  'src/types/camera/picture.h': '#pragma once\n#include <cstddef>\n#include <cstdint>\nnamespace camera_picture { void arrived(const char* entity); inline void video_arrived(const char*, const char*, uint16_t, uint16_t, uint8_t, const uint8_t*, size_t) {} }\n',
  'src/types/media/cover_size.h': '#pragma once\nnamespace media_layout { constexpr int largest_tile_cover() { return 251; } }\n',
  'src/types/vacuum/vacuum_map.h': '#pragma once\nnamespace vacuum_map { void arrived(const char* entity); }\n',
  'src/ui/screensaver/image_screensaver.h': `#pragma once
#include <cstddef>
#include <cstdint>
void image_screensaver_picture_arrived(const char* entity);
uint16_t* image_screensaver_decode_software(const uint8_t* data, size_t len, bool native, uint16_t& w, uint16_t& h);
`,
  'src/core/memory/psram_static.h': read('src/core/memory/psram_static.h'),
};
const harness = String.raw`
#define CONFIG_IDF_TARGET_ESP32S3 1
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <random>
#include <thread>
#include "freertos/task.h"

static const auto g_begin = std::chrono::steady_clock::now();
// A second passes in 50 ms, so pixels nobody takes expire here, too.
uint32_t millis() { return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - g_begin).count() / 50); }
// Sleeping would last until the host's next timer tick, 15 ms on Windows.
static void nap(int us) {
  const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(us);
  while (std::chrono::steady_clock::now() < until) std::this_thread::yield();
}
SerialShim Serial;
void SerialShim::printf(const char*, ...) {}
size_t strlcpy(char* out, const char* in, size_t size) { std::snprintf(out, size, "%s", in); return std::strlen(in); }

// What is freed is spoiled first.
static std::mutex g_heap;
static std::map<void*, size_t> g_blocks;
void* heap_caps_malloc(size_t bytes, uint32_t) { void* p = std::malloc(bytes); std::lock_guard<std::mutex> l(g_heap); g_blocks[p] = bytes; return p; }
void heap_caps_free(void* p) {
  if (!p) return;
  { std::lock_guard<std::mutex> l(g_heap); if (!g_blocks.count(p)) std::abort(); std::memset(p, 0xDD, g_blocks[p]); g_blocks.erase(p); }
  std::free(p);
}
struct ShimTask { std::mutex m; std::condition_variable cv; bool given = false; };
static ShimTask g_shim;
static bool g_no_task = false;
int xTaskCreatePinnedToCoreWithCaps(void (*run)(void*), const char*, uint32_t, void* arg, int, TaskHandle_t* out, int, uint32_t) {
  if (g_no_task) return 0;
  *out = &g_shim; std::thread(run, arg).detach(); return 1;
}
void xTaskNotifyGive(TaskHandle_t t) { { std::lock_guard<std::mutex> l(t->m); t->given = true; } t->cv.notify_one(); }
void ulTaskNotifyTake(int, uint32_t) { std::unique_lock<std::mutex> l(g_shim.m); g_shim.cv.wait(l, [] { return g_shim.given; }); g_shim.given = false; }

// A picture's bytes: FF D8, its number in every following pair.
static std::atomic<int> g_bad{0}, g_beside{0};
static std::thread::id g_loop;
static uint32_t number_of(const uint8_t* data, size_t len) {
  const uint32_t number = data[2] | data[3] << 8;
  for (size_t i = 2; i + 1 < len; i += 2) if ((data[i] | data[i + 1] << 8) != static_cast<int>(number)) { ++g_bad; return 0; }
  return data[0] == 0xFF && data[1] == 0xD8 ? number : (++g_bad, 0);
}
uint16_t* image_screensaver_decode_software(const uint8_t* data, size_t len, bool native, uint16_t& w, uint16_t& h) {
  if (std::this_thread::get_id() != g_loop) ++g_beside;
  const uint32_t before = number_of(data, len);
  nap(before % 3000);
  if (number_of(data, len) != before) ++g_bad;
  if (before % 23 == 0) return nullptr;  // one that cannot be decoded
  w = 8; h = 2;
  uint16_t* pixels = static_cast<uint16_t*>(std::malloc(w * h * 2));
  for (int i = 0; i < w * h; ++i) pixels[i] = static_cast<uint16_t>(native ? before : (before << 8 | before >> 8));
  return pixels;
}
#include "src/network/bridge/picture_decoder.cpp"
#include "src/network/bridge/bridge_images.cpp"

struct Tile { const char* entity; const char* topic; int w, h; uint8_t fit; bool due; uint32_t sent, shown; bool cleared; };
static Tile g_tiles[] = {
    {"media_player.a", "ha/statestream/media_player/a/image/251x251", 251, 251, 0, false, 0, 0, true},
    {"media_player.b", "ha/statestream/media_player/b/image/251x251", 251, 251, 0, false, 0, 0, true},
    {"camera.map", "ha/statestream/camera/map/image/308x308/fit", 308, 308, 1, false, 0, 0, true},
    {"camera.door", "ha/statestream/camera/door/image/146x122", 146, 122, 0, false, 0, 0, true},
    {"camera.door", "ha/statestream/camera/door/image/224x122", 224, 122, 0, false, 0, 0, true},
    // The screensaver's own size does not go through the decoder.
    {"image.wall", "ha/statestream/image/wall/image/480x480", 480, 480, 0, false, 0, 0, true},
};
static void tell(const char* entity) { for (Tile& tile : g_tiles) if (!std::strcmp(tile.entity, entity)) tile.due = true; }
void tile_renderer_media_picture_arrived(const char* e) { tell(e); }
void image_screensaver_picture_arrived(const char*) {}
namespace camera_picture { void arrived(const char* e) { tell(e); } }
namespace vacuum_map { void arrived(const char*) {} }

static int fail(const char* what, int line) { std::printf("FAIL %d %s\n", line, what); return 1; }
#define CHECK(x) do { if (!(x)) return fail(#x, __LINE__); } while (0)

static uint32_t g_number = 0;
static int g_in_loop = 0;
static void send(Tile& tile, bool clear) {
  if (clear) { bridge_images::handleMqttMessage(tile.topic, nullptr, 0); tile.cleared = true; tile.sent = 0; return; }
  char head[64];
  const int n = std::snprintf(head, sizeof(head), "HTIMG1 %016x %dx%d\n", ++g_number, tile.w, tile.h);
  uint8_t message[600];
  const size_t bytes = 2 + 2 * (20 + g_number % 200);
  std::memcpy(message, head, n);
  message[n] = 0xFF; message[n + 1] = 0xD8;
  for (size_t i = 2; i < bytes; i += 2) { message[n + i] = g_number & 0xFF; message[n + i + 1] = g_number >> 8; }
  bridge_images::handleMqttMessage(tile.topic, message, n + bytes);
  tile.cleared = false;
  tile.sent = g_number;
}
// A tile looks after its picture as the firmware's do.
static int look(Tile& tile, bool expects_beside) {
  if (!tile.due) return 0;
  tile.due = false;
  const auto* picture = bridge_images::find(tile.entity, tile.w, tile.h, tile.fit);
  if (!picture) return 0;
  const uint32_t number = number_of(picture->jpeg, picture->length);
  char key[20];
  std::snprintf(key, sizeof(key), "%016x", number);
  CHECK(!std::strcmp(key, picture->key));
  CHECK(number >= tile.shown);  // never an older one again
  if (number == tile.shown) return 0;
  const bool native = std::strncmp(tile.entity, "media_player.", 13) != 0;
  uint16_t w = 0, h = 0;
  uint16_t* pixels = bridge_images::takePixels(picture->jpeg, native, w, h);
  if (!pixels) {
    if (expects_beside && number % 23 && tile.w != 480) return fail("a tile had to decode in the loop", static_cast<int>(number));
    ++g_in_loop;
    pixels = image_screensaver_decode_software(picture->jpeg, picture->length, native, w, h);
  }
  if (pixels) {
    CHECK(w == 8 && h == 2);
    CHECK(pixels[5] == static_cast<uint16_t>(native ? number : (number << 8 | number >> 8)));
    std::free(pixels);
  }
  tile.shown = number;
  return 0;
}
static int run(int passes, int busy_percent, bool prompt, unsigned seed) {
  std::mt19937 random(seed);
  for (int pass = 0; pass < passes; ++pass) {
    if (static_cast<int>(random() % 100) < busy_percent) send(g_tiles[random() % 6], random() % 9 == 0);
    bridge_images::service();
    for (Tile& tile : g_tiles) if (prompt || random() % 4 == 0) { if (look(tile, prompt)) return 1; }
    nap(random() % 400);
  }
  // The rest comes in.
  for (int pass = 0; pass < 200; ++pass) {
    bridge_images::service();
    for (Tile& tile : g_tiles) if (look(tile, prompt)) return 1;
    nap(500);
  }
  for (Tile& tile : g_tiles) {
    const auto* picture = bridge_images::find(tile.entity, tile.w, tile.h, tile.fit);
    CHECK((picture != nullptr) == !tile.cleared);
    if (picture) CHECK(tile.shown == tile.sent && number_of(picture->jpeg, picture->length) == tile.sent);
  }
  return 0;
}
int main() {
  g_loop = std::this_thread::get_id();
  // Without the task a picture is there at once, as before.
  g_no_task = true;
  send(g_tiles[2], false);
  CHECK(bridge_images::find("camera.map", 308, 308, 1) != nullptr && g_tiles[2].due);
  if (look(g_tiles[2], false)) return 1;
  g_no_task = false;
  // As it goes at home: a picture now and then, tiles that show it at once.
  if (run(1500, 4, true, 1)) return 1;
  CHECK(g_beside > 20);
  const int slow = g_in_loop;
  // More than the decoder takes, tiles that look now and then.
  for (unsigned seed = 2; seed < 6; ++seed) if (run(1500, 60, false, seed)) return 1;
  CHECK(g_bad == 0);
  // Nothing is left once every picture is cleared.
  for (Tile& tile : g_tiles) send(tile, true);
  for (int i = 0; i < 100; ++i) { bridge_images::service(); nap(1000); }
  CHECK(g_blocks.size() == 2);  // the two tables
  std::printf("OK %d beside the display, %d of %u in the loop, %d of them in the calm run\n", g_beside.load(), g_in_loop, g_number, slow);
  std::fflush(stdout);
  std::_Exit(0);
}
`;
const ran = compileAndRun({label: 'Bridge pictures beside the display', harness, files});
if (ran === null) process.exit(0);
assert.match(ran, /^OK \d+ beside/m);
if (process.env.VERBOSE) console.log(ran);

// The chips without the hardware decoder only, and every way to a picture asks
// for the finished pixels first.
const decoder = read('src/network/bridge/picture_decoder.cpp');
assert.match(decoder, /#if defined\(CONFIG_IDF_TARGET_ESP32S3\) \|\| defined\(CONFIG_IDF_TARGET_ESP32S31\)/);
assert.match(decoder, /"pictures", kStackBytes, nullptr, tskIDLE_PRIORITY \+ 1, &g_task,/, 'never above the network worker on that core');
assert.match(read('src/ui/screensaver/image_screensaver.cpp'), /if \(uint16_t\* ready = bridge_images::takePixels\(data, true, out_w, out_h\)\) return ready;/);
assert.match(read('src/tiles/runtime/tile_renderer.cpp'), /if \(uint16_t\* ready = bridge_images::takePixels\(data, false, ctx\.w, ctx\.h\)\) return ready;/);
assert.match(read('src/types/camera/picture.cpp'), /void service\(\) \{\s*bridge_images::service\(\);/);
console.log('Bridge pictures decoded beside the display: newest last, right pixels, nothing freed too early or left: PASS');
