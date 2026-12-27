// Lists that scroll without a tear (user 2026-12-16 and 2026-12-27, videos of
// Settings > Display on the V2). While a list is scrolled the panel shows it out
// of a memory of its own, and LVGL draws only the rows that come in
// (src/ui/shared/list_glide.h). Checked with real LVGL: after every frame of
// drags, flicks and rubber bands, with values that change meanwhile, the screen
// put together from the two is what LVGL draws when it draws everything.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {framesOf, runListGlide} from '../../lib/list-glide-host.mjs';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');

// Its frame comes before those that look at the areas, and its pixels go out
// before the panel's own way takes them.
const manager = read('src/core/display/display_manager.cpp');
assert.ok(manager.indexOf('list_glide::init(disp, indev);') > 0 &&
  manager.indexOf('list_glide::init(disp, indev);') < manager.indexOf('area_join::attach(disp);'), 'list_glide before area_join');
const flush = manager.slice(manager.indexOf('DisplayManager::flush_cb('));
assert.ok(flush.indexOf('display_flush_gate::settle();') < flush.indexOf('list_glide::flush(') &&
  flush.indexOf('list_glide::flush(') < flush.indexOf('if (g_reverse_flush'), 'a copy under way ends first, then the list takes its own');
// The marked area goes through LVGL's shortcut (lvgl_fast_paths.cpp) as well.
assert.match(read('src/core/display/lvgl_fast_paths.cpp'), /if \(code == LV_EVENT_INVALIDATE_AREA\) \{\s*area_hook::marking\(param\);\s*return LV_RESULT_OK;/);
// The switch of the pages that go with the finger has nothing to do with it
// (user 2026-12-27).
for (const file of ['src/ui/shared/list_glide.h', 'src/ui/shared/list_glide.cpp', 'src/ui/navigation/page_slide.cpp']) {
  assert.doesNotMatch(read(file), /configManager\.getConfig\(\)\.page_slide|void allow\(/, file);
}

const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: LVGL 9.6.0 or a compiler is missing');
  process.exit(0);
}

const all = runListGlide(root, host, {name: 'plain', engine: String.raw`
// The panel's side of a list, as the drivers have it.
std::vector<uint16_t> g_memory;
display_slide::ListRing g_ring;
int32_t g_row_shown = 0;

bool ring_write(int32_t x, int32_t row, int32_t w, int32_t h, const uint16_t* pixels) {
  const auto& window = g_ring.window;
  if (x < 0 || x + w > window.w || h > g_ring.rows) { ++g_outside; return false; }
  g_written += uint64_t(w) * h;
  list_ring::stretches(row, h, g_ring.rows, [&](int32_t at, int32_t first, int32_t rows) {
    for (int32_t r = 0; r < rows; ++r) {
      // Not over a row that is on show, unless it is one of the window's now.
      std::memcpy(&g_memory[size_t(at + r) * window.w + x], pixels + size_t(first + r) * w, size_t(w) * 2);
    }
  });
  if (g_shown && w > window.w / 2) {
    // Rows that come in may not lie on those the panel reads.
    const int32_t from = row, to = row + h;
    if ((from >= g_row_shown + window.h && to > g_row_shown + g_ring.rows) || (to <= g_row_shown && from < g_row_shown + window.h - g_ring.rows)) ++g_over;
  }
  return true;
}
bool engine_begin(PageWay, int32_t, int32_t, uint16_t, uint16_t) {
  const display_slide::ListWindow* window = display_slide::list_window();
  if (!window || g_on || g_refuse) return false;
  g_ring = display_slide::ListRing();
  g_ring.window = *window;
  if (window->alone) { g_ring.window.x = 0; g_ring.window.w = W; }
  g_ring.rows = g_ring_rows ? g_ring_rows : list_ring::rows_for(window->h);
  g_ring.write = ring_write;
  g_ring.show = [](int32_t top) { g_top = g_row_shown = top; g_shown = true; };
  g_ring.taken = [] { return true; };
  g_memory.assign(size_t(g_ring.rows) * g_ring.window.w, 0xF81F);
  display_slide::hold(g_ring);
  g_taken = g_ring.window;
  g_on = true;
  g_shown = false;
  ++g_begun;
  return true;
}
std::vector<uint16_t> on_glass() {
  std::vector<uint16_t> glass = g_screen;
  if (!g_on || !g_shown) return glass;
  const auto& window = g_ring.window;
  for (int32_t y = 0; y < window.h; ++y) {
    std::memcpy(&glass[size_t(window.y + y) * W + window.x], &g_memory[size_t(list_ring::place(g_top + y, g_ring.rows)) * window.w], size_t(window.w) * 2);
  }
  return glass;
}

`});
// The same drag: a fraction of the pixels.
const perFrame = part => (part.list + part.screen) / part.frames;
assert.ok(perFrame(all.moved) < perFrame(all.asBefore) / 3, `${perFrame(all.moved)} of ${perFrame(all.asBefore)} pixels a frame`);
assert.equal(all.wide_window, 480, 'alone on the screen: whole rows');
console.log(`PASS: ${framesOf(all)} frames pixel by pixel; a drag draws ${Math.round(perFrame(all.moved))} instead of ${Math.round(perFrame(all.asBefore))} pixels a frame`);
