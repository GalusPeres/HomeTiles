// The Panda Touch draws each picture into the framebuffer the panel does not
// read. Turned by 180 degrees every area was turned in its own place instead of
// going to the opposite one, while the touch point was mirrored over the whole
// screen. And every picture began with a copy of all 768 KB, so a clock that
// changed cost as much as a page. The driver's own functions draw here: the
// panel shows whole pictures in both positions, only what the last picture
// changed is copied, and nothing is written into the framebuffer the panel
// still reads.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const driver = readRepoFile('src/devices/btt_panda_touch/device_btt_panda_touch.cpp').replace(/\r\n?/g, '\n');
const take = (start) => {
  const at = driver.indexOf(`\n${start}`) + 1;
  assert.ok(at > 0, start);
  return driver.slice(at, driver.indexOf('\n}\n', at) + 3);
};
const functions = ['void syncRegion(uint16_t* buffer', 'void syncRegion(int32_t x', 'void waitForSwitch()', 'void beginFrame()',
  'void displayPushPixels(int32_t x', 'void displayWaitDisplay()', 'void displayFillScreen(', 'void displaySetRotation('].map(take).join('\n');

const out = compileAndRun({
  label: 'Panda Touch pictures',
  harness: String.raw`
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <vector>
#include "src/core/display/frame_pace.h"
#include "src/devices/common/frame_pair.h"
#include "src/devices/common/changed_copy.h"
#include "src/devices/common/turned_copy.h"
using esp_err_t = int;
#define ESP_OK 0
#define ESP_CACHE_MSYNC_FLAG_DIR_C2M 1
#define ESP_CACHE_MSYNC_FLAG_UNALIGNED 2
struct { template <typename... A> void println(A...) {} template <typename... A> void printf(const char*, A...) {} } Serial;
inline const char* esp_err_to_name(int) { return ""; }
constexpr int16_t kScreenWidth = 80, kScreenHeight = 48;
constexpr uint32_t kSwitchTimeoutMs = 100;
constexpr size_t kPixels = static_cast<size_t>(kScreenWidth) * kScreenHeight;
// What the CPU wrote, and what has reached the memory the panel reads.
uint16_t cpu[2][kPixels], memory[2][kPixels];
size_t g_copied = 0;
int esp_cache_msync(void* at, size_t bytes, int) {
  for (int i = 0; i < 2; ++i) {
    const ptrdiff_t first = static_cast<uint16_t*>(at) - cpu[i];
    if (first < 0 || first >= static_cast<ptrdiff_t>(kPixels)) continue;
    std::memcpy(memory[i] + first, cpu[i] + first, bytes);
    g_copied += bytes / 2;
  }
  return ESP_OK;
}
void* g_panel = cpu;
uint16_t* g_framebuffers[2] = {cpu[0], cpu[1]};
uint16_t* g_framebuffer = cpu[1];
uint8_t g_displayedBuffer = 0, g_rotation = 0;
bool g_sliding = false, g_frameOpen = false, g_display_ready = true, g_switching = false, g_pictures_counted = true;
volatile uint32_t g_pictures_taken = 0;
uint32_t g_taken_at_switch = 0;
FramePair g_pair(kScreenWidth, kScreenHeight);
// The panel: 30 ms a picture, and it changes over where one ends.
uint32_t g_now = 0, g_picture_ms = 0;
int g_reads = 0, g_next = 0;
bool g_stopped = false;
uint32_t millis() { return g_now; }
int64_t esp_timer_get_time() { return static_cast<int64_t>(g_now) * 1000; }
void delay(uint32_t ms) {
  for (; ms; --ms) {
    ++g_now;
    if (g_stopped || ++g_picture_ms < 30) continue;
    g_picture_ms = 0;
    g_reads = g_next;
    g_pictures_taken = g_pictures_taken + 1;
  }
}
int esp_lcd_panel_draw_bitmap(void*, int, int, int, int, void* framebuffer) {
  g_next = framebuffer == cpu[1];
  return ESP_OK;
}
${functions}
int fail(const char* what, int turned) { std::printf("%s (rotation %d)\n", what, turned); return 1; }
int main() {
  for (int turned : {0, 2}) {
    std::memset(cpu, 0, sizeof(cpu)); std::memset(memory, 0, sizeof(memory));
    g_pair.unknown(); g_frameOpen = false; g_switching = false;
    displaySetRotation(static_cast<uint8_t>(turned));
    std::vector<uint16_t> screen(kPixels, 0);
    uint16_t value = 1;
    for (int picture = 0; picture < 400; ++picture) {
      const int areas = 1 + std::rand() % 3;
      size_t changed = 0;
      g_copied = 0;
      const uint32_t before = g_now;
      for (int a = 0; a < areas; ++a) {
        int w = 1 + std::rand() % 40, h = 1 + std::rand() % 12;
        int x = std::rand() % (kScreenWidth - w + 1), y = std::rand() % (kScreenHeight - h + 1);
        if (picture == 0 && a == 0) { x = y = 0; w = kScreenWidth; h = kScreenHeight; }
        std::vector<uint16_t> band(static_cast<size_t>(w) * h);
        for (auto& pixel : band) pixel = value++;
        for (int row = 0; row < h; ++row) std::memcpy(&screen[static_cast<size_t>(y + row) * kScreenWidth + x], &band[static_cast<size_t>(row) * w], static_cast<size_t>(w) * 2);
        displayPushPixels(x, y, w, h, band.data());
        if (g_framebuffer == cpu[g_reads]) return fail("drawn into the framebuffer the panel reads", turned);
        changed += band.size();
      }
      if (picture > 1 && g_now - before > 30) return fail("waited longer than a picture", turned);
      // The last picture's changes, up to three areas in one box, and its own.
      if (picture > 1 && picture % 50 == 0 && g_copied >= kPixels + changed) return fail("copied the whole screen", turned);
      displayWaitDisplay();
      // The next picture often comes before the panel has taken this one.
      if (std::rand() % 2) { delay(std::rand() % 10); continue; }
      delay(1 + std::rand() % 45);
      for (int i = 0; i < 100 && g_reads != g_displayedBuffer; ++i) delay(1);
      for (int y = 0; y < kScreenHeight; ++y) for (int x = 0; x < kScreenWidth; ++x) {
        const size_t at = turned ? kPixels - 1 - (static_cast<size_t>(y) * kScreenWidth + x) : static_cast<size_t>(y) * kScreenWidth + x;
        if (memory[g_reads][at] != screen[static_cast<size_t>(y) * kScreenWidth + x]) return fail("a wrong pixel on the panel", turned);
      }
    }
    // One small area in each of two pictures: no more than both are copied.
    uint16_t dot[4] = {1, 2, 3, 4};
    displayPushPixels(70, 40, 2, 2, dot); displayWaitDisplay(); delay(40);
    g_copied = 0;
    displayPushPixels(2, 2, 2, 2, dot);
    if (g_copied != 8) return fail("a small change copies more than two of its size", turned);
    displayWaitDisplay(); delay(40);
    // A picture without a change leaves the panel where it is.
    const uint8_t shown = g_displayedBuffer;
    displayWaitDisplay();
    if (g_displayedBuffer != shown) return fail("changed over without a picture", turned);
    // Outside the screen nothing is written.
    displayPushPixels(79, 0, 2, 2, dot);
    if (g_frameOpen) return fail("an area beyond the screen", turned);
    displayFillScreen(7); displayWaitDisplay(); delay(60);
    for (size_t i = 0; i < kPixels; ++i) if (memory[g_reads][i] != 7) return fail("the filled screen is not shown", turned);
  }
  // A frame that keeps step with the panel (panel_clock.h) counts until the
  // panel is told: LVGL starts the next one that much before a picture ends.
  frame_pace::g_active = true;
  for (int i = 0; i < 60; ++i) {
    delay(40);
    frame_pace::g_lead.started(static_cast<uint32_t>(esp_timer_get_time()));
    uint16_t one[1] = {3};
    displayPushPixels(5, 5, 1, 1, one);
    delay(7);
    displayWaitDisplay();
  }
  frame_pace::g_active = false;
  if (frame_pace::g_lead.us() != 7000) return fail("the time until the switch", static_cast<int>(frame_pace::g_lead.us()));
  delay(60);
  // A panel that no longer reports its pictures holds nothing up for long.
  uint16_t dot[1] = {9};
  displayPushPixels(0, 0, 1, 1, dot); displayWaitDisplay(); g_stopped = true;
  uint32_t before = g_now;
  displayPushPixels(0, 0, 1, 1, dot); displayWaitDisplay();
  if (g_now - before > kSwitchTimeoutMs + 5) return fail("held up", 0);
  before = g_now;
  displayPushPixels(0, 0, 1, 1, dot);
  if (g_now != before) return fail("held up again", 0);
  std::puts("ok");
  return 0;
}
`,
});
if (out !== null) assert.equal(out.trim(), 'ok');

// Its interrupt tells when a picture ends, and how long one takes is known.
assert.match(driver, /g_pictures_taken = g_pictures_taken \+ 1;\s*rgb_readout::noteFrameEnd\(static_cast<uint32_t>\(esp_timer_get_time\(\)\)\);/);
assert.match(driver, /rgb_readout::setPanel\(rgb_readout::bounce_lines\(kLines, kScreenHeight, 20\), kPeriodUs\);/);

console.log('Panda Touch: whole pictures in both positions, only what changed is copied.');
