// A screenshot needs no microSD card and looks the same on every chip.
//
// The S3 gave its JPEG encoder quality 7, taken for the camera sensors' scale
// where lower is better; the encoder's goes from 1 to 100 and higher is better,
// so every screenshot of an S3 panel was all blocks (user 2026-12-27). Its
// one-call form also cuts a JPEG at 128 KB without a word. Here the real S3
// code runs against an encoder that notes what it is told.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';

import {repoRoot} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const read = file => fs.readFileSync(path.join(repoRoot, file), 'utf8').replace(/\r\n/g, '\n');
const source = read('src/core/diagnostics/ui_screenshot.cpp');

// --- No card on the way --------------------------------------------------------
const handlers = read('src/web/server/handlers/web_admin_diagnostics.cpp');
const handler = handlers.slice(handlers.indexOf('void WebAdminServer::handleCreateScreenshot()'), handlers.indexOf('// ========== Crash diagnostics'));
assert.match(handler, /ui_screenshot::take\(picture, error\)[^]*sendBesideDisplay\(server, 200, "image\/jpeg", std::move\(body\)\)/, 'the answer is the picture itself');
for (const [name, code] of [['ui_screenshot.cpp', source], ['its handler', handler]]) {
  assert.doesNotMatch(code, /sdFS|sdReady|SD_MMC|FILE_WRITE/, `${name} touches no microSD card`);
}
assert.doesNotMatch(read('src/web/server/web_admin.cpp'), /screenshot\/download/, 'one request, nothing kept in between');
assert.doesNotMatch(read('src/core/i18n/i18n.cpp'), /ui_screenshot/, 'no text speaks of a file on the card');
const page = read('src/web/admin/settings/diagnostics.js');
assert.match(page, /fetch\('\/api\/screenshot', \{ method: 'POST' \}\);\s*if \(!res\.ok\)[^]*await res\.blob\(\)/, 'the page saves the answer');
// A JPEG packed again as gzip would only cost time.
assert.match(read('src/web/server/web_admin_utils.cpp'), /strncmp\(content_type, "image\/", 6\) != 0 && wantsPacked\(server\)/);

// --- One quality ---------------------------------------------------------------
const quality = [...source.matchAll(/kJpegQuality = (\d+);/g)].map(m => Number(m[1]));
assert.equal(quality.length, 1, 'one number for all chips');
assert.ok(quality[0] >= 85 && quality[0] <= 95, `quality ${quality[0]} of 100`);
assert.match(source, /encode_cfg\.image_quality = kJpegQuality;/);

// --- The S3's way, run ---------------------------------------------------------
const from = source.indexOf('constexpr uint32_t kJpegQuality'), to = source.indexOf('\n#else\n', from);
assert.ok(from > 0 && to > from, 'the S3 branch');
const told = compileAndRun({label: 'S3 screenshot', harness: `
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "src/core/diagnostics/ui_screenshot.h"
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define HOMETILES_GUITION_S3_DIAGNOSTICS_ACTIVE 0
static size_t g_most = SIZE_MAX, g_kept = 0;
void* heap_caps_realloc(void* old, size_t size, int) { g_kept = size; return size > g_most ? nullptr : realloc(old, size); }
enum pixformat_t { PIXFORMAT_RGB565 };
enum chroma_t { CHROMA_444 = 1, CHROMA_422, CHROMA_420 };
typedef size_t (*jpg_out_cb)(void*, size_t, const void*, size_t);
static bool g_big = true; static int g_chroma = 3, g_quality = 0; static size_t g_length = 0;
void jpgSetRgb565BE(bool on) { g_big = on; }
void jpgSetChroma(chroma_t c) { g_chroma = c; }
// Like the library: 512 bytes at a time, an empty call at the end.
bool fmt2jpg_cb(uint8_t*, size_t, uint16_t, uint16_t, pixformat_t, uint8_t quality, jpg_out_cb out, void* arg) {
  g_quality = quality;
  size_t at = 0;
  while (at < g_length) {
    uint8_t piece[512]; const size_t n = std::min<size_t>(512, g_length - at);
    for (size_t i = 0; i < n; ++i) piece[i] = uint8_t((at + i) * 31 >> 3);
    at += out(arg, at, piece, n) ? n : n;
  }
  out(arg, at, nullptr, 0);
  return true;
}
namespace ui_screenshot {
void Picture::reset() { free(data_); data_ = nullptr; size_ = 0; }
void Picture::own(uint8_t* data, size_t size) { reset(); data_ = data; size_ = size; }
namespace {
${source.slice(from, to).replace('#if defined(CONFIG_IDF_TARGET_ESP32S3)\n', '')}
}
}
int main() {
  using namespace ui_screenshot;
  uint8_t pixels[8] = {};
  for (size_t length : {size_t(700), size_t(64 * 1024), size_t(300 * 1024 + 7)}) {
    Picture picture; const char* error = ""; g_length = length;
    assert(encode(pixels, sizeof(pixels), 2, 2, picture, error));
    assert(picture.size() == length);
    for (size_t i = 0; i < length; ++i) assert(picture.data()[i] == uint8_t(i * 31 >> 3));
  }
  assert(!g_big && g_chroma == CHROMA_444);
  // No room: no half picture.
  { Picture picture; const char* error = ""; g_most = 100 * 1024; g_length = 300 * 1024;
    assert(!encode(pixels, sizeof(pixels), 2, 2, picture, error) && picture.size() == 0 && *error); }
  { Picture picture; const char* error = ""; g_length = 0; assert(!encode(pixels, sizeof(pixels), 2, 2, picture, error)); }
  printf("%d", g_quality);
}
`});
if (told === null) process.exit(0);
assert.equal(Number(told), quality[0], 'the S3 encodes as finely as the P4 boards');
console.log('PASS: screenshots need no card, the S3 encodes them as finely as the P4 boards and cuts nothing');
