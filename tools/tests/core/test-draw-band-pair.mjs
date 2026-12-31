// Boards that copy a drawn band to the panel in the background draw the next
// one meanwhile and need two (frame_list.h). The P4 boards have the memory for
// 2x40 KB. The ESP32-S3 has 34 KB in all (480x480, b44): with the first band
// taking everything there was none left for the second, so it parts them. The
// firmware's own allocation runs against a heap with the sizes from the logs.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const display = readRepoFile('src/core/display/display_manager.cpp').replace(/\r\n?/g, '\n');
const allocate = cppFunctionDefinitions(display)
  .filter(item => item.name === 'DisplayManager::allocDrawBuffers').map(item => item.source)
  .find(source => source.includes('internal_reserve_bytes'));
assert.ok(allocate);
const constants = [...display.matchAll(/^static constexpr size_t kInternalDraw(?!Reserve|Restore)\w+\s*=[^;]+;/gm)].map(m => m[0]);
const of = chip => {
  const at = display.indexOf('#if defined(CONFIG_IDF_TARGET_ESP32S3)\n// The ESP32-S3 has 34 KB');
  assert.ok(at > 0);
  const [s3, p4] = display.slice(at, display.indexOf('#endif', at)).split('#else');
  const other = (chip === 's3' ? p4 : s3).match(/^static constexpr[^;]+;/gm);
  return constants.filter(line => !other.includes(line)).join('\n');
};

const run = chip => compileAndRun({
  label: `draw bands ${chip}`,
  harness: String.raw`
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
struct lv_color_t { uint8_t b; };
struct lv_display_t {};
using lv_display_render_mode_t = int;
constexpr uint32_t MALLOC_CAP_INTERNAL = 1, MALLOC_CAP_DMA = 2, MALLOC_CAP_SPIRAM = 4;
size_t g_free = 0, g_largest = 0, g_refuse_after = 99;
std::map<void*, size_t> g_blocks;
size_t heap_caps_get_free_size(uint32_t) { return g_free; }
size_t heap_caps_get_largest_free_block(uint32_t) { return g_largest < g_free ? g_largest : g_free; }
void* heap_caps_aligned_alloc(size_t, size_t bytes, uint32_t caps) {
  if (caps & MALLOC_CAP_SPIRAM) return malloc(bytes);
  if (bytes + 16 > heap_caps_get_largest_free_block(0) || g_refuse_after-- == 0) return nullptr;
  void* p = malloc(bytes);
  g_free -= bytes + 16;
  g_blocks[p] = bytes + 16;
  return p;
}
void heap_caps_free(void* p) { if (g_blocks.count(p)) { g_free += g_blocks[p]; g_blocks.erase(p); } free(p); }
int lv_display_get_color_format(lv_display_t*) { return 0; }
size_t lv_color_format_get_size(int) { return 2; }
size_t g_set = 0;
void lv_display_set_buffers(lv_display_t*, void*, void*, size_t bytes, int) { g_set = bytes; }
int g_width = 480;
namespace grid_layout { int screen_w() { return g_width; } }
namespace display_flush_gate { bool g_armed = true; bool armed() { return g_armed; } }
namespace frame_list { const void *g_first, *g_second; size_t g_bytes; void set_bands(void* a, void* b, size_t n) { g_first = a; g_second = b; g_bytes = n; } }
struct Log { template <class... T> void printf(const char*, T...) {} void println(const char*) {} } Serial;
size_t g_bytes_per_pixel = 2, g_buffer_lines = 0, g_requested_buffer_lines = 0;
bool g_preserved_draw_buffer_active = false, g_fast_internal_draw_buffer = false, g_single_psram_draw_buffer = false;
int g_render_mode = 0;
lv_color_t* g_list_band = nullptr;
size_t draw_buffer_bytes(size_t lines) { return (static_cast<size_t>(g_width) * lines * 2 + 63) / 64 * 64; }
${of(chip)}
struct DisplayManager {
  lv_display_t* disp = reinterpret_cast<lv_display_t*>(8);
  lv_color_t *buf1 = nullptr, *buf2 = nullptr;
  bool allocDrawBuffers(size_t, lv_display_render_mode_t, size_t, bool);
};
${allocate}
int main() {
  const auto once = [](const char* name, int width, size_t free_kb, size_t reserve_kb, size_t largest_kb, size_t lines, bool armed = true, size_t refuse = 99) {
    DisplayManager manager;
    g_width = width;
    g_free = free_kb * 1024;
    g_largest = largest_kb * 1024;
    g_refuse_after = refuse;
    display_flush_gate::g_armed = armed;
    g_list_band = nullptr;
    const bool ok = manager.allocDrawBuffers(lines, 0, reserve_kb * 1024, false);
    std::printf("%s %d %zu %zu %d %d %zu\n", name, ok, g_buffer_lines, frame_list::g_bytes, frame_list::g_first != nullptr, frame_list::g_second != nullptr, g_free / 1024);
    heap_caps_free(manager.buf1);
    if (manager.buf2) heap_caps_free(manager.buf2);
    if (g_list_band) heap_caps_free(g_list_band);
  };
  once("s3", 480, 179, 145, 111, 480);
  once("s3-again", 480, 179, 145, 111, 480);
  once("s3-wide", 800, 179, 145, 111, 480);
  once("s3-wider", 1024, 170, 145, 111, 600);
  once("s3-torn", 480, 179, 145, 111, 480, true, 1);
  once("s3-ota", 480, 179, 145, 111, 8);
  once("v2", 1280, 346, 150, 231, 800);
  once("v2-tight", 1280, 200, 150, 231, 800);
  once("alone", 480, 179, 145, 111, 480, false);
}
`,
});
const s3Out = run('s3');
if (s3Out === null) process.exit(0);
const table = out => Object.fromEntries(out.trim().split('\n').map(line => {
  const [name, ok, lines, bytes, first, second, left] = line.split(' ');
  return [name, {ok: +ok, lines: +lines, bytes: +bytes, bands: +first + +second, left: +left}];
}));
const s3 = table(s3Out);
// b44: 35 rows in one band, 36 here; two of 17 leave the same memory free.
assert.deepEqual([s3.s3.bands, s3.s3.lines, s3.s3.ok], [2, 17, 1]);
assert.ok(s3.s3.left >= 145, 'the reserve for Wi-Fi and the web server stays');
assert.deepEqual(s3['s3-again'], s3.s3);
assert.deepEqual([s3['s3-wide'].bands, s3['s3-wide'].lines], [2, 10], '800 px');
// 25 KB for 1024 px are 6 rows each: too few, one band as before (12 rows are
// below its own least, so the PSRAM pair as before).
assert.equal(s3['s3-wider'].bands, 0);
// The second half does not fit any more: one band of everything, not of half.
assert.deepEqual([s3['s3-torn'].bands, s3['s3-torn'].lines], [1, 36]);
assert.equal(s3['s3-ota'].bands, 0, 'the small buffer of an update stays in PSRAM');
assert.deepEqual([s3.alone.bands, s3.alone.lines], [1, 36], 'without the task: as until b44');

const p4 = table(run('p4'));
assert.deepEqual([p4.v2.bands, p4.v2.lines, p4.v2.bytes], [2, 16, 40960], 'the V2 keeps its 2x40 KB');
assert.deepEqual([p4['v2-tight'].bands, p4['v2-tight'].lines], [1, 16], 'and one of 40 KB where two do not fit');
console.log(`Draw bands: S3 2x${s3.s3.lines} rows instead of 1x36, V2 2x${p4.v2.lines} as before`);
