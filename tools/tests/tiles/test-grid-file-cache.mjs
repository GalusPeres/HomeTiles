// The packed tile files are kept in PSRAM once read or written
// (src/tiles/config/grid_file_cache.*). Finding one in LittleFS took 55-75 ms
// on the Guition S3 and 17-25 ms on the V2 (logs 2026-12-23), and each folder
// the panel prepares ahead paid it in one piece in the UI loop. The real
// read, write, recovery and replace functions run here on a file system that
// counts its lookups: the second read needs none, a save is seen at once, a
// failed save leaves the old content, a deleted folder's copy is gone, and a
// read that a save overtakes is never kept.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';
import {storedFileOverFs} from '../../lib/stored-file.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const source = readRepoFile('src/tiles/config/tile_config.cpp').replace(/\r\n?/g, '\n');
const functions = cppFunctionDefinitions(source);
const fn = name => {
  const found = functions.find(f => f.name === name);
  assert.ok(found, name);
  return found.source;
};

// Every place that changes a folder's file stands inside a Write.
assert.match(fn('writeGridSd'), /grid_file_cache::Write change\(folder_id\);[\s\S]*removeIfThere\(tmpPath\);[\s\S]*replaceFileWithPreparedTmp[\s\S]*change\.written\(/);
const removals = [...source.matchAll(/removeIfThere\(grid_path\);/g)];
assert.equal(removals.length, 1, 'one place deletes a folder');
assert.match(source.slice(removals[0].index - 220, removals[0].index), /grid_file_cache::Write change\(id\);/);
// The no-op check of an S3 save compares with the file itself.
assert.ok(!fn('packedGridMatchesStored').includes('grid_file_cache'));

const harness = String.raw`
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <esp_heap_caps.h>
#include "src/tiles/config/grid_file_cache.h"
#include "src/tiles/config/grid_slots.h"
#include "src/tiles/config/page_texts.h"
class String : public std::string {
 public:
  using std::string::string;
  String() = default;
  String(const std::string& s) : std::string(s) {}
};
std::map<String, std::vector<uint8_t>> files;
std::set<String> folders{"/_tile_grids"};
bool ready = true, fail_write = false, fail_rename = false;
int lookups = 0;
std::function<void()> between_open_and_read;
constexpr int FILE_READ = 0, FILE_WRITE = 1;
struct File {
  String path;
  bool valid = false;
  explicit operator bool() const { return valid; }
  bool isDirectory() const { return false; }
  size_t size() const { return files[path].size(); }
  size_t read(uint8_t* out, size_t bytes) {
    const std::vector<uint8_t> held = files[path];
    if (between_open_and_read) {
      auto run = between_open_and_read;
      between_open_and_read = nullptr;
      run();
    }
    bytes = std::min(bytes, held.size());
    memcpy(out, held.data(), bytes);
    return bytes;
  }
  size_t write(const uint8_t* data, size_t bytes) {
    if (fail_write) bytes /= 2;
    files[path].insert(files[path].end(), data, data + bytes);
    return bytes;
  }
  void flush() {}
  void close() {}
};
struct FS {
  bool exists(const String& p) { ++lookups; return files.count(p) || folders.count(p); }
  bool mkdir(const String& p) { folders.insert(p); return true; }
  bool remove(const String& p) { ++lookups; return files.erase(p) > 0; }
  bool rename(const String& a, const String& b) {
    ++lookups;
    if (fail_rename || !files.count(a)) return false;
    files[b] = files[a];
    files.erase(a);
    return true;
  }
  File open(const String& p, int mode) {
    ++lookups;
    if (mode == FILE_WRITE) files[p].clear();
    return File{p, files.count(p) > 0};
  }
} filesystem;
namespace Device { FS& storageFS() { return filesystem; } }
using Device::storageFS;
bool storageReady() { return ready; }
void yield() {}
struct SerialPort {
  template <typename... A> void printf(const char*, A...) {}
} Serial;
const char* kTileGridDir = "/_tile_grids";
constexpr size_t QUARTERS_PER_GRID = 8, LEGACY_QUARTERS_PER_GRID = 4;
struct PackedQuarterGridV7 {
  uint8_t version, quarter_index, reserved[2];
  uint8_t tiles[960];
};
// What the end of a page's file says is test-page-texts.mjs.
static void keepPageTexts(uint16_t, bool, page_texts::Texts&&, bool = false) {}
` + storedFileOverFs + ['removeIfThere', 'dirReady', 'tmpPathFor', 'backupPathFor', 'ensureTileGridDir', 'replaceFileWithPreparedTmp', 'promoteRecoveryFile',
  'tileGridFile', 'writeGridSd', 'readPackedGridFileV7', 'readGridFilesSd', 'readGridSd'].map(fn).join('\n') + String.raw`
using Grid = std::vector<PackedQuarterGridV7>;
Grid grid(uint8_t mark) {
  Grid g(QUARTERS_PER_GRID);
  for (size_t q = 0; q < g.size(); ++q) {
    memset(&g[q], mark, sizeof(g[q]));
    g[q].version = 7;
    g[q].quarter_index = static_cast<uint8_t>(q);
  }
  return g;
}
bool same(const Grid& a, const Grid& b) { return memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0; }
bool save(uint16_t id, const Grid& g) { return writeGridSd(id, g.data(), g.size(), {}); }
bool load(uint16_t id, Grid& g) { g = Grid(QUARTERS_PER_GRID); return readGridSd(id, g.data(), g.size()); }
void put_file(uint16_t id, const Grid& g, const char* ending = "") {
  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(g.data());
  files[String(tileGridFile(id) + ending)].assign(bytes, bytes + g.size() * sizeof(g[0]));
}
int main() {
  Grid got;
  // A file from before: read once, then without a single lookup.
  put_file(3, grid(0x11));
  assert(load(3, got) && same(got, grid(0x11)));
  assert(lookups > 0);
  lookups = 0;
  for (int i = 0; i < 5; ++i) assert(load(3, got) && same(got, grid(0x11)));
  assert(lookups == 0);

  // A save is what the next read finds, in the copy and in the file.
  assert(save(3, grid(0x22)));
  lookups = 0;
  assert(load(3, got) && same(got, grid(0x22)) && lookups == 0);
  assert(files.at(tileGridFile(3)).at(100) == 0x22);

  // A save that fails, short or at the rename, leaves the old content.
  fail_write = true;
  assert(!save(3, grid(0x33)));
  fail_write = false;
  assert(load(3, got) && same(got, grid(0x22)));
  fail_rename = true;
  assert(!save(3, grid(0x33)));
  fail_rename = false;
  assert(load(3, got) && same(got, grid(0x22)));

  // A copy left behind by a power cut is taken over once and then kept.
  put_file(4, grid(0x44));
  put_file(4, grid(0x45), ".tmp");
  assert(load(4, got) && same(got, grid(0x45)));
  assert(!files.count(tmpPathFor(tileGridFile(4))));
  lookups = 0;
  assert(load(4, got) && same(got, grid(0x45)) && lookups == 0);

  // A short file from before the storage entries reads as before.
  put_file(5, grid(0x55));
  files[tileGridFile(5)].resize(LEGACY_QUARTERS_PER_GRID * sizeof(PackedQuarterGridV7));
  Grid first, second;
  assert(load(5, first) && load(5, second) && same(first, second));
  assert(first[3].tiles[0] == 0x55 && first[4].tiles[0] == 0 && first[4].quarter_index == 4);

  // No file, no copy: a new folder stays without tiles until it is saved.
  assert(!load(6, got) && !load(6, got));
  assert(save(6, grid(0x66)) && load(6, got) && same(got, grid(0x66)));

  // A deleted folder's copy goes with it: its number may come back.
  {
    grid_file_cache::Write change(6);
    files.erase(tileGridFile(6));
  }
  assert(!load(6, got));

  // A save on another task overtakes a read that has the old file open: the
  // read still gets what it opened, but the next one must see the save.
  put_file(7, grid(0x70));
  between_open_and_read = [] { assert(save(7, grid(0x71))); };
  assert(load(7, got) && same(got, grid(0x70)));
  assert(load(7, got) && same(got, grid(0x71)));

  // No storage, no answer, copy or not.
  ready = false;
  assert(!load(7, got));
  ready = true;

  // More folders than places: every one still reads right, the copies stay
  // bounded, and the folder in use keeps its copy.
  for (uint16_t id = 100; id < 100 + 3 * grid_file_cache::kMaxFolders; ++id) {
    put_file(id, grid(static_cast<uint8_t>(id)));
    assert(load(id, got) && same(got, grid(static_cast<uint8_t>(id))));
    lookups = 0;
    assert(load(7, got) && same(got, grid(0x71)));
    assert(lookups == 0);
  }
  assert(copies == static_cast<int>(grid_file_cache::kMaxFolders));
  // Those read last are the ones kept.
  lookups = 0;
  for (uint16_t i = 1; i < grid_file_cache::kMaxFolders; ++i) {
    const uint16_t id = static_cast<uint16_t>(100 + 3 * grid_file_cache::kMaxFolders - i);
    assert(load(id, got) && same(got, grid(static_cast<uint8_t>(id))));
  }
  assert(lookups == 0);

  // Without PSRAM the files are read as before.
  no_psram = true;
  assert(save(200, grid(0x7A)));
  lookups = 0;
  assert(load(200, got) && same(got, grid(0x7A)) && lookups > 0);
  assert(load(200, got) && same(got, grid(0x7A)));
  // Deleted by hand: no copy answers for a file that is gone, and a read
  // under way at that moment is not kept.
  files.erase(tileGridFile(200));
  const uint32_t before = grid_file_cache::changes();
  grid_file_cache::clear();
  assert(copies == 0 && !load(200, got));
  grid_file_cache::keep_read(200, got.data(), got.size() * sizeof(got[0]), before);
  assert(copies == 0 && !load(200, got));
  // Little PSRAM free (the S3's 8 MB): the pages are read, no copy is added.
  no_psram = false;
  total_psram = 8u << 20;
  free_psram = 2700u << 10;
  put_file(201, grid(0x51));
  for (int i = 0; i < 2; ++i) {
    lookups = 0;
    assert(load(201, got) && same(got, grid(0x51)) && lookups > 0 && copies == 0);
  }
  // With room it is, and stays when the room is gone again; a save keeps it new.
  free_psram = 3000u << 10;
  assert(load(201, got) && copies == 1);
  free_psram = 2700u << 10;
  assert(save(201, grid(0x52)));
  lookups = 0;
  assert(load(201, got) && same(got, grid(0x52)) && copies <= 1);
  // Every place taken: the oldest copy makes room for the new one.
  free_psram = 9u << 20;
  for (uint16_t id = 300; id < 300 + grid_file_cache::kMaxFolders; ++id) {
    put_file(id, grid(0x60));
    assert(load(id, got));
  }
  assert(copies == static_cast<int>(grid_file_cache::kMaxFolders));
  free_psram = 1u << 20;
  put_file(400, grid(0x61));
  assert(load(400, got) && copies == static_cast<int>(grid_file_cache::kMaxFolders));
  lookups = 0;
  assert(load(400, got) && same(got, grid(0x61)) && lookups == 0);
  std::cout << "ok\n";
}
`;

const files = {
  'esp_heap_caps.h': String.raw`#pragma once
#include <cstdlib>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
inline bool no_psram = false;
inline int copies = 0;
inline size_t total_psram = 32u << 20, free_psram = 9u << 20;
inline size_t heap_caps_get_total_size(int) { return total_psram; }
inline size_t heap_caps_get_free_size(int) { return free_psram; }
inline void* heap_caps_malloc(size_t bytes, int) {
  if (no_psram) return nullptr;
  ++copies;
  return std::malloc(bytes);
}
inline void heap_caps_free(void* p) { if (p) --copies; std::free(p); }
`,
  'freertos/FreeRTOS.h': '#pragma once\n#define portMAX_DELAY 0\n',
  'freertos/semphr.h': String.raw`#pragma once
#include <cassert>
using SemaphoreHandle_t = int*;
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new int(0); }
inline void xSemaphoreTake(SemaphoreHandle_t lock, int) { assert(!*lock); *lock = 1; }
inline void xSemaphoreGive(SemaphoreHandle_t lock) { assert(*lock); *lock = 0; }
`,
};
const out = compileAndRun({
  label: 'Folder file copies',
  harness,
  files,
  sources: ['src/tiles/config/grid_file_cache.cpp'],
});
if (out !== null) {
  assert.equal(out.trim(), 'ok');
  console.log('Folder files: read once, saves seen at once, failures and overtaken reads never kept');
}
