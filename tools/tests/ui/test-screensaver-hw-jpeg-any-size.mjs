// Screensaver wallpapers of any size use the P4 JPEG hardware. Before, only
// widths and heights in multiples of 16 did; a 1280x854 wallpaper fell back to
// TJpgDec and held the loop for 727 ms at boot and on every slide (V2 b300).
// The decoder writes whole MCUs (esp_driver_jpeg: width and height rounded up
// to the luma MCU), so the buffer has padded rows and the padding is cut off.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');

const decode = cppFunctionDefinitions(read('src/ui/screensaver/image_screensaver.cpp'))
  .find(f => f.name === 'hw_decode_jpeg').source;
assert.doesNotMatch(decode, /& 15U/, 'no size is turned away from the hardware');
assert.match(decode, /info\.sample_method == JPEG_DOWN_SAMPLING_YUV420\) \{\s*mcu_w = 16;\s*mcu_h = 16;/);
assert.match(decode, /info\.sample_method == JPEG_DOWN_SAMPLING_YUV422\) \{\s*mcu_w = 16;\s*\}/);
assert.match(decode, /const uint32_t stride = jpeg_padded_output::align_up\(info\.width, mcu_w\);/);
assert.match(decode, /const uint32_t rows = jpeg_padded_output::align_up\(info\.height, mcu_h\);/);
// The padded size is what is allocated, budgeted and checked.
assert.match(decode, /const uint32_t pixels = stride \* rows;\s*if \(pixels > kMaxDecodePixels\) return nullptr;/);
// A layout other than the assumed one goes to TJpgDec instead of shifting rows.
const check = decode.indexOf('if (decoded_bytes != requested_bytes) {');
const crop = decode.indexOf('jpeg_padded_output::crop_in_place(decoded, stride, info.width, info.height);');
assert.ok(check > 0 && crop > check, 'the written size is checked before the padding is cut off');
assert.ok(crop < decode.indexOf('out_w = static_cast<uint16_t>(info.width);'));

// The crop itself, pixel by pixel, on the host: 1280x854 as 4:2:0 (rows of
// 1280, 864 rows), a 4:4:4 width that is not a multiple of 8 and an aligned
// image that stays untouched.
const out = compileAndRun({
  label: 'JPEG padded output crop',
  harness: `
#include <cstdio>
#include <vector>
#include "src/core/display/jpeg_padded_output.h"
using namespace jpeg_padded_output;
static int check(uint32_t w, uint32_t h, uint32_t mcu_w, uint32_t mcu_h) {
  const uint32_t stride = align_up(w, mcu_w), rows = align_up(h, mcu_h);
  std::vector<uint16_t> buf(static_cast<size_t>(stride) * rows);
  for (uint32_t y = 0; y < rows; ++y)
    for (uint32_t x = 0; x < stride; ++x)
      buf[static_cast<size_t>(y) * stride + x] = (x < w && y < h) ? static_cast<uint16_t>((y * 131u + x * 7u) & 0xFFFF) : 0xDEAD;
  crop_in_place(buf.data(), stride, w, h);
  for (uint32_t y = 0; y < h; ++y)
    for (uint32_t x = 0; x < w; ++x)
      if (buf[static_cast<size_t>(y) * w + x] != static_cast<uint16_t>((y * 131u + x * 7u) & 0xFFFF)) {
        std::printf("bad %ux%u at %u,%u\\n", w, h, x, y);
        return 1;
      }
  std::printf("%ux%u stride %u rows %u ok\\n", w, h, stride, rows);
  return 0;
}
int main() {
  int bad = 0;
  bad |= check(1280, 854, 16, 16);
  bad |= check(1283, 801, 8, 8);
  bad |= check(145, 145, 16, 8);
  bad |= check(1280, 800, 16, 16);
  return bad;
}
`,
});
if (out !== null) {
  assert.match(out, /1280x854 stride 1280 rows 864 ok/);
  assert.match(out, /1283x801 stride 1288 rows 808 ok/);
  assert.match(out, /145x145 stride 160 rows 152 ok/);
  assert.match(out, /1280x800 stride 1280 rows 800 ok/);
}
// A size whose width times height is not divisible by 8 never reached the
// hardware: esp_driver_jpeg refuses it by its frame header before it rounds
// the size up to the MCU itself (V2 b684: every 299x236 tile picture logged
// "Picture sizes not divisible by 8 are not supported" and took 52-69 ms in
// TJpgDec). The hardware gets a copy whose header names the padded size.
const refused = decode.indexOf('if (jpeg_padded_output::driver_refuses(info.width, info.height)) {');
const declared = decode.indexOf(
  'jpeg_padded_output::declare_padded_size(padded.bytes, len, info.width, info.height, stride, rows)');
const processed = decode.indexOf('jpeg_decoder_process(s_engine, &decode_cfg, data,');
assert.ok(refused > 0 && declared > refused && processed > declared,
          'a refused size is declared with its padding before the hardware decodes it');
assert.match(decode, /input_cfg\.buffer_direction = JPEG_DEC_ALLOC_INPUT_BUFFER;/, 'the copy is a driver input buffer');
assert.match(decode, /memcpy\(padded\.bytes, data, len\);[\s\S]*?data = padded\.bytes;/, 'the caller keeps its JPEG untouched');
assert.match(decode, /~PaddedCopy\(\) \{ free\(bytes\); \}/, 'the copy goes on every way out');

const header = compileAndRun({
  label: 'JPEG padded frame header',
  harness: `
#include <cstdio>
#include <vector>
#include "src/core/display/jpeg_padded_output.h"
using namespace jpeg_padded_output;
static void segment(std::vector<uint8_t>& out, uint8_t marker, const std::vector<uint8_t>& body) {
  out.push_back(0xFF);
  out.push_back(marker);
  out.push_back(static_cast<uint8_t>((body.size() + 2) >> 8));
  out.push_back(static_cast<uint8_t>(body.size() + 2));
  out.insert(out.end(), body.begin(), body.end());
}
static std::vector<uint8_t> frame(uint16_t w, uint16_t h) {
  return {8, static_cast<uint8_t>(h >> 8), static_cast<uint8_t>(h), static_cast<uint8_t>(w >> 8),
          static_cast<uint8_t>(w), 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1};
}
// SOI, a JFIF segment, an EXIF segment holding a thumbnail's own SOF0, fill
// bytes, DQT, the real SOF0, then the scan.
static std::vector<uint8_t> jpeg(uint16_t w, uint16_t h, bool with_frame = true) {
  std::vector<uint8_t> out = {0xFF, 0xD8};
  segment(out, 0xE0, {'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0});
  std::vector<uint8_t> exif = {'E', 'x', 'i', 'f', 0, 0, 0xFF, 0xD8, 0xFF, 0xC0, 0, 17};
  const std::vector<uint8_t> thumb = frame(160, 120);
  exif.insert(exif.end(), thumb.begin(), thumb.end());
  segment(out, 0xE1, exif);
  out.push_back(0xFF);
  segment(out, 0xDB, std::vector<uint8_t>(65, 1));
  if (with_frame) segment(out, 0xC0, frame(w, h));
  segment(out, 0xDA, {3, 1, 0, 2, 0x11, 3, 0x11, 0, 63, 0});
  for (int i = 0; i < 64; ++i) out.push_back(static_cast<uint8_t>(i * 7));
  out.push_back(0xFF);
  out.push_back(0xD9);
  return out;
}
static unsigned word(const std::vector<uint8_t>& data, size_t at) { return (data[at] << 8) | data[at + 1]; }
int main() {
  int bad = 0;
  // The driver's own rule (width * height % 8).
  std::printf("refuses 299x236 %d 1283x801 %d 300x236 %d 1280x854 %d 304x240 %d\\n", driver_refuses(299, 236),
              driver_refuses(1283, 801), driver_refuses(300, 236), driver_refuses(1280, 854), driver_refuses(304, 240));
  // A padded size is never refused, and it holds the same number of MCUs.
  for (uint32_t mcu : {8u, 16u})
    for (uint32_t w = 1; w <= 400; ++w)
      for (uint32_t h = 1; h <= 40; ++h) {
        const uint32_t pw = align_up(w, mcu), ph = align_up(h, mcu);
        if (driver_refuses(pw, ph) || (pw + mcu - 1) / mcu != (w + mcu - 1) / mcu || (ph + mcu - 1) / mcu != (h + mcu - 1) / mcu) bad = 1;
      }
  std::vector<uint8_t> data = jpeg(299, 236);
  const std::vector<uint8_t> before = data;
  const size_t at = frame_size_offset(data.data(), data.size());
  std::printf("frame header holds %ux%u\\n", word(data, at + 2), word(data, at));
  // Another size than the one read: nothing is written.
  if (declare_padded_size(data.data(), data.size(), 300, 236, 304, 240) || data != before) bad = 1;
  if (!declare_padded_size(data.data(), data.size(), 299, 236, 304, 240)) bad = 1;
  size_t changed = 0;
  for (size_t i = 0; i < data.size(); ++i) changed += data[i] != before[i];
  std::printf("declared %ux%u, %u bytes changed, same length %d\\n", word(data, at + 2), word(data, at),
              static_cast<unsigned>(changed), data.size() == before.size());
  // The thumbnail's header inside the EXIF segment stays what it was.
  std::printf("thumbnail untouched %d\\n", word(data, 2 + 18 + 4 + 12 + 1) == 120 && word(data, 2 + 18 + 4 + 12 + 3) == 160);
  // No frame header before the scan, a cut stream, no JPEG at all.
  const std::vector<uint8_t> none = jpeg(299, 236, false);
  std::vector<uint8_t> cut = before;
  cut.resize(at + 2);
  const uint8_t text[] = {'n', 'o', 'p', 'e', 0, 0, 0, 0};
  std::printf("no header %u cut %u text %u empty %u\\n", static_cast<unsigned>(frame_size_offset(none.data(), none.size())),
              static_cast<unsigned>(frame_size_offset(cut.data(), cut.size())),
              static_cast<unsigned>(frame_size_offset(text, sizeof(text))),
              static_cast<unsigned>(frame_size_offset(nullptr, 0)));
  return bad;
}
`,
});
if (header !== null) {
  assert.match(header, /refuses 299x236 1 1283x801 1 300x236 0 1280x854 0 304x240 0/);
  assert.match(header, /frame header holds 299x236/);
  assert.match(header, /declared 304x240, 2 bytes changed, same length 1/);
  assert.match(header, /thumbnail untouched 1/);
  assert.match(header, /no header 0 cut 0 text 0 empty 0/);
}
console.log('Screensaver: any JPEG size on the P4 hardware, padding cut off exactly');
