// The Guition S3's picture stood one pixel beside its place (user 2026-12-23
// and 2026-12-27) and nothing noticed: rgb_scanout_watch.h goes by time and
// needs about 100 pixels. rgb_place.h counts the bytes that wait for the panel
// between two pictures. Here a display engine takes pixels from a DMA that
// fetches the picture in bursts, pixels are lost and sent twice, and the real
// check has to see each of them, start anew once and never without a reason.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const ran = compileAndRun({
  label: 'RGB picture place',
  harness: String.raw`
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <random>
#include "src/devices/common/rgb_place.h"
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
using rgb_place::Check;
using Found = Check::Found;

constexpr int64_t kFrame = 480 * 480 * 2;
// Bytes since the start: what the DMA fetched, what the engine has. In a
// blanking the engine holds the picture taken so far and its own full FIFO.
struct Panel {
  int64_t burst, room, engine;   // the engine's FIFO in bytes
  int64_t first = 0;             // where in the picture the stream began
  int64_t missing = 0;           // bytes the glass shows too late (lost: too early)
  int64_t pictures = 0;
  uint32_t waiting() const {
    // Taken by the engine at the end of this picture.
    const int64_t taken = pictures * kFrame - missing + engine;
    // Whole bursts from the first pixel of every picture on, while there is room.
    int64_t fetched = taken / burst * burst;
    while (fetched + burst - taken <= room) fetched += burst;
    while (fetched - taken > room) fetched -= burst;
    return static_cast<uint32_t>(fetched - taken < 0 ? 0 : fetched - taken);
  }
  void start() { missing = 0; }
};

uint32_t now_ms = 0xFFFFF000u;   // millis() wraps
int main() {
  // Whatever the bursts and FIFOs really are: a pixel changes the number.
  for (const int64_t burst : {16, 32, 64}) {
    for (const int64_t room : {128, 144, 152, 160}) {
      for (const int64_t engine : {32, 34}) {
        for (const int moved : {-7, -3, -2, -1, 1, 2, 3, 5, 7}) {
          Panel panel{burst, room, engine};
          Check check;
          for (int i = 0; i < 4; ++i) { panel.pictures += i & 1; check.look(0, panel.waiting(), now_ms += 100); }
          CHECK(!check.known());
          for (int i = 0; i < 4; ++i) check.look(1, panel.waiting() - 4, now_ms += 100);
          CHECK(check.known());
          // Hours in its place.
          for (int i = 0; i < 40000; ++i) { ++panel.pictures; const Found found = check.look(0, panel.waiting(), now_ms += 100); CHECK(found == Found::Nothing || found == Found::Right); }
          panel.missing = 2 * moved;
          int looks = 0;
          Found found = Found::Nothing;
          while (found == Found::Nothing || found == Found::Right) { ++panel.pictures; found = check.look(0, panel.waiting(), now_ms += 100); CHECK(++looks <= 2 * Check::kSame); }
          CHECK(found == Found::Moved);
          panel.start();
          check.started_anew(now_ms);
          do { ++panel.pictures; found = check.look(0, panel.waiting(), now_ms += 100); } while (found == Found::Nothing);
          CHECK(found == Found::Back);
          for (int i = 0; i < 1000; ++i) { ++panel.pictures; found = check.look(0, panel.waiting(), now_ms += 100); CHECK(found == Found::Nothing || found == Found::Right); }
        }
      }
    }
  }
  // A start that does not help is the only one.
  {
    Check check;
    for (int i = 0; i < 4; ++i) check.look(0, 94, now_ms += 100);
    int starts = 0, not_cured = 0;
    for (int i = 0; i < 5000; ++i) {
      const Found found = check.look(0, 96, now_ms += 100);
      if (found == Found::Moved) { ++starts; check.started_anew(now_ms); }
      if (found == Found::NotCured) ++not_cured;
    }
    CHECK(starts == 1 && not_cured == 1 && !check.on());
  }
  // One that helps, until the next list moves the picture again: every time,
  // but not at once.
  {
    Check check;
    for (int i = 0; i < 4; ++i) check.look(0, 94, now_ms += 100);
    int starts = 0, back = 0;
    uint32_t bytes = 96, last_ms = 0;
    for (int i = 0; i < 5000; ++i) {
      const Found found = check.look(0, bytes, now_ms += 100);
      CHECK(found != Found::NotCured && found != Found::Unsteady);
      if (found == Found::Moved) {
        CHECK(!starts || now_ms - last_ms >= Check::kPauseMs);
        ++starts;
        last_ms = now_ms;
        check.started_anew(now_ms);
        bytes = 94;
      }
      if (found == Found::Back) { ++back; bytes = 96; }
    }
    CHECK(starts > 100 && back >= starts - 1 && check.on());
  }
  // The log of a run: where it changed, and no more than it holds.
  {
    rgb_place::Trace trace;
    for (uint32_t i = 1; i <= 50; ++i) trace.add(i, i < 12 ? 94 : 96);
    CHECK(trace.pictures == 50 && trace.changes == 2 && trace.picture[0] == 1 && trace.bytes[0] == 94 && trace.picture[1] == 12 && trace.bytes[1] == 96);
    for (uint32_t i = 0; i < 70000; ++i) trace.add(i, i % 2 ? 90 : 92);
    CHECK(trace.changes == rgb_place::Trace::kPlaces + 1);
  }
  // The user's Guition S3, 2026-12-27: 28 bytes with one framebuffer, 24 with
  // the other, through every page and list of the log. Nothing had moved, and
  // b18 started the picture anew at the first page.
  {
    Check check;
    const uint32_t right[2] = {28, 24};
    for (uint8_t framebuffer = 0; framebuffer < 2; ++framebuffer) {
      for (int i = 0; i < Check::kSame; ++i) check.look(framebuffer, right[framebuffer], now_ms += 1);
    }
    CHECK(check.known() && check.right(0) == 28 && check.right(1) == 24);
    uint8_t shown = 0;
    const auto rest = [&](int looks, int32_t moved, Found wanted) {
      int seen = 0;
      for (int i = 0; i < looks; ++i) {
        const Found found = check.look(shown, static_cast<uint32_t>(static_cast<int32_t>(right[shown]) + moved), now_ms += 120);
        if (found == wanted && wanted != Found::Right) return true;
        CHECK(found == Found::Nothing || found == Found::Right);
        seen += found == Found::Right;
      }
      return wanted == Found::Right && seen > 0;
    };
    // A page changes the framebuffer, a list and a page that comes back do not.
    for (const char what : {'p', 'p', 'p', 'p', 'l', 'l', 'p', 'p', 'p', 'l', 'l', 'l', 'p', 'l', 'p', 'p', 'p'}) {
      CHECK(rest(9, 0, Found::Right));
      // Just before the change two looks more: they do not count for the other.
      check.look(shown, right[shown], now_ms += 120);
      check.look(shown, right[shown], now_ms += 120);
      if (what == 'p') shown ^= 1U;
    }
    CHECK(check.on());
    // A picture that does move is seen with either, also when it moved while
    // the other one was on show.
    for (int i = 0; i < 20; ++i) {
      CHECK(rest(2 * Check::kSame + 32, 4, Found::Moved));
      if (i & 1) shown ^= 1U;
      check.started_anew(now_ms);
      CHECK(rest(Check::kSame, 0, Found::Back));
      shown ^= 1U;
      CHECK(rest(9, 0, Found::Right));
    }
    CHECK(check.on() && check.look(2, 99, now_ms) == Found::Nothing);
  }
  // A single look that says something else is nothing.
  {
    Check check;
    for (int i = 0; i < 4; ++i) check.look(0, 94, now_ms += 100);
    std::mt19937 random(7);
    for (int i = 0; i < 200000; ++i) {
      const Found found = check.look(0, random() % 9 ? 94 : 90 + random() % 8, now_ms += 100);
      CHECK(found == Found::Nothing || found == Found::Right);
    }
    CHECK(check.on());
  }
  // A board where it changes all the time: once said, then silent, no start.
  {
    Check check;
    for (int i = 0; i < 4; ++i) check.look(0, 94, now_ms += 100);
    std::mt19937 random(9);
    int unsteady = 0;
    for (int i = 0; i < 100000; ++i) {
      const Found found = check.look(0, static_cast<uint32_t>(i % 3 * 2 + 90), now_ms += 100);
      CHECK(found == Found::Nothing || found == Found::Unsteady);
      unsteady += found == Found::Unsteady;
    }
    CHECK(unsteady == 1 && !check.on());
  }
  // The looks: only while the panel takes nothing, with time left for a start.
  CHECK(!rgb_place::looks_now(0, 1735) && !rgb_place::looks_now(199, 1735) && rgb_place::looks_now(200, 1735));
  CHECK(rgb_place::looks_now(1235, 1735) && !rgb_place::looks_now(1236, 1735) && !rgb_place::looks_now(24000, 1735));
  CHECK(!rgb_place::looks_now(300, 700) && !rgb_place::looks_now(0xFFFFFFF0u, 1735));
  std::puts("RGB picture place OK");
  return 0;
}
`,
});
assert.match(String(ran?.stdout ?? ran), /RGB picture place OK/);

const read = file => readRepoFile(file).replace(/\r\n/g, '\n');
const display = read('src/devices/common/rgb_sliding_display.h');
// Learnt right behind the start, before the driver's restart can move it.
assert.match(display, /void streamIs\(const Stream& stream\) \{\s*stream_ = stream;\s*learnPlace\(\);/);
for (const board of ['guition_esp32_4848s040', 'golden_security_gs_t3e_v2', 'golden_security_gs_t3e_v24', 'panlee_zx3d95ce01s',
  'waveshare_s3_touch_lcd_4', 'waveshare_s3_touch_lcd_4b']) {
  const code = read(`src/devices/${board}/device_${board}.cpp`);
  const start = code.indexOf('esp_lcd_panel_init(panel_handle_)');
  const mask = code.indexOf('maskVsyncInterrupt();', start);
  const buffers = code.indexOf('esp_lcd_rgb_panel_get_frame_buffer(', start);
  const known = code.indexOf('streamIs({', start);
  assert.ok(start > 0 && mask > start && buffers > mask && known > buffers, `${board} learns the place behind the masked start`);
}
const check = display.slice(display.indexOf('void checkPlace() {'), display.indexOf('static constexpr uint32_t kStraightenPauseMs'));
// Never while something else has the stream or the framebuffers.
for (const busy of ['atomic_pending_', 'storage_transition_', 'stream_stopped_', 'sliding_', 'rgb_pause::g_standing', '!rgb_page_slide::left()']) {
  assert.ok(check.slice(0, check.indexOf('return;')).includes(busy), busy);
}
// Each framebuffer has its own number, learnt at the start with both of them.
const learn = display.slice(display.indexOf('void learnPlace() {'), display.indexOf('// Once per loop pass: a look'));
assert.match(learn, /framebuffer < 2; \+\+framebuffer\)[\s\S]*esp_lcd_panel_draw_bitmap\([^;]*framebuffers_\[framebuffer\]\)[\s\S]*looked = waitForPicture\(\) && waitForPicture\(\) && waitForPicture\(\);/);
assert.match(learn, /esp_lcd_panel_draw_bitmap\([^;]*framebuffers_\[0\]\) != ESP_OK \|\| !place_\.known\(\)\) place_\.switch_off\(\);/, 'the first one is on show again');
assert.match(check, /const uint8_t shown = active_index_;\s*switch \(place_\.look\(shown, bytes, millis\(\)\)\)/);
// The start anew: at the beginning of a blanking, then told to the check.
assert.match(check, /wait_for_frame\(frames_ended_, seen\);\s*delayMicroseconds\(rgb_place::kFromUs\);\s*const bool started = reviveStream\(\);\s*place_\.started_anew\(millis\(\)\);/);
// Whoever asks for a test build has to know that it is one (b17 had the looks
// and no log of them).
for (const file of ['src/devices/common/rgb_sliding_display.h', 'src/devices/common/rgb_page_slide.cpp', 'src/devices/common/rgb_list_ring.cpp']) {
  const source = read(file);
  const include = source.indexOf('#include "src/core/firmware/firmware_version.h"');
  assert.ok(include > 0 && include < source.indexOf('HOMETILES_BETA_BUILD'), `${file} includes firmware_version.h`);
}
// While a page or a list moves, every picture is looked at, and the log tells
// where the number changed.
const slide = read('src/devices/common/rgb_page_slide.cpp');
assert.match(slide, /ulTaskNotifyTake\(pdTRUE, portMAX_DELAY\);\s*look\(\);/);
assert.equal(slide.match(/g_trace = rgb_place::Trace\(\);/g).length, 2, 'a page and a list each begin their own');
assert.match(display, /rgb_page_slide::end\(forward\);\s*#if defined\(HOMETILES_BETA_BUILD\) \|\| defined\(HOMETILES_TEST_BUILD\)\s*logTrace\(\);/);
console.log('RGB picture place: every shift from one pixel on is seen, one start each, none without a reason');
