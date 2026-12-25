// What the CPU wrote into a P4 panel's framebuffer leaves its cache in as few
// calls as possible (src/devices/common/p4_dsi_writeback.h). Every call costs
// about 3.7 us (V2 logs 2026-10-24), and on a panel the UI is turned on a
// pressed 404x320 tile needed one for each of 2,828 rows. Compiles the real
// function with every driver's own caller on the host: every byte of the
// rectangle is written back, no call is longer than 64 KB (it runs without
// interrupts) or leaves the framebuffer, and a tile takes 70 calls.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = p => fs.readFileSync(path.join(root, p), 'utf8');
const walk = p => fs.readdirSync(p, {withFileTypes: true}).flatMap(e => e.isDirectory() ? walk(path.join(p, e.name)) : [path.join(p, e.name)]);

// Every driver that turns or copies small areas itself.
let own = '';
let drivers = 0;
for (const file of walk(path.join(root, 'src/devices')).filter(p => p.endsWith('.cpp') && !/layout_test_/.test(p))) {
  const text = fs.readFileSync(file, 'utf8');
  const fn = cppFunctionDefinitions(text).find(f => f.name === 'flush_framebuffer_rect');
  if (!fn) continue;
  const body = fn.source.replace('panel_cfg', 'display_cfg');
  if (own) assert.equal(body, own, path.relative(root, file) + ' writes back in a way of its own');
  own = body;
  ++drivers;
}
assert.equal(drivers, 14, 'drivers with flush_framebuffer_rect');
const tab5 = read('src/devices/m5stacks_tab5/device_m5stacks_tab5.cpp');
assert.match(tab5, /copy_into\(fb, kPanelWidth, kPanelWidth, kPanelHeight, x, y, w, h, data, flipped, true\);\s*p4_dsi_writeback::rect\(fb, kPanelWidth, dst_x, dst_y, w, h, flush_cache_for_dma\);/);
assert.match(tab5, /rotate_into\(fb, kPanelWidth, dst_x, dst_y, w, h, data, flipped, true\);\s*p4_dsi_writeback::rect\(fb, kPanelWidth, dst_x, dst_y, h, w, flush_cache_for_dma\);/);
assert.match(read('src/devices/common/p4_dsi_camera_presenter.cpp'), /p4_dsi_writeback::rect\(framebuffer, config_\.panel_width, x, y, w, h,/);

const compiler = [process.env.CXX, 'clang++', 'g++'].filter(Boolean)
  .find(c => spawnSync(c, ['--version']).status === 0);
if (!compiler) { console.log('SKIP: P4 framebuffer write-back needs a native C++ compiler'); process.exit(0); }

const cpp = String.raw`
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
#include "src/devices/common/p4_dsi_writeback.h"
struct {int width = 800; int height = 1280;} display_cfg;
static std::vector<uint16_t> fb;
static std::vector<bool> kept;  // the pixel is in memory
static int calls = 0;
void flush_cache_for_dma(const void* ptr, size_t size) {
  ++calls;
  const uint16_t* first = static_cast<const uint16_t*>(ptr);
  assert(first >= fb.data() && first + size / 2 <= fb.data() + fb.size() && "inside the framebuffer");
  assert(size > 0 && size <= 64 * 1024 && size % 2 == 0);
  for (size_t i = 0; i < size / 2; ++i) kept[first - fb.data() + i] = true;
}
${own}
static int write_back(int x, int y, int w, int h) {
  calls = 0;
  kept.assign(fb.size(), false);
  flush_framebuffer_rect(fb.data(), x, y, w, h);
  for (int row = 0; row < h; ++row) {
    for (int col = 0; col < w; ++col) assert(kept[static_cast<size_t>(y + row) * display_cfg.width + x + col] && "every pixel");
  }
  return calls;
}
int main() {
  std::mt19937 random(3);
  const int panels[][2] = {{800, 1280}, {720, 1280}, {720, 720}, {480, 800}, {1024, 600}};
  for (const auto& panel : panels) {
    display_cfg.width = panel[0];
    display_cfg.height = panel[1];
    fb.assign(static_cast<size_t>(panel[0]) * panel[1], 0);
    for (int i = 0; i < 300; ++i) {
      const int x = random() % panel[0], y = random() % panel[1];
      const int w = 1 + random() % (panel[0] - x), h = 1 + random() % (panel[1] - y);
      const int used = write_back(x, y, w, h);
      // No more than the span's 64 KB steps.
      const int rows = (65536 - w * 2) / (panel[0] * 2) + 1;
      assert(used == (h + rows - 1) / rows);
    }
    write_back(0, 0, panel[0], panel[1]);
  }
  display_cfg.width = 800;
  display_cfg.height = 1280;
  fb.assign(800 * 1280, 0);
  assert(write_back(300, 500, 13, 14) == 1 && "a Power flow dot");
  assert(write_back(10, 10, 50, 1) == 1);
  // A pressed 404x320 tile: seven bands of up to 50 rows, 404 panel rows each.
  int tile = 0;
  for (int band = 0; band < 7; ++band) tile += write_back(100 + band * 50, 18, band < 6 ? 50 : 20, 404);
  std::printf("tile %d\n", tile);
  assert(tile == 70 && "not 2828");
  calls = 0;
  flush_framebuffer_rect(fb.data(), 0, 0, 0, 10);
  flush_framebuffer_rect(fb.data(), 0, 0, 10, 0);
  flush_framebuffer_rect(nullptr, 0, 0, 10, 10);
  assert(calls == 0);
  std::puts("ok");
}
`;
const out = path.join(root, 'build/tests/p4-framebuffer-writeback');
fs.mkdirSync(out, {recursive: true});
const source = path.join(out, 'test.cpp');
const binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
fs.writeFileSync(source, cpp);
let r = spawnSync(compiler, ['-std=c++17', '-O1', '-I', root, source, '-o', binary], {encoding: 'utf8'});
assert.equal(r.status, 0, r.stdout + r.stderr);
r = spawnSync(binary, [], {encoding: 'utf8'});
assert.equal(r.status, 0, r.stdout + r.stderr);
assert.match(r.stdout, /^ok$/m);
console.log(`P4 framebuffer write-back: ${drivers} drivers, the Tab5 and the shared presenter in steps of up to 64 KB, every pixel covered: PASS`);
