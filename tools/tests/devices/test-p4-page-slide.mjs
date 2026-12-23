// A page that follows the finger (p4_dsi_page_slide.h) exchanges one callback
// of ESP-IDF's DPI driver while it runs. The orders below decide whether the
// panel shows a wrong picture for 15 ms, or none.
import assert from 'node:assert/strict';
import fs from 'node:fs';

const read = (file) => fs.readFileSync(new URL(`../../../${file}`, import.meta.url), 'utf8').replace(/\r\n/g, '\n');
const body = (source, signature) => {
  const start = source.indexOf(signature);
  assert.ok(start >= 0, `${signature} exists`);
  return source.slice(start, source.indexOf('\n}\n', start));
};
const before = (text, first, second, why) => {
  assert.ok(text.includes(first) && text.includes(second), `${first} / ${second}`);
  assert.ok(text.indexOf(first) < text.indexOf(second), why);
};

const slide = read('src/devices/common/p4_dsi_page_slide.cpp');
// Nothing is touched before every private field was compared.
const init = body(slide, 'bool init(const Config& config) {');
for (const check of ['kPanelBufferCount', 'kPanelShownIndex', 'kPanelBuffers', 'kPanelChannel', 'kChannelUser',
  'kChannelBlockDone', 'kChannelInvalid', 'kChannelAllDone', 'kPanelLists', 'driver_item->sar_lo.sar0', 'driver_item->block_ts_lo.block_ts']) {
  before(init, check, 'dw_gdma_new_link_list(', `${check} is checked first`);
}
assert.doesNotMatch(init, /field<volatile/, 'init only reads the driver');
const begin = body(slide, 'bool begin(const uint16_t* shown');
before(begin, 'g_active = true;', 'field<volatile AllDone>(g_channel, kChannelAllDone) = picture_done;', 'the interrupt finds everything set');
before(begin, 'g_used = 1;', 'field<volatile AllDone>(g_channel, kChannelAllDone) = picture_done;', 'also with the cache off');

// The interrupt: PSRAM only with the cache on, the marks for every picture,
// and the board's own refresh callback still runs.
const done = body(slide, 'bool IRAM_ATTR picture_done(');
before(done, 'if (spi_flash_cache_enabled()) {', 'compose(', 'no PSRAM without the cache');
before(done, 'dw_gdma_lli_set_block_markers(', 'dw_gdma_channel_enable_ctrl(channel, true);', 'marks before the start');
assert.match(done, /marks\.is_last = i \+ 1 == g_used;/);
assert.match(done, /return g_refresh_done \? g_refresh_done\(/);
assert.doesNotMatch(done, /Serial|heap_caps|esp_cache_msync/);
// A panel that stops asking gets its driver back.
assert.match(body(slide, 'bool settled() {'), /> 200000U\) \{[\s\S]*= g_driver_done;[\s\S]*dw_gdma_channel_abort\(g_channel\);[\s\S]*dw_gdma_channel_enable_ctrl\(g_channel, true\);/);

const presenter = read('src/devices/common/p4_dsi_camera_presenter.cpp');
const end = body(presenter, 'void Presenter::endSlide(bool forward) {');
before(end, 'if (forward) showHiddenUi();', 'p4_dsi_page_slide::end();', 'the driver knows the new framebuffer before it reads by itself');
before(end, 'sliding_ = false;', 'showHiddenUi();', 'showHiddenUi() refuses while a slide runs');
assert.match(body(presenter, 'bool Presenter::showHiddenUi() {'), /if \(sliding_\) return false;/, 'a frame drawn during a slide swaps nothing');
assert.match(body(presenter, 'bool Presenter::beginSlide('), /if \(!cleared \|\| !p4_dsi_page_slide::begin\([^{]*\{\s*active_index_ \^= 1U;\s*hidden_ui_ = false;\s*return false;/);

// The loop: a slide that arrived ends before the next switch, the new page is
// drawn whole, and a touch never reaches a page nobody sees.
const tiles = read('src/ui/tabs/tiles/tab_tiles_unified.cpp');
const pending = body(tiles, 'void tiles_process_pending_folder_switch() {');
before(pending, 'page_slide::service();', 'if (!g_folder_switch_pending) {', 'a page that goes back is switched in the same pass');
assert.match(pending, /page_slide::before_draw\(\);\s*if \(!page_wipe::draw\(display\)\) lv_refr_now\(display\);\s*page_slide::drawn\(\);/);
const display = read('src/core/display/display_manager.cpp');
assert.match(display, /page_slide::touch\(true, mapped_x\);\s*data->state = page_slide::holds_touch\(\) \? LV_INDEV_STATE_RELEASED : LV_INDEV_STATE_PRESSED;/);
assert.match(display, /\} else \{\s*page_slide::touch\(false, 0\);/);
const manager = read('src/ui/ui_manager.cpp');
const start = body(manager, 'bool UIManager::slidePage(');
before(start, 'page_slide::begin(', 'turnPage(step);', 'the old page is kept before LVGL gets the new one');
before(start, 'tiles_folder_ready(target)', 'page_slide::begin(', 'only a prepared page slides');

// Every other board keeps its page turn.
const select = read('src/devices/page_slide_select.h');
assert.match(select, /#if defined\(DEVICE_GUITION_JC8012P4A1_V2\) \|\| defined\(HOMETILES_LAB_PAGE_SLIDE\)\s*#define DEVICE_PAGE_SLIDE/);
assert.doesNotMatch(read('src/devices/device_select.h'), /DEVICE_PAGE_SLIDE/, 'LVGL is not rebuilt for it');
console.log('p4 page slide: ok');
