// The ESP32-S3's camera in full screen: decoded straight into the framebuffer the
// panel does not send, then the panel goes over to it (rgb_full_frames.cpp).
// The real code runs against a panel that reads its rows one after another out
// of the PSRAM, all the time, as the chip does: every picture it has sent is
// looked at. It is the UI or one picture of the video, never pieces of two, black
// around it, and nothing that still lay in the CPU's cache.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = (file) => readRepoFile(file).replace(/\r\n?/g, '\n');
const stream = read('src/video/camera_stream.cpp');
const cut = (from, to) => {
  const at = stream.indexOf(from);
  assert.ok(at >= 0, from);
  const end = stream.indexOf(to, at);
  assert.ok(end > at, to);
  return stream.slice(at, end);
};

const harness = String.raw`
#include <Arduino.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#include "full_frames.inc"
#include "src/video/picture_fit.h"

#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
constexpr uint16_t kUi = 0x7FFF;
constexpr uint16_t kStale = 0x6AAA;  // in the PSRAM, never written back

struct Panel {
  int w, h, all, blank, chunk;
  uint32_t period_us;
  bool lazy;       // the cache keeps everything until it is written back
  uint32_t fetch_us;  // so early the DMA has the way to the next frame
  std::vector<uint16_t> cpu[2], psram[2];
  int shown = 0, sent = 0, next = 0, fetched = 0;
  uint64_t frame_begun = 0;
  int line = 0;
  bool latched = false;
  std::vector<uint16_t> glass;
  std::vector<int> seen;
  uint32_t frames = 0;
} p;
uint64_t g_now = 1000000;
picture_fit::Rect g_place;
int g_mixed = 0;

void put(int fb, int row, int x, int n, uint16_t value) {
  std::fill_n(p.cpu[fb].begin() + row * p.w + x, n, value);
  if (!p.lazy) std::fill_n(p.psram[fb].begin() + row * p.w + x, n, value);
}
// What the panel has sent: which picture, -1 the UI, 0 black.
int look() {
  if (std::all_of(p.glass.begin(), p.glass.end(), [](uint16_t v) { return v == kUi; })) return -1;
  int id = 0;
  for (int y = 0; y < p.h; ++y) for (int x = 0; x < p.w; ++x) {
    const uint16_t v = p.glass[y * p.w + x];
    const bool in = y >= g_place.y && y < g_place.y + g_place.h && x >= g_place.x && x < g_place.x + g_place.w;
    if (!in) { if (v) { std::printf("%d,%d beside the picture is %04x\n", x, y, v); std::exit(1); } continue; }
    if (!id) id = v ? v : -2;
    if ((v ? v : -2) != id) { std::printf("%d,%d is of picture %d, above it %d\n", x, y, v, id); std::exit(1); }
  }
  return id == -2 ? 0 : id;
}
void advance(uint64_t us) {
  const uint64_t until = g_now + us;
  for (;;) {
    const uint64_t line_at = p.frame_begun + static_cast<uint64_t>(p.line + 1) * p.period_us / p.all;
    const uint64_t latch_at = p.frame_begun + p.period_us - p.fetch_us;
    if (!p.latched && latch_at <= std::min(line_at, until)) { p.fetched = p.next; p.latched = true; }
    if (line_at > until) break;
    // Rows of a bounce buffer are read together, two buffers ahead of the glass.
    const int row = p.line - p.blank;
    if (row >= 0 && row < p.h && row % p.chunk == 0) {
      const int n = std::min(p.chunk, p.h - row);
      std::copy_n(p.psram[p.sent].begin() + row * p.w, n * p.w, p.glass.begin() + row * p.w);
    }
    if (++p.line < p.all) continue;
    p.line = 0;
    g_now = line_at;
    p.frame_begun += p.period_us;
    p.seen.push_back(look());
    p.sent = p.fetched;
    p.latched = false;
    ++p.frames;
    rgb_readout::noteFrameEnd(static_cast<uint32_t>(g_now));
  }
  g_now = until;
}
uint32_t micros() { return static_cast<uint32_t>(g_now); }
uint32_t millis() { return static_cast<uint32_t>(g_now / 1000); }
int64_t esp_timer_get_time() { return static_cast<int64_t>(g_now); }
void delay(uint32_t ms) { advance(ms * 1000ull); }
void delayMicroseconds(uint32_t us) { advance(us); }
void vTaskDelay(uint32_t ticks) { advance(ticks * 1000ull); }
extern "C" int Cache_WriteBack_Addr(uint32_t, uint32_t bytes) {
  CHECK(bytes == static_cast<uint32_t>(p.w * p.h * 2));
  // Only one is written at a time: all that lies in the cache.
  for (int fb = 0; fb < 2; ++fb) if (fb != p.shown) p.psram[fb] = p.cpu[fb];
  advance(900);
  // Now and then the switch falls right before a frame's end, when the DMA
  // already has the way to the next one.
  if (g_now % 5 == 0) {
    const uint64_t at = p.frame_begun + p.period_us - 30 - g_now % 400;
    if (at > g_now) advance(at - g_now);
  }
  return 0;
}
int esp_lcd_panel_draw_bitmap(esp_lcd_panel_handle_t, int x0, int y0, int x1, int y1, const void* data) {
  CHECK(x0 == 0 && y0 == 0 && x1 == p.w && y1 == p.h);
  const int fb = data == p.cpu[0].data() ? 0 : 1;
  CHECK(data == p.cpu[fb].data() && fb != p.shown);
  // The driver goes over first and writes back behind it, sooner or later.
  p.next = fb;
  advance(g_now % 3 ? 20 + g_now % 700 : 10);
  return ESP_OK;
}

// ---- The decoder: 16 rows at a time ----
using jpeg_error_t = int;
constexpr int JPEG_ERR_OK = 0, JPEG_ERR_NO_MEM = -3;
struct SoftJpegDecoder {
  int handle = 0; uint16_t width = 0, height = 0;
  struct { uint8_t* outbuf; } io{};
  jpeg_error_t begin(const uint8_t*, size_t);
  void close() {}
};
SoftJpegDecoder g_full_decoder;
uint16_t g_pic_w = 0, g_pic_h = 0, g_pic_id = 0;
uint32_t g_decode_us = 0;
bool g_broken = false;
jpeg_error_t SoftJpegDecoder::begin(const uint8_t*, size_t) { width = g_pic_w; height = g_pic_h; advance(300); return JPEG_ERR_OK; }
int g_narrow_used = 0;
// Rows copied and cleared by the CPU reach the PSRAM as the decoder's do.
void settle() { if (!p.lazy) for (int fb = 0; fb < 2; ++fb) if (fb != p.shown) p.psram[fb] = p.cpu[fb]; }
jpeg_error_t jpeg_dec_process(int, decltype(SoftJpegDecoder::io)* io) {
  auto* out = reinterpret_cast<uint16_t*>(io->outbuf);
  CHECK(reinterpret_cast<uintptr_t>(out) % 16 == 0);
  int fb = -1;
  for (int i = 0; i < 2; ++i) if (out >= p.cpu[i].data() && out < p.cpu[i].data() + p.w * p.h) fb = i;
  if (fb < 0) ++g_narrow_used;
  const int first = fb < 0 ? 0 : static_cast<int>(out - p.cpu[fb].data()) / p.w;
  if (fb >= 0) CHECK(g_pic_w == p.w && fb != p.shown && first + g_pic_h <= p.h);
  settle();
  const int pieces = (g_pic_h + 15) / 16;
  for (int piece = 0; piece < pieces; ++piece) {
    advance(g_decode_us / pieces);
    if (g_broken && piece == pieces / 2) return -9;
    for (int y = piece * 16; y < std::min(piece * 16 + 16, static_cast<int>(g_pic_h)); ++y) {
      if (fb < 0) std::fill_n(out + y * g_pic_w, g_pic_w, g_pic_id);
      else put(fb, first + y, 0, p.w, g_pic_id);
    }
  }
  return JPEG_ERR_OK;
}
constexpr int MALLOC_CAP_INTERNAL = 1, MALLOC_CAP_8BIT = 2, MALLOC_CAP_SPIRAM = 4;
int g_taken = 0;
void* heap_caps_aligned_alloc(size_t align, size_t bytes, int) { ++g_taken; return ::operator new(bytes, std::align_val_t(align)); }
void heap_caps_free(void* at) { if (at) { --g_taken; ::operator delete(at, std::align_val_t(64)); } }
size_t heap_caps_get_free_size(int) { return 0; }
uint16_t g_full_width = 0, g_full_height = 0;
uint32_t g_full_failed = 0;
size_t g_jpeg_internal_bytes = 0, g_jpeg_psram_bytes = 0;

${cut('struct FullAround {', '// esp_new_jpeg asks for its tables')}

// As process_full_frame() goes.
bool picture(uint16_t id, uint32_t decode_us) {
  g_pic_id = id;
  g_decode_us = decode_us;
  size_t bytes = 0;
  uint16_t* const frame = rgb_full_frames::acquire(bytes);
  CHECK(frame && bytes == static_cast<size_t>(g_full_width) * g_full_height * 2);
  picture_fit::Rect place;
  uint32_t waited = 0;
  if (!decode_full_frame(nullptr, 0, frame, place, waited)) return false;
  settle();
  const int top = (p.h - g_full_height) / 2;
  g_place = place;
  g_place.y += top;
  return rgb_full_frames::submit();
}

int g_rotation = 0;
bool g_free = true;
struct Kind { int w, h, all, blank, chunk; uint32_t period_us; };
double run(const Kind& kind, bool lazy, int quarters, int pic_w, int pic_h, uint32_t fastest_us, unsigned seed) {
  std::mt19937 random(seed);
  const auto any = [&](uint32_t from, uint32_t to) { return from + random() % (to - from + 1); };
  p = Panel{kind.w, kind.h, kind.all, kind.blank, kind.chunk, kind.period_us, lazy, kind.chunk > 1 ? 0u : 220u, {}, {}, 0, 0, 0, 0, g_now, 0, false, {}, {}, 0};
  for (auto* one : {&p.cpu[0], &p.cpu[1]}) one->assign(kind.w * kind.h, kUi);
  p.psram[0] = p.cpu[0];
  p.psram[1].assign(kind.w * kind.h, kStale);
  p.glass.assign(kind.w * kind.h, kUi);
  g_place = {};
  rgb_readout::g_frames_ended = 0xFFFFFFF0u;  // it may go round
  rgb_readout::setPanel(kind.chunk > 1 ? rgb_readout::bounce_lines(kind.all, kind.h, kind.chunk)
                                       : rgb_readout::Lines{static_cast<uint32_t>(kind.all), static_cast<uint32_t>(kind.blank)}, kind.period_us);
  g_rotation = quarters;
  rgb_full_frames::Panel panel;
  panel.handle = &p;
  panel.framebuffers[0] = p.cpu[0].data();
  panel.framebuffers[1] = p.cpu[1].data();
  panel.width = kind.w;
  panel.height = kind.h;
  panel.take = [] { return g_free; };
  panel.shown = [] { return static_cast<uint8_t>(p.shown); };
  panel.shows = [](uint8_t fb) { p.shown = fb; };
  panel.quarters = [] { return static_cast<uint8_t>(g_rotation); };
  rgb_full_frames::offer(panel);
  g_full_around[0] = g_full_around[1] = FullAround{};
  advance(any(100000, 200000));
  uint16_t turn = 1;
  CHECK(rgb_full_frames::info(g_full_width, g_full_height, turn));
  CHECK(g_full_width == kind.w && g_full_height == kind.h / 16 * 16 && turn == quarters * 90);
  g_full_turn = turn;
  g_pic_w = static_cast<uint16_t>(pic_w);
  g_pic_h = static_cast<uint16_t>(pic_h);
  // A flash write has them: the popup stays.
  g_free = false;
  CHECK(!rgb_full_frames::begin(true) && !rgb_full_frames::active());
  g_free = true;
  CHECK(rgb_full_frames::begin(true) && rgb_full_frames::active() && !rgb_full_frames::switching());
  advance(any(0, 300000));
  CHECK(std::all_of(p.seen.begin(), p.seen.end(), [](int id) { return id == -1; }));
  p.seen.clear();
  const uint64_t from = g_now;
  constexpr int kPictures = 60;
  for (int i = 1; i <= kPictures; ++i) {
    if (i == 20) { g_broken = true; CHECK(!picture(999, any(fastest_us, 2 * fastest_us))); g_broken = false; }
    CHECK(picture(static_cast<uint16_t>(i), any(fastest_us, 2 * fastest_us)));
    CHECK(rgb_full_frames::switching());
    if (i % 7 == 0) advance(any(0, 60000));
    else advance(any(100, 4000));
  }
  const double rate = kPictures * 1e6 / static_cast<double>(g_now - from);
  advance(100000);
  CHECK(!rgb_full_frames::switching());
  // In their order, and the last one stays.
  std::vector<int> ids = p.seen;
  CHECK(std::is_sorted(ids.begin(), ids.end()) && ids.back() == kPictures);
  ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
  CHECK(static_cast<int>(ids.size()) >= kPictures - 2 && ids[0] <= 1);
  // The end: the UI draws into the other one, right behind a switch, and
  // none of it is seen before it is shown.
  CHECK(picture(kPictures + 1, fastest_us));
  rgb_full_frames::end();
  CHECK(!rgb_full_frames::active() && !rgb_full_frames::submit());
  const int hidden = p.shown ^ 1;
  for (int y = 0; y < p.h; ++y) put(hidden, y, 0, p.w, kStale);
  p.psram[hidden] = p.cpu[hidden];
  p.seen.clear();
  advance(3 * kind.period_us);
  CHECK(p.seen.back() == kPictures + 1);
  return rate;
}
int main() {
  const Kind guition{480, 480, 518, 38, 1, 23655};
  const Kind seven{800, 480, 516, 36, 20, 30222};
  const Kind seven_b{1024, 600, 635, 35, 20, 40640};
  double rate = 0;
  for (unsigned seed = 1; seed <= 5; ++seed) for (const bool lazy : {false, true}) {
    rate = run(guition, lazy, 2, 480, 270, 26000, seed);
    run(guition, lazy, 0, 480, 360, 34000, seed);
    run(guition, lazy, 0, 480, 480, 46000, seed);
    CHECK(g_narrow_used == 0);
    run(guition, lazy, 1, 270, 480, 26000, seed);
    CHECK(g_narrow_used > 0);
    run(seven, lazy, 0, 800, 450, 62000, seed);
    g_narrow_used = 0;
    run(seven, lazy, 3, 270, 480, 26000, seed);
    run(seven, lazy, 2, 640, 480, 53000, seed);
    CHECK(g_narrow_used > 0);
    g_narrow_used = 0;
    run(seven_b, lazy, 0, 1024, 576, 100000, seed);
    CHECK(g_narrow_used == 0);
  }
  // Black at once where the UI has nothing to show.
  p.seen.clear();
  CHECK(rgb_full_frames::begin(false));
  advance(200000);
  CHECK(p.seen.back() == 0);
  rgb_full_frames::end();
  close_full_decoder();
  CHECK(g_taken == 0);
  std::printf("ok, about %.0f pictures a second at 26 to 52 ms each\n", rate);
}
`;
const out = compileAndRun({
  label: "the S3's full frames",
  files: {
    'src/devices/device_select.h': '#pragma once\n#define DEVICE_ESP32_S3_RGB_480 1\n',
    'src/core/display/frame_pace.h': '#pragma once\n#include <cstdint>\nnamespace frame_pace { inline bool g_active = false; struct Lead { void wrote(uint32_t) {} uint32_t us() { return 0; } }; inline Lead g_lead; }\n',
    'Arduino.h': `#pragma once
#include <cstdint>
#include <cstdio>
#include <cstddef>
struct Log { template <typename... A> void printf(const char*, A...) {} void println(const char*) {} };
inline Log Serial;
uint32_t millis(); uint32_t micros(); void delay(uint32_t ms); void delayMicroseconds(uint32_t us); void vTaskDelay(uint32_t ticks);
#define pdMS_TO_TICKS(ms) (ms)
#define ESP_OK 0
`,
    // Addresses are longer here than on the chip.
    'full_frames.inc': read('src/devices/common/rgb_full_frames.cpp')
      .replace('reinterpret_cast<uint32_t>(', 'static_cast<uint32_t>(reinterpret_cast<uintptr_t>(').replace('(framebuffer), static_cast<uint32_t>(g_panel', '(framebuffer)), static_cast<uint32_t>(g_panel'),
    'esp_attr.h': '#pragma once\n#define IRAM_ATTR\n#define DRAM_ATTR\n',
    'esp_timer.h': '#pragma once\n#include <cstdint>\nint64_t esp_timer_get_time();\n',
    'rom/cache.h': '#pragma once\n#include <cstdint>\nextern "C" int Cache_WriteBack_Addr(uint32_t at, uint32_t bytes);\n',
    'esp_lcd_panel_ops.h': '#pragma once\nusing esp_lcd_panel_handle_t = void*;\nint esp_lcd_panel_draw_bitmap(esp_lcd_panel_handle_t, int, int, int, int, const void*);\n',
  },
  harness,
});
if (out !== null) assert.match(out, /^ok/m);

// Every S3 board gives its framebuffers and leaves them alone meanwhile.
const profiles = JSON.parse(read('tools/device-profiles.json')).profiles.filter((one) => one.chipFamily === 'ESP32-S3');
assert.ok(profiles.length >= 10);
const shared = read('src/devices/common/rgb_sliding_display.h');
assert.match(shared, /rgb_full_frames::offer\(full\);/);
for (const {define} of profiles) {
  const name = define.replace(/^DEVICE_/, '').toLowerCase();
  const driver = read(`src/devices/${name}/device_${name}.cpp`);
  const own = /rgb_full_frames::offer\(full\);/.test(driver);
  assert.ok(own || /public RgbSlidingDisplay/.test(driver), `${name}: its framebuffers`);
  assert.match(own ? driver : shared, /!rgb_full_frames::active\(\)/, `${name}: no page moves under the video`);
  if (/bool beginAtomicFrame\(/.test(driver)) {
    assert.match(driver, /if \(storage_transition_ \|\| rgb_full_frames::active\(\)\) return false;/, `${name}: nothing is drawn out of sight meanwhile`);
  }
}
console.log(`The S3's full screen: whole pictures only, on every panel and at every moment${out ? ` (${out.trim()})` : ''}`);
