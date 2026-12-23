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
const begin = body(slide, 'bool start(const Start& start, int kind, int32_t strip) {');
before(begin, 'g_active = true;', 'hook(true);', 'the interrupt finds everything set');
before(begin, 'g_used = 1;', 'hook(true);', 'also with the cache off');
before(begin, 'hook_ring(true);', '  hook(true);', 'the ring is filled from its first picture on');
before(begin, 'if (!wait_for_driver()) return false;', 'g_from = ', 'the slide before is out of the DMA first');
before(begin, '!= g_driver_done) return false;', 'hook(true);', 'nobody else has the callback');
assert.match(body(slide, 'void hook(bool on) {'), /field<volatile AllDone>\(g_channel, kChannelAllDone\) = on \? picture_done : g_driver_done;/);

// Row by row the DMA marks each piece it has sent. PSRAM refuses that write
// (V2 b14, "MSPI PSRAM error"): its list lies in internal memory.
const ring = body(slide, 'bool make_ring(const Item& driver_item) {');
assert.match(ring, /heap_caps_aligned_calloc\(64, kRing, sizeof\(Item\),\s*MALLOC_CAP_INTERNAL \| MALLOC_CAP_DMA/);
assert.doesNotMatch(slide, /sizeof\(Item\)[^;]*MALLOC_CAP_SPIRAM/);
assert.match(slide, /item\.block_ts_lo\.val = bytes \/ 8 - 1;\s*__sync_synchronize\(\);\s*item\.ctrl_hi\.val = /, 'the mark goes in last');
// After end() the ring is filled until its picture is out.
assert.match(body(slide, 'void end() {'), /if \(g_row_by_row\) \{\s*g_ending = true;\s*\} else \{\s*hook\(false\);/);
// Measured in the dark before anybody sees one.
assert.match(body(slide, 'Trial try_ring('), /trial\.ok = ran && \(!cards \|\| trial\.copy_us\) && !trial\.dry && !trial\.rescued && trial\.waits <= 2 && trial\.longest_us <= period_us \+ period_us \/ 20;/);
// The channel's messages are switched on while it rests: done while it ran,
// none came (V2 b16). A timer is the other way to look after the ring.
before(body(slide, 'bool IRAM_ATTR picture_done('), 'int_sig_ena0.val | kRingEvents;', 'dw_gdma_channel_enable_ctrl(channel, true);', 'switched on before the picture starts');
assert.doesNotMatch(ring, /enable_intr/);
assert.match(body(slide, 'bool IRAM_ATTR timer_tick('), /if \(!g_ring_on\) \{\s*g_timer_on = false;\s*gptimer_stop\(timer\);/);
// The ring alone is one picture long too.
assert.match(slide, /g_feed\.rows = g_plain \? static_cast<int32_t>\(g_frame_bytes \/ p4_dsi_slide::kBurstBytes\) : g_panel\.rows;/);
// The panel never stays blue: the test helps a waiting DMA on, and a panel
// without pictures restarts once, with the rows switched off.
assert.match(body(slide, 'Trial try_ring('), /if \(help_on\(\)\) \+\+trial\.rescued;/);
assert.match(body(slide, 'void start_over(What broken) {'), /if \(broken < What::Card\) g_tested\.sideways = g_tested\.upright = -1;[\s\S]*putBytes\([\s\S]*esp_restart\(\);/);
// Up and down by one pixel: every piece starts on a 64 bit word (read 16 bit
// at a time the panel ran dry, V2 b19), three copies hold the page one to
// three pixels further on. They go when no picture needs them any more.
assert.doesNotMatch(slide, /TRANS_WIDTH_16/);
assert.match(slide, /constexpr uint32_t kShifts\[p4_frame_copier::kMostJobs\] = \{2, 1, 3\};/);
assert.match(body(slide, 'void make_copies() {'), /jobs\[count\]\.from = g_from \+ kShifts\[i\] \* p4_dsi_slide::kPixelBytes;/);
before(body(slide, 'void drop_copies() {'), 'p4_frame_copier::cancel();', 'heap_caps_free(copy);', 'nothing writes into freed memory');
before(begin, 'if (!wait_for_driver()) return false;', 'drop_copies();', 'nor is it shown');
assert.match(body(slide, 'void service() {'), /else if \(!g_ending && !g_ring_on\) \{\s*drop_copies\(\);/);
// A card: its first smaller picture is made before the panel asks for it, the
// others while it shows them; one that is not ready is waited for, one that
// cannot be made ends the movement at once.
before(begin, 'g_run.begin(', '  hook(true);', 'the order is there first');
const card = body(slide, 'bool begin_card(const Start& wanted) {');
before(card, 'if (make_size(wanted, nth(i))) continue;\n    drop_sizes();\n    return false;', 'if (!start(wanted, g_card_kind, 0)) return false;', 'nothing moves without the first');
assert.match(card, /const uint32_t first = g_beside \? 1 : count;/);
assert.match(card, /portENTER_CRITICAL\(&g_lock\);\s*g_run\.jump\(\);/);
const size = body(slide, 'bool make_size(const Start& start, uint32_t index) {');
before(size, 'p4_card_zoom::wait()', 'g_sizes_ready = g_sizes_ready | 1U << index;', 'shown when it is complete');
before(size, 'read_anew(reinterpret_cast<const void*>(under + offset), rim);', 'round_corners(', 'the CPU sees what the DMA wrote');
assert.match(size, /== p4_card_zoom::State::Hung\) start_over\(What::Card\);/);
before(body(slide, 'void service() {'), 'drop_copies();', 'drop_sizes();', 'kept until the ring is empty');
// The picture engine shares the 2D-DMA with the JPEG decoder; one that hangs
// keeps its lock and its memory until the restart.
const zoom = read('src/devices/common/p4_card_zoom.cpp');
before(zoom, 'if (!dma2d_arbiter::lock(kLockMs)) return false;', 'ppa_do_scale_rotate_mirror(', 'never beside a decoder');
assert.match(zoom, /if \(err != ESP_OK\) \{\s*dma2d_arbiter::unlock\(\);/);
assert.equal(zoom.split('dma2d_arbiter::unlock();').length, 3, 'given back once done or refused, not when it hangs');
assert.match(slide, /bool cards_ready\(\) \{ return g_ready && g_card_kind >= 0 && g_copies; \}/);
// Several ways to hand the pieces over; the first that keeps up is used. Once
// for a firmware, each noted before it runs: one that ends the start leaves
// everything off.
const once = body(slide, 'void test_once(');
assert.match(once, /tested\.trials\[tested\.count\+\+\];[\s\S]*keep\(\);\s*trial = try_ring\(/);
before(once, 'run(What::Card, tested.upright)', 'if (p4_card_zoom::state() != p4_card_zoom::State::Hung) tested.card = tested.upright;', 'no cards after an engine that hung');
assert.match(once, /if \(!tested\.finished\) tested\.sideways = tested\.upright = tested\.card = -1;/);
before(once, 'tested.finished = kRowsTested;', 'run(What::Card, tested.upright)', 'the rows are kept first');
before(once, 'tested.card_tried = 1;', 'run(What::Card, tested.upright)', 'a start that ends there does not come back to it');
before(once, 'tested.paces_tried++;', 'run(What::Copies, tested.upright)', 'nor to a pace of the copies');
before(once, 'run(What::Copies, tested.upright)', 'tested.finished = kAllTested;', 'done after the last');
// The pieces are whole requests of the kind, except the driver's own.
const kinds = [...slide.matchAll(/\{DW_GDMA_BURST_ITEMS_(\d+), (\d+), (?:true|false), "/g)].map(([, items, step]) => [Number(items), Number(step)]);
assert.ok(kinds.length >= 4);
for (const [items, step] of kinds) assert.ok(items === 256 || step * 2 % (items * 8) === 0, `${items} x 8 bytes in ${step} pixels`);

// The interrupt: PSRAM only with the cache on, the marks for every picture,
// and the board's own refresh callback still runs.
const done = body(slide, 'bool IRAM_ATTR picture_done(');
before(done, 'if (spi_flash_cache_enabled()) {', 'set_short_list(', 'no PSRAM without the cache');
before(done, 'dw_gdma_lli_set_block_markers(', 'dw_gdma_channel_enable_ctrl(channel, true);', 'marks before the start');
assert.match(done, /marks\.is_last = i \+ 1 == g_used;/);
assert.match(done, /return g_refresh_done \? g_refresh_done\([\s\S]*/);
assert.match(done, /if \(g_ending\) \{[\s\S]*return g_driver_done\(channel, event, user\);/);
assert.doesNotMatch(done, /Serial|heap_caps|esp_cache_msync/);
// A panel that stops asking gets its driver back.
assert.match(body(slide, 'bool settled() {'), /> 200000U\) \{\s*give_back\(\);/);
assert.match(body(slide, 'void give_back(bool announce = true) {'), /hook\(false\);\s*hook_ring\(false\);[\s\S]*dw_gdma_channel_abort\(g_channel\);[\s\S]*dw_gdma_channel_enable_ctrl\(g_channel, true\);/);

const presenter = read('src/devices/common/p4_dsi_camera_presenter.cpp');
const end = body(presenter, 'void Presenter::endSlide(bool forward) {');
before(end, 'if (forward) showHiddenUi();', 'p4_dsi_page_slide::end();', 'the driver knows the new framebuffer before it reads by itself');
before(end, 'sliding_ = false;', 'showHiddenUi();', 'showHiddenUi() refuses while a slide runs');
assert.match(body(presenter, 'bool Presenter::showHiddenUi() {'), /if \(sliding_\) return false;/, 'a frame drawn during a slide swaps nothing');
assert.match(body(presenter, 'bool Presenter::beginSlide('), /if \(!prepared \|\| !p4_dsi_page_slide::begin\([^{]*\{\s*active_index_ \^= 1U;\s*hidden_ui_ = false;\s*return false;/);

// The loop: a slide that arrived ends before the next switch, the new page is
// drawn whole, and a touch never reaches a page nobody sees.
const tiles = read('src/ui/tabs/tiles/tab_tiles_unified.cpp');
const pending = body(tiles, 'void tiles_process_pending_folder_switch() {');
before(pending, 'page_slide::service();', 'if (!g_folder_switch_pending) {', 'a page that goes back is switched in the same pass');
assert.match(pending, /page_slide::before_draw\(\);\s*lv_refr_now\(display\);\s*page_slide::drawn\(\);/);
const display = read('src/core/display/display_manager.cpp');
assert.match(display, /page_slide::touch\(true, mapped_x, mapped_y\);\s*data->state = page_slide::holds_touch\(\) \? LV_INDEV_STATE_RELEASED : LV_INDEV_STATE_PRESSED;/);
assert.match(display, /\} else \{\s*page_slide::touch\(false, 0, 0\);/);
const manager = read('src/ui/ui_manager.cpp');
const start = body(manager, 'bool UIManager::startSlide(');
before(start, 'page_slide::begin(', 'switchToFolder(target);', 'the old page is kept before LVGL gets the new one');
before(start, 'isFolderPinEnabled(target)) return false;', 'page_slide::begin(', 'nothing of a folder before its PIN');
// Home comes from the edge its swipe starts at.
assert.match(manager, /if \(access_gesture_action == swipe_gestures::kHome && slideHome\(input, released\)\) return;/);
assert.match(body(manager, 'bool UIManager::slideHome('), /case SettingsRevealEdge::Bottom: way = PageWay::FromBelow; gone = -dy; break;/);
before(start, 'tiles_folder_ready(target)', 'page_slide::begin(', 'only a prepared page slides');

// Every other board keeps its page turn.
const select = read('src/devices/page_slide_select.h');
assert.match(select, /#if defined\(DEVICE_GUITION_JC8012P4A1_V2\) \|\| defined\(DEVICE_GUITION_ESP32_4848S040\) \|\| \\\s*defined\(HOMETILES_LAB_PAGE_SLIDE\)\s*#define DEVICE_PAGE_SLIDE/);
assert.doesNotMatch(read('src/devices/device_select.h'), /DEVICE_PAGE_SLIDE/, 'LVGL is not rebuilt for it');
console.log('p4 page slide: ok');
