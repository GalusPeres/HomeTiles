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
assert.match(body(slide, 'void end() {'), /if \(g_row_by_row \|\| g_whole_grouped\) \{\s*g_ending = true;\s*\} else \{\s*hook\(false\);/);
// Measured in the dark before anybody sees one.
assert.match(body(slide, 'Trial try_ring('), /trial\.ok = ran && !trial\.dry && !trial\.rescued && trial\.waits <= 2 && trial\.longest_us <= period_us \+ period_us \/ 20;/);
// The channel's messages are switched on while it rests: done while it ran,
// none came (V2 b16). A timer is the other way to look after the ring.
before(body(slide, 'bool IRAM_ATTR picture_done('), 'int_sig_ena0.val | kRingEvents;', 'dw_gdma_channel_enable_ctrl(channel, true);', 'switched on before the picture starts');
assert.doesNotMatch(ring, /enable_intr/);
assert.match(body(slide, 'bool IRAM_ATTR timer_tick('), /if \(!g_ring_on\) \{\s*g_timer_on = false;\s*gptimer_stop\(timer\);/);
// The ring alone is one picture long too.
assert.match(slide, /g_feed\.rows = g_plain \? static_cast<int32_t>\(g_frame_bytes \/ g_plain_bytes\) : g_panel\.rows;/);
assert.match(init, /g_plain_bytes = g_whole_bursts \? p4_dsi_slide::kBurstBytes : config\.row_bytes;/, 'a 720 x 720 panel has no picture of whole bursts');
// The panel never stays blue: the test helps a waiting DMA on, and a panel
// without pictures restarts; the third stop gives the way up.
assert.match(body(slide, 'Trial try_ring('), /if \(help_on\(\)\) \+\+trial\.rescued;/);
assert.match(body(slide, 'void start_over(What broken) {'), /p4_slide_tests::stopped\(g_tested, broken\);[\s\S]*putBytes\([\s\S]*esp_restart\(\);/);
// Whether the panel stopped is asked with the stamp read before the clock:
// the other way round a running one looked stopped now and then (b22).
assert.match(body(slide, 'Trial try_ring('), /since_us\(g_last_us\) < 6 \* period_us/);
assert.match(body(slide, 'bool settled() {'), /since_us\(g_last_us\) > 200000U/);
// What the log of a slide without its own way needs to say why.
assert.match(body(slide, 'void service() {'), /g_slid && \(!g_state_ms \|\| \(g_work_ready && kEverySlide\) \|\| \(fallback && millis\(\) - g_state_ms > 60000U\)\)[\s\S]*log_state\(\);/);
// The work pages have every second pixel only while a page moves along the
// rows: the slide is over when the page is where it belongs, not before.
assert.match(body(slide, 'bool compose_work(p4_work_slide::Next& next) {'),
  /along_rows \? p4_work_pages::place_in\(next\.work_page, wanted, last, g_length\) : wanted;\n\s*g_work_behind = place != wanted;/);
// The loop draws the new page with the same engine: it goes round while the
// work pages are filled.
const filled = read('src/devices/common/p4_work_slide.cpp');
assert.match(body(filled, 'bool copy(const Plan& plan, uint8_t* to) {'), /if \(!all_back\(\)\) return false;\n\s*dma2d_arbiter::hand_over\(\);\n\s*if \(!dma2d_arbiter::lock\(kCopyTimeoutMs\)\) return false;/);
// Up and down by one pixel: every piece starts on a 64 bit word (read 16 bit
// at a time the panel ran dry, V2 b19), three copies hold the page one to
// three pixels further on. They go when no picture needs them any more.
assert.doesNotMatch(slide, /TRANS_WIDTH_16/);
assert.match(slide, /constexpr uint32_t kShifts\[p4_frame_copier::kMostJobs\] = \{2, 1, 3\};/);
const copies = body(slide, 'void make_copies(uint32_t page) {');
assert.match(copies, /const uint8_t\* const from = page \? g_to : g_from;[\s\S]*jobs\[count\]\.from = from \+ kShifts\[i\] \* p4_dsi_slide::kPixelBytes;/);
before(body(slide, 'void drop_copies() {'), 'p4_frame_copier::cancel();', 'free_copies(0);', 'nothing writes into freed memory');
// Copies that could not be made are never taken for the ones before them.
assert.match(copies, /if \(count && p4_frame_copier::start\(jobs, count\)\) \{\s*g_copied = page;\s*g_copies_seen = 0;\s*return;\s*\}[\s\S]*free_copies\(page\);\s*g_both = false;/);
// Both pages of a panel that lies as the screen, the new one once it is drawn
// and until the end not drawn into; not a page that only gives way.
assert.match(body(slide, 'void take_copies() {'), /if \(g_both && !g_copied && g_opened && !p4_frame_copier::busy\(\)\) make_copies\(1\);/);
assert.match(slide, /bool still\(\) \{ return g_active && g_opened && \(g_both \|\| \(g_work && !g_is_card && !display_slide::only_pulled\(\)\)\); \}/);
// The work pages (ESP32-P4 v3.x, test-p4-work-pages.mjs): the interrupt only
// takes what is ready, their task never writes into the one on show, and the
// slide is over once its last picture was shown.
const work = read('src/devices/common/p4_work_slide.cpp');
const next = body(work, 'bool IRAM_ATTR next_picture(');
assert.doesNotMatch(next, /Serial|heap_caps|esp_cache|esp_async|g_room/);
assert.match(next, /shown = g_waiting;\s*g_shown_page = g_waiting_page;\s*g_waiting_page = -1;/);
const make = body(work, 'bool make() {');
assert.match(make, /const int32_t page = g_shown_page == 0 \? 1 : 0;/);
before(make, 'copy(plan, g_memory[page])', 'g_waiting_page = page;', 'copied before it is shown');
assert.match(make, /if \(!copy\(plan, g_memory\[page\]\)\) \{[\s\S]*?holds\.begin\(\);\s*return false;/, 'an interrupted copy leaves nothing known');
before(make, 'g_again = true;', 'g_again = false;', 'one that was not made is made again');
assert.match(work, /bool idle\(\) \{ return g_waiting_page < 0 && !g_making && !g_again; \}/);
assert.match(body(work, 'void task(void*) {'), /if \(!g_on \|\| g_waiting_page >= 0\) continue;/, 'never a second one before the first is shown');
const copying = body(work, 'bool copy(const Plan& plan, uint8_t* to) {');
before(copying, 'dma2d_arbiter::lock(', 'submit(', 'not beside the PPA or the JPEG decoder');
assert.equal(work.match(/esp_async_memcpy_dma2d\(g_dma/g).length, 1, 'nothing is copied but in submit()');
assert.equal(work.match(/[^_]submit\(/g).length, 2, 'which only copy() asks for');
before(copying, 'if (!all_back()) return false;', 'dma2d_arbiter::hand_over();', 'nothing of it still runs when another one has the engine');
assert.match(copying, /if \(!all_back\(\)\) return false;\n\s*dma2d_arbiter::unlock\(\);\n\s*return ok;/);
assert.match(body(work, 'bool all_back() {'), /if \(taken < kBacklog\) \{[^}]*g_broken = true;\s*return false;/, 'a copy that never came back keeps the engine');
assert.match(body(slide, 'bool settled() {'), /return done && \(!g_work \|\| \(p4_work_slide::idle\(\) && !g_work_behind\)\);/);
assert.match(body(slide, 'void end() {'), /if \(g_work\) p4_work_slide::end\(\);/);
// Their 4 MB are there for as long as a page slides, not longer: held all the
// time the V2 had no room left for an update that is sent to it (b6).
assert.doesNotMatch(body(work, 'bool init('), /heap_caps_aligned_alloc|take_pages/, 'not from the start');
assert.equal(work.match(/heap_caps_aligned_alloc\(/g).length, 1);
assert.match(body(work, 'bool take_pages() {'), /if \(!room_for_pages\(\)\) return false;[\s\S]*heap_caps_aligned_alloc\([\s\S]*esp_cache_msync\([\s\S]*if \(!ok\) free_pages\(\);/);
assert.match(body(work, 'bool begin('), /if \(g_making \|\| !take_pages\(\)\) return false;/);
assert.match(body(work, 'void drop() {'), /if \(g_memory\[0\] && !g_on && !g_making && !g_broken\) free_pages\(\);/, 'and nothing writes into them then');
assert.match(body(slide, 'void service() {'), /else if \(!g_ending && !g_ring_on\) \{\s*drop_copies\(\);\s*p4_work_slide::drop\(\);/, 'the panel shows its own picture again');
assert.match(slide, /return efuse_hal_chip_revision\(\) >= 300;/);
assert.match(body(slide, 'bool begin(const Start& wanted) {'), /const bool along_rows = upright != wanted\.lies;\s*g_both = along_rows && !way_uncovers\(wanted\.way\) && [^;]*!display_slide::only_pulled\(\);\s*if \(g_copies && along_rows && \(g_both \|\| way_uncovers\(wanted\.way\)\)\) make_copies\(0\);/);
before(begin, 'if (!wait_for_driver()) return false;', 'drop_copies();', 'nor is it shown');
assert.match(body(slide, 'void service() {'), /else if \(!g_ending && !g_ring_on\) \{\s*drop_copies\(\);/);
// A card: what is uncovered is known before the first picture asks for it, and
// nothing is made or waited for (b21 scaled it, 32 ms a picture).
before(begin, 'g_run.begin(', '  hook(true);', 'the order is there first');
before(begin, 'set_windows(start.card);', '  hook(true);', 'and its parts');
assert.match(body(slide, 'bool begin_card(const Start& wanted) {'), /return cards_ready\(\) && !g_active && [^;]*start\(wanted, g_work_ready \? kWorkPages : g_upright_kind, 0\);/);
assert.match(body(slide, 'bool cards_ready() {'), /!g_no_cards && g_copies && g_upright_kind >= 0 && kKinds\[g_upright_kind\]\.step == p4_dsi_slide::kStep/);
// The list of a picture is large: it is written where it is used, never on the
// interrupt's stack.
assert.doesNotMatch(body(slide, 'bool IRAM_ATTR picture_done('), /RowFrame/);
assert.match(slide, /p4_dsi_slide::compose_window\(frame, g_panel, window\.at, window\.rounding, g_to, g_from\);/);
// Several ways to hand the pieces over; the first that keeps up is used, each
// noted before it runs (p4_slide_tests.h, test-p4-slide-tests.mjs).
const once = body(slide, 'void test_once(');
assert.match(once, /tested\.trials\[tested\.count\+\+\];[\s\S]*keep_tested\(\);[\s\S]*trial = try_ring\(/, 'noted before it runs');
// Nobody sees it (user 2026-12-26: black for a moment as it was switched on):
// both framebuffers hold the picture on show, or the light is off.
assert.match(once, /if \(!asked\) g_still = same_picture\(\);\s*asked = true;\s*if \(!g_still && !hidden\) \{\s*hidden = true;\s*display_slide::trials\(true\);\s*\}[\s\S]*trial = try_ring\([^;]*;\s*if \(!trial\.ok\) g_still = false;/);
before(once, 'g_still = false;\n  if (tested.finished)', 'if (hidden) display_slide::trials(false);', 'the next slide moves');
// A panel that stopped in the middle of a picture starts once more, still dark,
// and only where the answers were kept: never one restart after the other.
assert.match(once, /if \(trial\.stopped\) stopped = true;/);
assert.match(once, /const bool noted = keep_tested\(\);\s*if \(open\) store\.end\(\);[\s\S]*if \(stopped && noted\) restart_panel\(\);\s*if \(hidden\) display_slide::trials\(false\);/);
assert.match(once, /return open && store\.putBytes\(kTestedKey, &tested, sizeof\(tested\)\) == sizeof\(tested\);/);
before(body(slide, 'bool same_picture() {'), 'esp_cache_msync(shown', 'memcpy(other, shown', 'the picture in the memory, not in the cache');
// What the interrupt asks lies in it: a function of its own would lie in the
// flash, which a write has switched off (v0.9.14b8 had way_goes_left() there).
for (const [, inlined, name] of read('src/ui/navigation/page_way.h').matchAll(/^(__attribute__\(\(always_inline\)\) )?constexpr bool (way_\w+)\(/gm)) {
  assert.ok(inlined, `${name}() is always inlined`);
}
assert.match(body(slide, 'bool IRAM_ATTR picture_done('), /if \(g_still\) p4_dsi_slide::stand_still\(g_feed\.frame, g_from, g_to\);/);
assert.match(once, /if \(hidden\) display_slide::trials\(false\);/);
assert.match(once, /g_by_timer = tested\.by_timer != 0;\s*trial = try_ring\(/, 'a second round starts with the messages again');
assert.match(once, /if \(p4_slide_tests::rows_due\(tested, kept\)\) \{[\s\S]*p4_slide_tests::test_rows\(/);
assert.match(once, /if \(!tested\.finished\) tested\.sideways = tested\.upright = -1;/);
before(once, 'p4_slide_tests::test_rows(', 'run_trial(What::Copies, tested.upright)', 'the rows are kept first');
before(once, 'tested.paces_tried++;', 'run_trial(What::Copies, tested.upright)', 'nor to a pace of the copies');
before(once, 'run_trial(What::Copies, tested.upright)', 'if (tested.finished) tested.finished = p4_slide_tests::kAllTested;', 'done after the last');
// The pieces are whole requests of the kind, except the driver's own.
const kinds = [...slide.matchAll(/\{DW_GDMA_BURST_ITEMS_(\d+), (\d+), (?:true|false), (?:true|false), "/g)].map(([, items, step]) => [Number(items), Number(step)]);
assert.equal(kinds.length, 6);
// Kept in NVS by their place: a panel that passed with one goes on with it.
assert.deepEqual([...slide.matchAll(/\{DW_GDMA_BURST_ITEMS_\d+, \d+, (?:true|false), (?:true|false), "([^"]+)"\}/g)].map(([, name]) => name),
  ['2048', '64', '32', '2048 calm', '2048 grouped', '2048 grouped calm']);
const order = slide.match(/constexpr uint8_t kKindOrder\[\] = \{([\d, ]+)\};/)[1].split(',').map(Number);
assert.deepEqual([...order].sort(), [0, 1, 2, 3, 4, 5], 'every kind once');
assert.deepEqual(order.slice(0, 2), [0, 4], "the driver's own first, then the manual's");
// The bridge counts a picture's pieces in groups; it is told where the channel
// rests, and never while the driver's single piece goes out.
assert.match(slide, /interval\.dma_multiblk_en = 1;\s*flow\.dma_flow_multiblk_num = pieces;/);
assert.match(slide, /constexpr uint32_t kGroup = 15;/);
assert.match(body(slide, 'void use_kind(int kind) {'), /g_feed\.group = kKinds\[kind\]\.grouped \? kGroup : 1;\s*g_ring_way = grouped_way\(g_feed\.group\);/);
before(body(slide, 'bool IRAM_ATTR picture_done('), 'set_bridge(grouped_way(g_whole_grouped ? g_used : 1));', 'dw_gdma_channel_use_link_list(channel, g_list);', 'whole rows, too');
// The bridge has the ring's way only while the ring's pictures go out, and the
// driver's before its next one: changed where the channel rests.
assert.match(body(slide, 'void use_kind(int kind) {'), /g_ring_way\.interval = interval\.val;\s*g_ring_way\.block = block\.val;/);
assert.doesNotMatch(body(slide, 'void use_kind(int kind) {'), /MIPI_DSI_BRIDGE/);
assert.match(body(slide, 'bool IRAM_ATTR picture_done('), /set_bridge\(g_driver_way\);\s*return g_driver_done\(/);
before(body(slide, 'bool IRAM_ATTR picture_done('), 'set_bridge(g_ring_way);', 'dw_gdma_channel_enable_ctrl(channel, true);', 'before the ring starts');
before(body(slide, 'void give_back(bool announce = true) {'), 'dw_gdma_channel_abort(g_channel);', 'set_bridge(g_driver_way);', 'the channel rests');
before(body(slide, 'void give_back(bool announce = true) {'), 'set_bridge(g_driver_way);', 'dw_gdma_channel_enable_ctrl(g_channel, true);', 'the driver finds its own');
before(init, 'g_driver_way.interval = MIPI_DSI_BRIDGE.dma_frame_interval.val;', 'test_once(', "read before the ring's");
// Whole rows were tried where nothing else goes; a panel that stopped at them
// three times changes its pages at once.
assert.match(init, /whole = p4_slide_tests::whole_rows\(tested\); whole >= 0\) g_whole_rows = g_whole_bursts && whole;/);
assert.match(body(slide, 'void give_back(bool announce = true) {'), /start_over\(g_work \? What::Work : !g_row_by_row \? What::Whole :/);
for (const [items, step] of kinds) assert.ok(items === 256 || step * 2 % (items * 8) === 0, `${items} x 8 bytes in ${step} pixels`);

// The interrupt: PSRAM only with the cache on, the marks for every picture,
// and the board's own refresh callback still runs.
const done = body(slide, 'bool IRAM_ATTR picture_done(');
before(done, 'spi_flash_cache_enabled()) {', 'set_short_list(', 'no PSRAM without the cache');
before(done, 'dw_gdma_lli_set_block_markers(', 'dw_gdma_channel_enable_ctrl(channel, true);', 'marks before the start');
assert.match(done, /marks\.is_last = i \+ 1 == g_used;/);
assert.match(done, /const bool told = g_refresh_done \? g_refresh_done\([\s\S]*return told \|\| yields;/);
assert.match(done, /if \(g_ending\) \{[\s\S]*return g_driver_done\(channel, event, user\);[\s\S]*if \(g_row_by_row\) \{/);
assert.doesNotMatch(done, /Serial|heap_caps|esp_cache_msync/);
// A panel that stops asking gets its driver back.
assert.match(body(slide, 'bool settled() {'), /> 200000U\) \{\s*give_back\(\);/);
assert.match(body(slide, 'void give_back(bool announce = true) {'), /hook\(false\);\s*hook_ring\(false\);[\s\S]*dw_gdma_channel_abort\(g_channel\);[\s\S]*dw_gdma_channel_enable_ctrl\(g_channel, true\);/);

const presenter = read('src/devices/common/p4_dsi_camera_presenter.cpp');
const end = body(presenter, 'void Presenter::endSlide(bool forward) {');
// Only pulled at the end of the pages: the UI goes on where it was shown.
assert.match(end, /if \(display_slide::only_pulled\(\)\) \{\s*p4_dsi_page_slide::end\(\);\s*return;\s*\}/);
before(end.slice(end.indexOf('// The driver learns')), 'if (forward) showHiddenUi();', 'p4_dsi_page_slide::end();', 'the driver knows the new framebuffer before it reads by itself');
before(end, 'sliding_ = false;', 'showHiddenUi();', 'showHiddenUi() refuses while a slide runs');
assert.match(body(presenter, 'bool Presenter::showHiddenUi() {'), /if \(sliding_\) return false;/, 'a frame drawn during a slide swaps nothing');
assert.match(body(presenter, 'bool Presenter::beginSlide('), /if \(!p4_dsi_slide_engine::begin\([\s\S]*?\) \{\s*active_index_ \^= 1U;\s*hidden_ui_ = false;\s*return false;/);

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
// The page under it comes from the edge the swipe starts at.
assert.match(manager, /if \(access_gesture_action == swipe_gestures::kBack && !status_menu::is_open\(\) && slideFromEdge\(input, oneBack\(\), released\)\) return;/);
assert.match(body(manager, 'bool UIManager::slideFromEdge('), /case SettingsRevealEdge::Bottom: way = PageWay::FromBelow; gone = -dy; pull = Pull::Way::Up; break;/);
before(start, 'tiles_folder_ready(target)', 'page_slide::begin(', 'only a prepared page slides');

// Which boards have it: test-page-slide-every-board.mjs.
assert.doesNotMatch(read('src/devices/device_select.h'), /DEVICE_PAGE_SLIDE/, 'LVGL is not rebuilt for it');
console.log('p4 page slide: ok');
