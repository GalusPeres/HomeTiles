// Large Web Admin answers leave beside the display (web_background_send.cpp):
// the loop that draws and reads the touch wrote them itself, the S3 stood still
// for 2 to 7 s when a browser opened the Web Admin after a restart (user log
// 2026-12-23: "Slow request /: 7572 ms, ... 7306 ms sending"). The real file
// runs here on threads, with sockets that take as much as a network does.
//
// Packed answers go the same way (web_gzip.h, test-web-gzip.mjs): the browser
// waited 2 to 7 s for the page on the S3. Their chunks are read here like a
// browser reads them and unpacked by zlib.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile, repoRoot} from '../../lib/admin-source.mjs';

const read = (file) => readRepoFile(file).replace(/\r\n/g, '\n');
const files = {
  'Arduino.h': `#pragma once
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
uint32_t millis();
struct String {
  std::string text;
  String() = default;
  explicit String(std::string t) : text(std::move(t)) {}
  size_t length() const { return text.size(); }
  const char* c_str() const { return text.c_str(); }
};
struct SerialShim { void printf(const char* format, ...); };
extern SerialShim Serial;
`,
  'NetworkClient.h': `#pragma once
#include <memory>
void socket_closed(int fd);
struct NetworkClient {
  std::shared_ptr<int> handle;
  NetworkClient() = default;
  explicit NetworkClient(int fd) : handle(new int(fd), [](int* p) { socket_closed(*p); delete p; }) {}
  int fd() const { return handle ? *handle : -1; }
};
`,
  'esp_heap_caps.h': `#pragma once
#include <cstddef>
#include <cstdint>
constexpr uint32_t MALLOC_CAP_INTERNAL = 1, MALLOC_CAP_SPIRAM = 2, MALLOC_CAP_8BIT = 4;
size_t heap_caps_get_free_size(uint32_t caps);
void* heap_caps_malloc(size_t bytes, uint32_t caps);
void heap_caps_free(void* memory);
`,
  'freertos/FreeRTOS.h': `#pragma once
#include <cstdint>
constexpr uint32_t portMAX_DELAY = 0xFFFFFFFFu;
constexpr int pdTRUE = 1, pdPASS = 1;
inline uint32_t pdMS_TO_TICKS(uint32_t ms) { return ms; }
`,
  'freertos/semphr.h': `#pragma once
#include <mutex>
using SemaphoreHandle_t = std::mutex*;
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new std::mutex(); }
inline void xSemaphoreTake(SemaphoreHandle_t m, uint32_t) { m->lock(); }
inline void xSemaphoreGive(SemaphoreHandle_t m) { m->unlock(); }
`,
  'freertos/task.h': `#pragma once
#include <cstdint>
struct ShimTask;
using TaskHandle_t = ShimTask*;
int xTaskCreatePinnedToCoreWithCaps(void (*run)(void*), const char*, uint32_t, void*, int, TaskHandle_t* out, int, uint32_t);
void xTaskNotifyGive(TaskHandle_t);
void ulTaskNotifyTake(int, uint32_t);
void vTaskDelay(uint32_t ticks);
`,
  'lwip/sockets.h': `#pragma once
#include <cstddef>
constexpr int MSG_DONTWAIT = 8;
int send(int fd, const void* data, size_t size, int flags);
`,
  'src/web/server/web_admin.h': '#pragma once\nvoid webAdminMarkActivity();\n',
};
const harness = String.raw`
#include "src/web/server/web_background_send.h"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>
#include "esp_heap_caps.h"
#include "freertos/task.h"

// Twenty seconds pass in one: a stalled browser is given up after ten.
static const auto g_begin = std::chrono::steady_clock::now();
uint32_t millis() { return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - g_begin).count() * 20 + 5000); }
SerialShim Serial;
void SerialShim::printf(const char* format, ...) { va_list a; va_start(a, format); std::vprintf(format, a); va_end(a); }

struct Socket { std::string got; size_t waiting = 0; bool lost = false, stalled = false, closed = false; uint32_t closed_ms = 0; };
static std::mutex g_net;
static Socket g_sockets[24];
static size_t g_most_waiting = 0, g_psram = 4u << 20;
static std::atomic<int> g_activity{0};
void webAdminMarkActivity() { ++g_activity; }
void socket_closed(int fd) { std::lock_guard<std::mutex> l(g_net); g_sockets[fd].closed = true; g_sockets[fd].closed_ms = millis(); }
static size_t waiting_now() { size_t all = 0; for (auto& s : g_sockets) all += s.waiting; return all; }
size_t heap_caps_get_free_size(uint32_t caps) {
  if (caps & MALLOC_CAP_SPIRAM) return g_psram;
  std::lock_guard<std::mutex> l(g_net);
  return 60000 - waiting_now();
}
int send(int fd, const void* data, size_t size, int) {
  std::lock_guard<std::mutex> l(g_net);
  Socket& s = g_sockets[fd];
  if (s.closed) std::abort();
  if (s.lost) { errno = ECONNRESET; return -1; }
  const size_t room = 65535 - s.waiting, take = size < room ? size : room;
  if (s.stalled || !take) { errno = EAGAIN; return -1; }
  s.got.append(static_cast<const char*>(data), take);
  s.waiting += take;
  if (waiting_now() > g_most_waiting) g_most_waiting = waiting_now();
  return static_cast<int>(take);
}
struct ShimTask { std::mutex m; std::condition_variable cv; bool given = false; };
static ShimTask g_shim;
int xTaskCreatePinnedToCoreWithCaps(void (*run)(void*), const char*, uint32_t, void* arg, int, TaskHandle_t* out, int, uint32_t) {
  *out = &g_shim;
  std::thread(run, arg).detach();
  return 1;
}
void xTaskNotifyGive(TaskHandle_t t) { { std::lock_guard<std::mutex> l(t->m); t->given = true; } t->cv.notify_one(); }
void ulTaskNotifyTake(int, uint32_t) { std::unique_lock<std::mutex> l(g_shim.m); g_shim.cv.wait(l, [] { return g_shim.given; }); g_shim.given = false; }
// Sleeping would last until the host's next timer tick, 15 ms on Windows.
void vTaskDelay(uint32_t ticks) { const uint32_t from = millis(); while (millis() - from < ticks) std::this_thread::yield(); }

static std::atomic<int> g_blocks{0};
static bool g_no_block = false;
void* heap_caps_malloc(size_t bytes, uint32_t caps) {
  if (g_no_block || !(caps & MALLOC_CAP_SPIRAM)) return nullptr;
  ++g_blocks;
  return std::malloc(bytes);
}
void heap_caps_free(void* memory) { if (memory) --g_blocks; std::free(memory); }

// Like the Web Admin's page: the same fields again and again with other names.
static std::string html(int fd, size_t size) {
  std::string t;
  for (unsigned i = 0; t.size() < size; ++i) {
    char row[160];
    std::snprintf(row, sizeof(row), "<label for=\"folder%u_tile_%d\">Entity %u</label><input id=\"folder%u_tile_%d\" value=\"%u\">\n", i / 40, fd, i, i / 40, fd, i * 2654435761u);
    t += row;
  }
  t.resize(size);
  return t;
}
static void begin_packed(int fd, size_t size, bool chunked) {
  NetworkClient server(fd);
  String body(html(fd, size));
  if (!web_background_send::take_packed(std::move(body))) { std::printf("FAILED packed %d\n", fd); std::fflush(stdout); std::_Exit(1); }
  // The head goes out in between, by the loop.
  web_background_send::go_packed(server, chunked);
}
static void keep(int fd, size_t size) {
  char name[512];
  std::snprintf(name, sizeof(name), "%s/%d", WORK, fd);
  FILE* f = std::fopen(name, "wb");
  std::fwrite(g_sockets[fd].got.data(), 1, g_sockets[fd].got.size(), f);
  std::fclose(f);
  std::snprintf(name, sizeof(name), "%s/%d.text", WORK, fd);
  f = std::fopen(name, "wb");
  const std::string text = html(fd, size);
  std::fwrite(text.data(), 1, text.size(), f);
  std::fclose(f);
}

static std::string page(int fd, size_t size) { std::string t(size, ' '); for (size_t i = 0; i < size; ++i) t[i] = static_cast<char>('a' + (i * 7 + i / 4096 + static_cast<size_t>(fd)) % 26); return t; }
static bool until(bool (*done)(), int ms) { for (int i = 0; i < ms; ++i) { if (done()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(1)); } return done(); }
#define CHECK(x) do { if (!(x)) { std::printf("FAILED %s\n", #x); std::fflush(stdout); std::_Exit(1); } } while (0)
static bool begin(int fd, size_t size) {
  String body(page(fd, size));
  // The server's own copy goes when the handler returns.
  NetworkClient server(fd);
  const bool taken = web_background_send::start(server, std::move(body));
  if (!taken) CHECK(body.length() == size);  // Still the caller's to write.
  return taken;
}

int main() {
  // The network, slow like the S3's: 100 KB a second, the connections in turns.
  std::thread([] {
    uint32_t last = millis();
    for (;;) {
      std::this_thread::sleep_for(std::chrono::microseconds(100));
      const uint32_t now = millis();
      size_t takes = (now - last) * 100;
      last = now;
      std::lock_guard<std::mutex> l(g_net);
      for (auto& s : g_sockets) { const size_t n = s.waiting < takes ? s.waiting : takes; s.waiting -= n; takes -= n; }
    }
  }).detach();
  {  // Four at once in turns, a fifth stays with the loop.
    // The short one has to wait until the fifth was refused.
    g_sockets[2].stalled = g_sockets[3].stalled = true;
    const uint32_t began_ms = millis();
    CHECK(begin(0, 600000)); CHECK(begin(1, 240000)); CHECK(begin(2, 5000)); CHECK(begin(3, 240000));
    CHECK(!begin(4, 9000));
    { std::lock_guard<std::mutex> l(g_net); g_sockets[2].stalled = false; }
    CHECK(until([] { std::lock_guard<std::mutex> l(g_net); return g_sockets[0].closed && g_sockets[1].closed && g_sockets[2].closed; }, 4000));
    CHECK(g_sockets[0].got == page(0, 600000)); CHECK(g_sockets[1].got == page(1, 240000)); CHECK(g_sockets[2].got == page(2, 5000));
    // All of them together held a bounded part of the internal RAM.
    CHECK(g_most_waiting <= web_background_send::kInFlightBytes + web_background_send::kPieceBytes);
    CHECK(g_most_waiting >= web_background_send::kInFlightBytes / 2);  // The network was slower.
    CHECK(g_activity > 10);
    // A browser that takes nothing is given up, its place is free again.
    CHECK(until([] { std::lock_guard<std::mutex> l(g_net); return g_sockets[3].closed; }, 4000));
    CHECK(g_sockets[3].got.empty() && g_sockets[3].closed_ms - began_ms >= web_background_send::kStalledMs - 1);
  }
  {  // A file in flash; a connection that breaks; too little PSRAM.
    static const std::string flash = page(5, 100000);
    NetworkClient server(5);
    CHECK(web_background_send::start(server, reinterpret_cast<const uint8_t*>(flash.data()), flash.size()));
    server = NetworkClient();
    g_sockets[6].lost = true;
    CHECK(begin(6, 50000));
    CHECK(until([] { std::lock_guard<std::mutex> l(g_net); return g_sockets[5].closed && g_sockets[6].closed; }, 4000));
    CHECK(g_sockets[5].got == flash);
    g_psram = 900000;
    CHECK(!begin(7, 50000));
    g_psram = 4u << 20;
    CHECK(!web_background_send::start(NetworkClient(), String(page(7, 50000))));
  }
  {  // The server stops: every connection closes, a later start works again.
    g_sockets[8].stalled = g_sockets[9].stalled = true;
    CHECK(begin(8, 50000)); CHECK(begin(9, 50000));
    web_background_send::stop();
    CHECK(until([] { std::lock_guard<std::mutex> l(g_net); return g_sockets[8].closed && g_sockets[9].closed; }, 1000));
    CHECK(until([] { return begin(10, 30000); }, 1000));
    CHECK(until([] { std::lock_guard<std::mutex> l(g_net); return g_sockets[10].closed; }, 4000));
    CHECK(g_sockets[10].got == page(10, 30000));
  }
  {  // Packed: beside an unpacked one, to HTTP/1.1 and 1.0; tiny ones as well.
    g_sockets[14].stalled = true;
    begin_packed(11, 600000, true);
    begin_packed(12, 240000, false);
    CHECK(begin(13, 60000));
    begin_packed(14, 1, true);
    String body(html(15, 20000));
    CHECK(!web_background_send::take_packed(std::move(body)) && body.length() == 20000);  // All places taken.
    { std::lock_guard<std::mutex> l(g_net); g_sockets[14].stalled = false; }
    CHECK(until([] { std::lock_guard<std::mutex> l(g_net); return g_sockets[11].closed && g_sockets[12].closed && g_sockets[13].closed && g_sockets[14].closed; }, 4000));
    CHECK(g_sockets[13].got == page(13, 60000));
    keep(11, 600000); keep(12, 240000); keep(14, 1);
    // Broken off, stalled, stopped: the connection closes, nothing stays behind.
    g_sockets[16].lost = true;
    g_sockets[17].stalled = true;
    begin_packed(16, 300000, true);
    begin_packed(17, 300000, true);
    CHECK(until([] { std::lock_guard<std::mutex> l(g_net); return g_sockets[16].closed && g_sockets[17].closed; }, 4000));
    g_sockets[18].stalled = true;
    begin_packed(18, 300000, true);
    web_background_send::stop();
    CHECK(until([] { std::lock_guard<std::mutex> l(g_net); return g_sockets[18].closed; }, 1000));
    CHECK(until([] { return g_blocks == 0; }, 1000));
    // No memory, no body, a connection that is gone before the head was out.
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    g_no_block = true;
    CHECK(!web_background_send::take_packed(std::move(body)) && body.length() == 20000);
    g_no_block = false;
    CHECK(!web_background_send::take_packed(String()));
    CHECK(web_background_send::take_packed(std::move(body)));
    CHECK(!web_background_send::take_packed(String(html(15, 20000))));  // One at a time.
    web_background_send::go_packed(NetworkClient(), true);
    CHECK(g_blocks == 0);
    begin_packed(19, 90000, true);  // And on it goes.
    CHECK(until([] { std::lock_guard<std::mutex> l(g_net); return g_sockets[19].closed; }, 4000));
    keep(19, 90000);
    CHECK(until([] { return g_blocks == 0; }, 1000));
  }
  {  // The rules by themselves.
    using namespace web_background_send;
    Pace pace;
    pace.begin(50000, 100);
    CHECK(!pace.waits(50000 - kInFlightBytes, 100) && pace.waits(50000 - kInFlightBytes - 1, 1099));
    // Nothing drained for a second: something else took the RAM, go on from there.
    CHECK(!pace.waits(25000, 1100) && pace.free_at_start == 25000);
    CHECK(pace.waits(kInternalLeftBytes - 1, 99999));
    Progress p;
    p.size = 10000;
    CHECK(moved(p, 4096, 5) == Step::Moved && next_piece(p) == 4096 && moved(p, 5000, 6) == Step::Moved && next_piece(p) == 904);
    // Full from here on; the time it waited for other answers does not count.
    CHECK(moved(p, 0, 90000) == Step::Full && moved(p, 0, 99990) == Step::Full && moved(p, 0, 100010) == Step::Lost);
    CHECK(moved(p, 904, 100011) == Step::Done && moved(p, -1, 1) == Step::Lost);
  }
  std::printf("all answers complete\n");
  std::fflush(stdout);
  std::_Exit(0);
}
`;
// The packed answers as they arrived, for zlib.
const folder = path.join(repoRoot, 'build', 'tests');
fs.mkdirSync(folder, {recursive: true});
const work = fs.mkdtempSync(path.join(folder, 'web-send-'));
const out = compileAndRun({label: 'web background send', harness: `#define WORK ${JSON.stringify(work.replaceAll('\\', '/'))}\n${harness}`, files,
  sources: ['src/web/server/web_background_send.cpp']});
// HTTP/1.1's chunks; nothing may follow the empty one that ends them.
const joined = answer => {
  const parts = [];
  for (let at = 0;;) {
    const end = answer.indexOf('\r\n', at, 'latin1');
    const head = answer.toString('latin1', at, end);
    assert.match(head, /^[0-9a-f]{1,4}$/);
    const length = parseInt(head, 16);
    const from = end + 2;
    assert.equal(answer.toString('latin1', from + length, from + length + 2), '\r\n', 'a chunk ends with a line end');
    if (!length) { assert.equal(from + 2, answer.length, 'the end is the end'); return Buffer.concat(parts); }
    parts.push(answer.subarray(from, from + length));
    at = from + length + 2;
  }
};
try {
if (out !== null) {
  for (const [fd, chunked] of [[11, true], [12, false], [14, true], [19, true]]) {
    const answer = fs.readFileSync(path.join(work, String(fd))), text = fs.readFileSync(path.join(work, `${fd}.text`));
    const file = chunked ? joined(answer) : answer;
    assert.ok(zlib.gunzipSync(file).equals(text), `answer ${fd} came back different`);
    if (text.length > 1000) assert.ok(answer.length < text.length / 3, `${fd}: ${text.length} -> ${answer.length}`);
  }
  assert.match(out, /Sent 585 KB as \d+ KB beside the display/);
  assert.match(out, /Packed answer ended after 0 bytes: the connection is gone/);
  assert.match(out, /all answers complete/);
  assert.equal((out.match(/Answer ended after 0 of 240000 bytes: the connection is gone/g) || []).length, 1, out);
  assert.equal((out.match(/the server stopped/g) || []).length, 3, out);
}
} finally {
  assert.ok(path.resolve(work).startsWith(path.resolve(folder) + path.sep));
  fs.rmSync(work, {recursive: true, force: true});
}

// Who sends that way: the page, the folders, the large lists and the files.
const utils = read('src/web/server/web_admin_utils.cpp');
assert.match(utils, /void sendBesideDisplay\([^)]*String&& body\) \{\s*if \(body\.length\(\) <= kWebSendPieceBytes\) \{\s*server\.send\(code, content_type, body\);\s*return;\s*\}\s*(?:\/\/[^\n]*\s*)*const bool packs = body\.length\(\) >= kPackFromBytes && strncmp\(content_type, "image\/", 6\) != 0 &&\s*server\.client\(\)\.fd\(\) >= 0 && wantsPacked\(server\);\s*if \(packs && web_background_send::take_packed\(std::move\(body\)\)\) \{\s*server\.sendHeader\("Content-Encoding", "gzip"\);\s*server\.setContentLength\(CONTENT_LENGTH_UNKNOWN\);\s*server\.send\(code, content_type, ""\);\s*web_background_send::go_packed\(server\.client\(\), ChunkedAnswer::takeOver\(server\)\);\s*return;\s*\}\s*sendHead\(server, code, content_type, body\.length\(\)\);\s*if \(web_background_send::start\(server\.client\(\), std::move\(body\)\)\) return;\s*sendPieces\(/,
  'the head by the loop, the body beside it, or by the loop as before');
// Only for who asks for it, with a way out; the WebServer keeps the header.
assert.match(utils, /return server\.header\("Accept-Encoding"\)\.indexOf\("gzip"\) >= 0 && !server\.hasArg\("nogzip"\);/);
const admin = read('src/web/server/web_admin.cpp');
assert.match(admin, /request_headers\[\] = \{[^}]*"Accept-Encoding",/);
assert.match(admin, /sendBesideDisplay\(server, 200, "text\/html; charset=utf-8", getAdminPage\(\)\);/);
assert.match(admin, /server\.stop\(\);\s*web_background_send::stop\(\);/);
const tiles = read('src/web/server/handlers/web_admin_tiles.cpp');
assert.ok(!tiles.includes('sendChunkedResponse(') && (tiles.match(/sendBesideDisplay\(/g) || []).length >= 9, 'every large answer of the tiles');
for (const file of ['src/web/server/assets/web_admin_assets.cpp', 'src/web/server/assets/web_admin_fonts.cpp']) assert.match(read(file), /sendFlashBesideDisplay\(server, /, file);
// The setup page's server ends with a restart: its answers stay in the loop.
assert.ok(!read('src/web/setup/web_config.cpp').includes('BesideDisplay('));
console.log('web background send: four answers at once, bounded RAM, stalled and broken connections end');
