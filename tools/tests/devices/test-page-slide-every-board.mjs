// The page that follows the finger belongs to every board, not to the two it
// was made on (user 2026-12-24: "Es muss fuer alle Geraete funktionieren").
// The UI knows one connection (display_slide.h), and whatever drives a panel
// tells it how: the shared P4 layer for all of its boards, the S3 RGB panels
// through one class, those whose picture the CPU sends through another engine,
// the Waveshare 4B and the Tab5 out of their own drivers.
// A new device must be connected, or it is named here.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {repoRoot} from '../../lib/admin-source.mjs';

const read = (file) => fs.readFileSync(path.join(repoRoot, file), 'utf8').replace(/\r\n/g, '\n');
const walk = (dir) => fs.readdirSync(dir, {withFileTypes: true}).flatMap((entry) =>
  entry.isDirectory() ? walk(path.join(dir, entry.name)) : [path.join(dir, entry.name)]);

// Turns its pages at once, and why.
const without = {};
const devices = path.join(repoRoot, 'src/devices');
const boards = fs.readdirSync(devices, {withFileTypes: true})
  .filter((entry) => entry.isDirectory() && entry.name !== 'common' && !entry.name.startsWith('layout_test'))
  .map((entry) => ({name: entry.name, code: walk(path.join(devices, entry.name)).filter((file) => /\.(cpp|h)$/.test(file))
    .map((file) => fs.readFileSync(file, 'utf8').replace(/\r\n/g, '\n')).join('\n')}))
  .filter((board) => board.code);
const ways = {shared: [], s3: [], bounce: [], single: [], own: [], none: []};
for (const {name, code} of boards) {
  const way = code.includes('p4_dsi_ui_ppa::registerBandCopy(') ? 'shared'
    : code.includes('final : public RgbSlidingDisplay {') ? 's3'
      : code.includes('rgb_bounce_slide::init(slide)') ? 'bounce'
      : code.includes('rgb_page_slide::init(config, 0)') ? 'single'
        : code.includes('display_slide::use(p4_dsi_slide_engine::engine(') ? 'own' : 'none';
  ways[way].push(name);
  if (way === 'none') assert.match(code, without[name] ?? /^$/, `${name}: pages follow the finger on every board`);
  // Nothing of it lives in a board's own interface any more.
  assert.doesNotMatch(code, /displaySlide|displayCard/, `${name}: the connection is display_slide.h`);
  if (way !== 's3') continue;
  assert.match(code, /streamIs\(\{kRgbHorizontalTotal, kRgbVerticalTotal, kRgbPclkHz\}\);/, name);
  assert.match(code, /return self->frameEnded\(\);/, name);
  assert.match(code, /void service\(\) \{\s*serviceStream\(\);/, name);
  assert.match(code, /if \(atomic_pending_\) return true;\s*endSlide\(true\);/, `${name}: a slide ends before a frame is drawn out of sight`);
  assert.match(code, /canonicalizeForStorage\(\) override \{\s*if \(!panel_handle_\) return false;\s*stopStream\(\);/, `${name}: and before a flash write`);
  assert.match(code, /if \(restart_vsync_seen_\) \{[^}]*streamRestarted\(\);/, name);
  assert.match(code, /BOUNCE_ROWS 0/, `${name}: the DMA reads the framebuffers itself`);
}
assert.equal(ways.shared.length, 14, ways.shared.join(' '));
assert.equal(ways.s3.length, 6, ways.s3.join(' '));
assert.deepEqual(ways.bounce, ['btt_panda_touch', 'waveshare_s3_touch_lcd_5b', 'waveshare_s3_touch_lcd_7', 'waveshare_s3_touch_lcd_7b']);  // test-rgb-bounce-slide.mjs
assert.deepEqual(ways.single, ['guition_jc1060f570c']);  // ESP32-S31, one framebuffer: test-s31-picture.mjs
assert.deepEqual(ways.own, ['avatto_ha_xs01', 'm5stacks_tab5', 'waveshare_4b']);
assert.deepEqual(ways.none.sort(), Object.keys(without).sort());

// The UI asks the connection and nothing else.
for (const file of ['src/ui/navigation/page_slide.cpp', 'src/ui/ui_manager.cpp']) {
  assert.doesNotMatch(read(file), /DeviceImpl::display|active_device\.h|p4_dsi_|rgb_page_slide/, `${file} knows no board`);
}
assert.match(read('src/ui/ui_manager.cpp'), /if \(!display_slide::available\(\) \|\| /);
assert.match(read('src/devices/common/p4_dsi_ui_ppa.cpp'), /p4_dsi_slide_engine::start\(\*copy\.presenter, \[\] \{\s*const Placement p = placement\(\);/,
  'the pages lie as the bands are drawn');
// A panel the driver gives one framebuffer: the page is copied under itself
// before the driver reads on.
const tab5 = read('src/devices/m5stacks_tab5/device_m5stacks_tab5.cpp');
const tab5End = tab5.slice(tab5.indexOf('void end_slide(bool forward) {'), tab5.indexOf('void init_slides() {'));
assert.ok(tab5End.indexOf('copy_hidden_frame();') > 0 && tab5End.indexOf('copy_hidden_frame();') < tab5End.indexOf('p4_dsi_slide_engine::end();'));
const b4 = read('src/devices/waveshare_4b/dsi_display.cpp');
const b4End = b4.slice(b4.indexOf('void DsiDisplay::endSlide(bool forward) {'));
assert.ok(b4End.indexOf('sliding_ = false;') < b4End.indexOf('if (forward) showHiddenFrame();') &&
  b4End.indexOf('showHiddenFrame();') < b4End.lastIndexOf('p4_dsi_slide_engine::end();'));
// Every build of every such board, the releases and GitHub's test builds too:
// the setting decides (user 2026-12-24: "Keine extra Wurst"). It is off from
// the start.
const selected = read('src/devices/page_slide_select.h').replace(/\/\/[^\n]*/g, '');
assert.deepEqual([...selected.matchAll(/defined\((\w+)\)/g)].map((match) => match[1]),
  ['CONFIG_IDF_TARGET_ESP32P4', 'CONFIG_IDF_TARGET_ESP32S31', 'DEVICE_ESP32_S3_RGB_480', 'HOMETILES_LAB_PAGE_SLIDE']);
for (const {name, code} of boards) assert.doesNotMatch(code, /DEVICE_PAGE_SLIDE/, `${name} knows no switch of its own`);
for (const file of ['p4_dsi_slide_engine.cpp', 'rgb_sliding_display.h']) {
  assert.match(read(`src/devices/common/${file}`), /display_slide::offer\(\[\]/, `${file} offers it, nothing more`);
}
assert.match(read('src/core/config/config_manager.h'), /bool page_slide = true;/);
const slideUi = read('src/ui/navigation/page_slide.cpp');
// Whatever the switch says: the lists scroll on the same engine.
assert.match(slideUi, /void prepare\(\) \{ display_slide::want\(\); \}/);
assert.match(slideUi, /void service\(\) \{[\s\S]*?\n  prepare\(\);\n  display_slide::service\(\);/, 'a driver that had no time at the start is asked again');
assert.doesNotMatch(slideUi, /getConfig\(\)\.page_slide/);
assert.match(read('src/core/display/display_manager.cpp'), /void DisplayManager::applyShownScreen\(\) \{\n  if \(!disp\) return;\n  page_slide::prepare\(\);/,
  'at the start before the light goes on');
const offered = compileAndRun({
  label: 'offered page slide',
  harness: String.raw`
#include <cstdio>
#include "src/devices/common/display_slide.h"
int g_starts = 0, g_lights = 0;
bool g_busy = true, g_can = true;
bool start() {
  if (g_busy) return false;
  ++g_starts;
  display_slide::trials(true);
  display_slide::trials(false);
  if (g_can) display_slide::use({[](PageWay) { return true; }, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr});
  return true;
}
int main() {
  using namespace display_slide;
  if (offered() || available()) return 1;
  want();  // no driver has it
  offer(start);
  if (!offered() || available()) return 2;
  if (g_starts || available() || ready(PageWay::FromLeft)) return 3;  // not asked yet: the panel is left alone
  want();
  if (g_starts || !offered()) return 4;  // not at this moment
  g_busy = false;
  hide_trials([](bool on) { g_lights += on ? 1 : 100; });
  for (int i = 0; i < 5; ++i) want();
  if (g_starts != 1 || g_lights != 101 || !available() || !offered() || !ready(PageWay::FromLeft)) return 5;
  // A panel that cannot: tried once, then the setting goes.
  use({});
  g_can = false;
  offer(start);
  for (int i = 0; i < 5; ++i) want();
  if (g_starts != 2 || available() || offered()) return 6;
  std::puts("ok");
}
`,
});
if (offered !== null) assert.equal(offered.trim(), 'ok');

// What shows of a page before it is drawn, on a panel that lies as the screen
// does and on one that stands upright inside, both also turned by 180 degrees:
// the old page moves away with its rim, the background comes after it, the head
// stays. Nothing of the hidden framebuffer's old content may be seen.
const out = compileAndRun({
  label: 'page slide begin',
  files: {
    'sdkconfig.h': '#pragma once\n#define CONFIG_IDF_TARGET_ESP32P4 1\n',
    'esp_attr.h': '#pragma once\n#define DRAM_ATTR\n#define IRAM_ATTR\n',
    'esp_cache.h': `#pragma once
#include <cstddef>
#include <cstdint>
#define ESP_OK 0
#define ESP_CACHE_MSYNC_FLAG_DIR_C2M 1
#define ESP_CACHE_MSYNC_FLAG_UNALIGNED 2
int esp_cache_msync(void* at, size_t bytes, int flags);
`,
    'esp_lcd_mipi_dsi.h': '#pragma once\nstruct esp_lcd_dpi_panel_event_data_t {};\n',
    'esp_lcd_panel_ops.h': '#pragma once\nusing esp_lcd_panel_handle_t = void*;\n',
    'freertos/FreeRTOS.h': '#pragma once\nusing BaseType_t = int;\n#define pdFALSE 0\n#define pdTRUE 1\n',
    'freertos/semphr.h': '#pragma once\nusing SemaphoreHandle_t = void*;\ninline void xSemaphoreGiveFromISR(SemaphoreHandle_t, int*) {}\n',
    'src/devices/common/p4_dsi_readout.h': '#pragma once\nnamespace p4_dsi_readout { inline void noteRefresh() {} }\n',
    'src/devices/device_select.h': '#pragma once\n',
    'src/devices/common/p4_dsi_camera_presenter.h': `#pragma once
#include "src/devices/common/p4_dsi_slide_engine.h"
namespace p4_dsi_camera_presenter { class Presenter { public:
  bool uiAlone() const { return true; } bool initSlides() { return false; } bool slideReady(PageWay, p4_dsi_slide_engine::Turn) const { return false; }
  bool beginSlide(PageWay, p4_dsi_slide_engine::Turn, int32_t, int32_t, uint16_t, uint16_t) { return false; } void endSlide(bool) {} bool sliding() const { return false; } }; }
`,
  },
  sources: ['src/devices/common/p4_dsi_slide_engine.cpp'],
  harness: String.raw`
#include <cstdio>
#include <cstring>
#include <vector>
#include "src/devices/common/p4_dsi_page_slide.h"
#include "src/devices/common/p4_dsi_slide_engine.h"
#include "src/devices/common/p4_dsi_slide_rows.h"
#include "src/devices/common/p4_list_ring.h"
constexpr uint16_t kOldMark = 0xDEAD, kGround = 0x1111, kEdge = 0x2222;
p4_dsi_page_slide::Start g_start;
std::vector<uint16_t> shown, incoming, shown_synced, incoming_synced;
int esp_cache_msync(void* at, size_t bytes, int) {
  // Only what was written back is what the DMA reads.
  auto* p = static_cast<uint16_t*>(at);
  for (auto pair : {std::pair{&shown, &shown_synced}, std::pair{&incoming, &incoming_synced}}) {
    if (p < pair.first->data() || p + bytes / 2 > pair.first->data() + pair.first->size()) continue;
    std::memcpy(pair.second->data() + (p - pair.first->data()), p, bytes);
    return 0;
  }
  return 1;
}
namespace p4_dsi_page_slide {
bool init(const Config&) { return true; }
bool ready(PageWay, bool) { return true; }
bool begin(const Start& start) { g_start = start; return true; }
void open() {} void follow(int32_t, uint32_t, bool) {} void settle(bool, int32_t) {} bool settled() { return true; }
void end() {} void service() {} bool still() { return false; } Report report() { return {}; }
bool lists_ready(bool) { return true; }
}
// A list that scrolls has a test of its own (test-list-ring-lvgl.mjs).
namespace p4_list_ring { bool begin(const Place&, const display_slide::ListWindow&) { return false; } void service() {} }
int main() {
  long pictures = 0;
  constexpr int32_t kWidth = 80, kRows = 128, kStrip = 24;
  for (uint8_t turns = 0; turns < 4; ++turns) for (int32_t head : {0, 16, 18}) for (PageWay way : {PageWay::FromRight, PageWay::FromLeft, PageWay::FromBelow, PageWay::FromAbove, PageWay::OffRight, PageWay::OffLeft}) {
    const p4_dsi_slide_engine::Turn turn = p4_dsi_slide_engine::turn_of(turns);
    const int32_t W = turn.lies ? kWidth : kRows, H = turn.lies ? kRows : kWidth;
    p4_dsi_slide::Panel panel; panel.width = kWidth; panel.rows = kRows; panel.lies = turn.lies; panel.flipped = turn.flipped;
    const auto at = [&](int32_t x, int32_t y) { const auto r = p4_dsi_slide::panel_rect(panel, {x, y, 1, 1}); return static_cast<size_t>(r.y) * kWidth + r.x; };
    // As Arduino_GFX and the Bridge turn the screen clockwise.
    if (at(0, 0) != (turns == 0 ? 0u : turns == 1 ? kWidth - 1u : turns == 2 ? kWidth * kRows - 1u : kWidth * (kRows - 1u))) { std::puts("turn"); return 1; }
    shown.assign(kWidth * kRows, 0); incoming.assign(kWidth * kRows, kOldMark);
    const auto name = [&](int32_t x, int32_t y) { return static_cast<uint16_t>(0x8000 | (y * W + x)); };
    for (int32_t y = 0; y < H; ++y) for (int32_t x = 0; x < W; ++x) shown[at(x, y)] = name(x, y);
    shown_synced = shown; incoming_synced = incoming;
    const p4_dsi_slide_engine::Surface surface{nullptr, {shown.data(), incoming.data()}, kWidth, kRows, nullptr, "test"};
    if (!p4_dsi_slide_engine::begin(surface, turn, way, head, kStrip, kGround, kEdge, incoming.data(), shown.data())) { std::puts("refused"); return 1; }
    panel.head = g_start.head;
    if (g_start.lies != turn.lies || g_start.flipped != turn.flipped || g_start.strip != kStrip || head - g_start.head > 3 || g_start.head > head) { std::puts("start"); return 1; }
    for (int32_t moved = 0; moved <= kStrip; moved += 4) {
      static p4_dsi_slide::RowFrame frame;
      p4_dsi_slide::compose_rows(frame, panel, way, moved, shown_synced.data(), incoming_synced.data(), shown_synced.data(), p4_dsi_slide::Moving());
      std::vector<uint16_t> picture; uint32_t band = 0;
      for (int32_t row = 0; row < kRows; ++row) {
        while (row >= frame.bands[band].end) ++band;
        for (uint32_t i = 0; i < frame.bands[band].count; ++i) {
          const auto& piece = frame.bands[band].pieces[i];
          const auto* from = reinterpret_cast<const uint16_t*>(piece.base + static_cast<uintptr_t>(row) * kWidth * 2);
          picture.insert(picture.end(), from, from + piece.bytes / 2);
        }
      }
      const int32_t h0 = g_start.head;
      for (int32_t y = 0; y < H; ++y) for (int32_t x = 0; x < W; ++x) {
        int32_t sx = x, sy = y;
        if (y >= h0) switch (way) {
          case PageWay::FromRight: case PageWay::OffLeft: sx += moved; break;
          case PageWay::FromLeft: case PageWay::OffRight: sx -= moved; break;
          case PageWay::FromBelow: sy += moved; break;
          case PageWay::FromAbove: sy -= moved; break;
        }
        const bool fresh = sx < 0 || sx >= W || sy >= H || (y >= h0 && sy < h0);
        const bool rim = (way == PageWay::FromBelow && sy >= H - 2) || (way == PageWay::FromAbove && sy >= h0 && sy < h0 + 2) ||
          (y >= h0 && ((way == PageWay::OffRight && sx < 2) || (way == PageWay::OffLeft && sx >= W - 2)));
        const uint16_t want = fresh ? kGround : rim ? kEdge : name(sx, sy);
        if (picture[at(x, y)] != want) { std::printf("turns=%u head=%d way=%d moved=%d at %d,%d: %04x not %04x\n", turns, int(head), int(way), int(moved), int(x), int(y), picture[at(x, y)], want); return 1; }
      }
      ++pictures;
    }
  }
  std::printf("%ld\n", pictures);
}
`,
});
if (out === null) process.exit(0);
assert.equal(Number(out), 4 * 3 * 6 * 7);
console.log(`Page slide on every board: ${ways.shared.length} P4 boards share one layer, ${ways.s3.length} S3 boards one class, ${ways.bounce.length} an engine for the CPU's rows, ${ways.single.length} moves them past its driver, ${ways.own.length} have drivers of their own, ${ways.none.length} turn at once; ${out.trim()} first pictures right`);
