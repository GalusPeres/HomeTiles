// Long titles and entity ids, colors, weather sensors, power flow nodes and
// picture addresses lie at the end of the page's own file (page_texts.h). They
// were a file each, and on the Guition S3 every one cost a save half a second:
// 19 s for a page of 18 tiles with colors (measured 2026-12-27). The real
// functions run on a file system in memory: the update from the old files, one
// file written however many texts change, the way back to an older firmware and
// forth again, damaged and cut off files, a save that overtakes a read.
import assert from 'node:assert/strict';
import {readRepoFile} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';
import {readTextFileOverFs, storedFileOverFs} from '../../lib/stored-file.mjs';

const source = readRepoFile('src/tiles/config/tile_config.cpp').replace(/\r\n?/g, '\n');
const functions = cppFunctionDefinitions(source);
const fn = name => {
  const found = functions.filter(f => f.name === name);
  assert.ok(found.length, name);
  return found.map(f => f.source).join('\n');
};
const slice = (from, to) => {
  const at = source.indexOf(from);
  assert.ok(at >= 0, from);
  return source.slice(at, source.indexOf(to, at) + to.length);
};

// A save writes one file, and says what it holds only once it is in place.
const save = fn('TileConfig::saveGridInPlace');
assert.doesNotMatch(save, /write\w+Sd\((?!folder_id, packed)/, 'no file of its own for a text');
assert.equal([...save.matchAll(/writeGridSd\(/g)].length, 1);
const order = ['collectPageTexts(working, texts)', 'page_texts::pack(texts, end)', 'packedGridMatchesStored(folder_id, packed, QUARTERS_PER_GRID, end)',
  'writeGridSd(folder_id, packed, QUARTERS_PER_GRID, end)', 'keepPageTexts(folder_id, true, std::move(texts));'].map(text => save.indexOf(text));
assert.ok(order.every((at, i) => at > 0 && (!i || at > order[i - 1])), order.join());
assert.match(fn('TileConfig::filesDeletedByHand'), /grid_file_cache::clear\(\);\s*forgetPageTexts\(\);/);
assert.match(fn('TileConfig::deleteFolder'), /removeIfThere\(grid_path\);\s*\}\s*forgetPageTexts\(id\);/);

const out = compileAndRun({
  label: 'Texts in the page file',
  sources: ['src/tiles/config/grid_file_cache.cpp'],
  files: {
    'esp_heap_caps.h': `#pragma once
#include <cstdlib>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
inline size_t heap_caps_get_total_size(int) { return 32u << 20; }
inline size_t heap_caps_get_free_size(int) { return 9u << 20; }
inline void* heap_caps_malloc(size_t bytes, int) { return std::malloc(bytes); }
inline void heap_caps_free(void* p) { std::free(p); }
`,
    'freertos/FreeRTOS.h': '#pragma once\n#define portMAX_DELAY 0\n',
    'freertos/semphr.h': `#pragma once
#include <cassert>
using SemaphoreHandle_t = int*;
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new int(0); }
inline void xSemaphoreTake(SemaphoreHandle_t lock, int) { assert(!*lock); *lock = 1; }
inline void xSemaphoreGive(SemaphoreHandle_t lock) { assert(*lock); *lock = 0; }
`,
  },
  harness: String.raw`
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "src/tiles/config/grid_file_cache.h"
#include "src/tiles/config/grid_slots.h"
#include "src/tiles/config/page_texts.h"
using std::min;
class String : public std::string {
 public:
  using std::string::string;
  using std::string::operator=;
  String() = default;
  String(const std::string& s) : std::string(s) {}
  bool startsWith(const String& s) const { return rfind(s, 0) == 0; }
  void trim() {}
};
std::map<String, String> files;
std::set<String> directories{"/_tile_grids", "/_tile_links", "/_tile_entities", "/_tile_titles", "/_tile_icon_colors",
                              "/_tile_weather_sensors", "/_tile_flow_entities"};
int written = 0;
size_t room = static_cast<size_t>(-1);
std::function<void()> between_open_and_read;
constexpr int FILE_READ = 0, FILE_WRITE = 1;
struct File {
  String path;
  std::vector<String> entries;
  size_t cursor = 0;
  bool valid = false, dir = false, writes = false;
  String text;
  explicit operator bool() const { return valid; }
  bool isDirectory() const { return dir; }
  String getNextFileName(bool* is_dir) { *is_dir = false; return cursor < entries.size() ? entries[cursor++] : String(); }
  size_t size() const { return files[path].size(); }
  String readString() { return files[path]; }
  size_t read(uint8_t* to, size_t bytes) {
    if (!cursor) text = files[path];  // An open file keeps what it was.
    if (between_open_and_read) { auto run = between_open_and_read; between_open_and_read = nullptr; run(); }
    bytes = std::min(bytes, text.size() - std::min(text.size(), cursor));
    memcpy(to, text.data() + cursor, bytes);
    cursor += bytes;
    return bytes;
  }
  size_t print(const String& s) { return write(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }
  size_t write(const uint8_t* data, size_t bytes) {
    bytes = std::min(bytes, room - std::min(room, text.size()));
    text.append(reinterpret_cast<const char*>(data), bytes);
    return bytes;
  }
  void flush() { if (writes) files[path] = text; }
  void close() { flush(); }
};
struct FS {
  bool exists(const String& p) { return files.count(p) || directories.count(p); }
  bool mkdir(const String& p) { directories.insert(p); return true; }
  bool remove(const String& p) { return files.erase(p) > 0; }
  bool rename(const String& a, const String& b) { if (!files.count(a)) return false; files[b] = files[a]; files.erase(a); return true; }
  File open(const String& p, int mode = FILE_READ) {
    File f;
    f.path = p;
    if (directories.count(p)) {
      f.valid = f.dir = true;
      for (const auto& e : files) if (e.first.startsWith(p + "/")) f.entries.push_back(e.first);
      return f;
    }
    if (mode == FILE_WRITE) { ++written; files[p] = ""; f.writes = true; }
    f.valid = files.count(p) > 0;
    return f;
  }
} filesystem;
namespace Device { FS& storageFS() { return filesystem; } }
using Device::storageFS;
bool storageReady() { return true; }
void yield() {}
struct SerialPort { template <typename... A> void printf(const char*, A...) {} } Serial;
namespace hometiles_title { constexpr size_t kMaxBytes = 255; }
namespace tile_icon_colors { constexpr size_t kMaxRecordBytes = 700; }
constexpr size_t ENTITY_MAX = 64, TITLE_MAX = 32, TILES_PER_GRID = 64, QUARTERS_PER_GRID = 16, LEGACY_QUARTERS_PER_GRID = 4,
                 kPathFileMax = 4096, kWeatherSensorRecordMax = 256, kFlowEntityRecordMax = 2048;
enum TileType { TILE_EMPTY, TILE_SENSOR, TILE_SCENE, TILE_IMAGE = 14 };
struct Tile { TileType type = TILE_EMPTY; String title, sensor_entity, icon_colors, flow_entities, image_path, sensors; };
struct TileGridConfig { Tile tiles[TILES_PER_GRID]; };
String weatherSensorsRecord(const Tile& tile) { return tile.sensors; }
bool entityTileStoresSensorEntity(TileType type) { return type == TILE_SENSOR; }
struct PackedQuarterGridV7 { uint8_t version, quarter_index, reserved[2]; uint8_t tiles[960]; };
template <typename T> std::unique_ptr<T[]> allocPackedGridScratch(size_t count, const char*) { return std::unique_ptr<T[]>(new T[count]()); }
const char *kTileGridDir = "/_tile_grids", *kTitlePathDir = "/_tile_titles", *kImagePathDir = "/_tile_links",
           *kEntityPathDir = "/_tile_entities", *kIconColorPathDir = "/_tile_icon_colors",
           *kWeatherSensorPathDir = "/_tile_weather_sensors", *kFlowEntityPathDir = "/_tile_flow_entities";
bool g_sidecar_index_built = false;
std::vector<uint32_t> g_title_sidecar_keys, g_image_sidecar_keys, g_entity_sidecar_keys, g_icon_color_sidecar_keys,
    g_weather_sensor_sidecar_keys, g_flow_entity_sidecar_keys;
` + slice('struct SidecarText {', '};') + '\n' + slice('using SidecarTexts =', ';') + String.raw`
SidecarTexts g_image_sidecar_texts, g_entity_sidecar_texts, g_title_sidecar_texts, g_icon_color_sidecar_texts,
    g_weather_sensor_sidecar_texts, g_flow_entity_sidecar_texts;
` + fn('sidecarTextsLock') + '\n' + slice('class SidecarTextsGuard {', '\n};') + '\n' + slice('struct PageTexts {', '};') + '\n'
  + slice('static std::vector<PageTexts> g_page_texts;', '\n') + slice('enum class PageText : uint8_t', ';') + '\n'
  + storedFileOverFs + readTextFileOverFs
  + ['removeIfThere', 'dirReady', 'ensureImagePathDir', 'ensureEntityPathDir', 'ensureTileGridDir', 'tmpPathFor', 'backupPathFor',
    'replaceFileWithPreparedTmp', 'promoteRecoveryFile', 'writeTextFile', 'readStoredText', 'removeStoredText', 'findPageTexts',
    'keepPageTexts', 'forgetPageTexts', 'pageTextsKnown', 'tileGridFile', 'writeGridSd', 'packedGridMatchesStored',
    'readPackedGridFileV7', 'readGridFilesSd', 'readGridSd', 'pageText', 'imagePathFile', 'imagePathFileLegacy', 'entityPathFile',
    'entityPathFileLegacy', 'titlePathFile', 'iconColorPathFile', 'weatherSensorPathFile', 'flowEntityPathFile', 'sidecarKey',
    'legacySidecarKey', 'sidecarKeyPresent', 'sidecarKeyAdd', 'sidecarTextCached', 'sidecarTextStore', 'sidecarTextForget',
    'sidecarTextsFor', 'sidecarKeyRemove', 'scanSidecarDir', 'ensureSidecarIndexBuilt', 'readImagePathSd', 'writeImagePathSd',
    'readLongEntityIdSd', 'writeLongEntityIdSd', 'readLongTitleSd', 'writeLongTitleSd', 'readIconColorsSd', 'writeIconColorsSd',
    'readWeatherSensorsSd', 'writeWeatherSensorsSd', 'readFlowEntitiesSd', 'writeFlowEntitiesSd', 'collectPageTexts'].map(fn).join('\n')
  + String.raw`
void restart() {
  g_sidecar_index_built = false;
  for (auto* keys : {&g_title_sidecar_keys, &g_image_sidecar_keys, &g_entity_sidecar_keys, &g_icon_color_sidecar_keys,
                     &g_weather_sensor_sidecar_keys, &g_flow_entity_sidecar_keys}) keys->clear();
  for (auto* texts : {&g_title_sidecar_texts, &g_image_sidecar_texts, &g_entity_sidecar_texts, &g_icon_color_sidecar_texts,
                      &g_weather_sensor_sidecar_texts, &g_flow_entity_sidecar_texts}) texts->clear();
  dirReady(nullptr);
  forgetPageTexts();
  grid_file_cache::clear();
}
std::vector<PackedQuarterGridV7> packed(uint8_t mark) {
  std::vector<PackedQuarterGridV7> grid(QUARTERS_PER_GRID);
  for (size_t q = 0; q < grid.size(); ++q) { memset(&grid[q], mark, sizeof(grid[q])); grid[q].version = 7; grid[q].quarter_index = (uint8_t)q; }
  return grid;
}
const String kLong(70, 'e');
// Every kind of text on one tile, or of its kind.
Tile tile(TileType type, const String& mark) {
  Tile t;
  t.type = type;
  t.title = mark + " a title that is too long for the packed tile";
  t.icon_colors = "v2\n" + mark;
  t.sensors = "sensor." + mark + "\nsensor.humidity";
  t.flow_entities = "sensor.pv_" + mark + "\n\nsensor.grid";
  if (type == TILE_SENSOR) t.sensor_entity = "sensor." + kLong + mark;
  if (type == TILE_IMAGE) t.image_path = "http://camera/" + mark;
  return t;
}
TileGridConfig page(const String& mark, size_t count = 6) {
  TileGridConfig grid;
  for (size_t i = 0; i < count; ++i) grid.tiles[i] = tile(i % 2 ? TILE_IMAGE : TILE_SENSOR, mark + std::to_string(i));
  return grid;
}
bool save(uint16_t folder, uint8_t mark, const TileGridConfig& grid) {
  page_texts::Texts texts;
  page_texts::Bytes end;
  if (!collectPageTexts(grid, texts) || !page_texts::pack(texts, end)) return false;
  auto tiles = packed(mark);
  if (!writeGridSd(folder, tiles.data(), tiles.size(), end)) return false;
  keepPageTexts(folder, true, std::move(texts));
  return true;
}
// As up to v0.9.13: the tiles, and each text in a file of its own.
void oldSave(uint16_t folder, uint8_t mark, const TileGridConfig& grid) {
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& t = grid.tiles[i];
    assert(writeLongTitleSd(folder, i, t.title) && writeIconColorsSd(folder, i, t.icon_colors) && writeWeatherSensorsSd(folder, i, t.sensors) &&
           writeFlowEntitiesSd(folder, i, t.flow_entities) && writeLongEntityIdSd(folder, i, t.sensor_entity) &&
           writeImagePathSd(folder, i, t.image_path));
  }
  const auto tiles = packed(mark);
  files[tileGridFile(folder)] = String(std::string(reinterpret_cast<const char*>(tiles.data()), tiles.size() * sizeof(tiles[0])));
}
uint8_t tilesOf(uint16_t folder) {
  std::vector<PackedQuarterGridV7> got(QUARTERS_PER_GRID);
  if (!readGridSd(folder, got.data(), got.size())) return 0;
  for (const auto& quarter : got) assert(quarter.tiles[7] == got[0].tiles[7]);
  return got[0].tiles[7];
}
bool holds(uint16_t folder, const TileGridConfig& grid) {
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& t = grid.tiles[i];
    String got;
    auto same = [&](bool found, const String& wanted) { return wanted.empty() ? !found : found && got == wanted; };
    if (!same(readLongTitleSd(folder, i, got), t.title) || !same(readIconColorsSd(folder, i, got), t.icon_colors) ||
        !same(readWeatherSensorsSd(folder, i, got), t.sensors) || !same(readFlowEntitiesSd(folder, i, got), t.flow_entities) ||
        !same(readLongEntityIdSd(folder, i, got), t.sensor_entity) || !same(readImagePathSd(folder, i, got), t.image_path)) return false;
  }
  return true;
}
int main() {
  const TileGridConfig first = page("a"), second = page("b"), third = page("c", 3), none;
  // The update: a page and its old files are read as they are.
  oldSave(3, 0x11, first);
  const auto old_files = files;
  restart();
  assert(tilesOf(3) == 0x11 && holds(3, first));
  // Also when the texts are asked for first (the read-ahead does).
  restart();
  assert(holds(3, first) && tilesOf(3) == 0x11);
  // Its first save: one file, for one text or all of them. The old files stay.
  written = 0;
  assert(save(3, 0x22, second) && written == 1);
  assert(tilesOf(3) == 0x22 && holds(3, second));
  restart();
  assert(tilesOf(3) == 0x22 && holds(3, second));
  for (const auto& [name, text] : old_files) if (name != tileGridFile(3)) assert(files.at(name) == text);
  // A text that is gone is gone, whatever an old file says.
  assert(save(3, 0x23, third) && holds(3, third));
  restart();
  assert(holds(3, third));
  assert(save(3, 0x24, none) && holds(3, none));
  restart();
  assert(tilesOf(3) == 0x24 && holds(3, none));
  // A full page with everything: still one file.
  const TileGridConfig full = page("full", TILES_PER_GRID);
  written = 0;
  assert(save(3, 0x25, full) && written == 1);
  restart();
  assert(tilesOf(3) == 0x25 && holds(3, full));

  // Back to v0.9.13 and forth again: it finds its tiles in front, ignores the
  // rest and saves its own way; then its files count, not the older end.
  assert(save(3, 0x30, second));
  const String& file = files.at(tileGridFile(3));
  const size_t tiles_bytes = QUARTERS_PER_GRID * sizeof(PackedQuarterGridV7);
  assert(grid_slots::readableQuarters(file.size(), sizeof(PackedQuarterGridV7), QUARTERS_PER_GRID, LEGACY_QUARTERS_PER_GRID) == QUARTERS_PER_GRID);
  const auto tiles = packed(0x30);
  assert(file.size() > tiles_bytes && !memcmp(file.data(), tiles.data(), tiles_bytes));
  restart();
  oldSave(3, 0x31, first);
  restart();
  assert(tilesOf(3) == 0x31 && holds(3, first));

  // A new page: nothing there, then its first save.
  restart();
  assert(!tilesOf(9) && holds(9, none));
  assert(save(9, 0x40, first) && holds(9, first) && holds(3, first));

  // A full flash: the old tiles and the old texts, now and after a restart.
  for (const size_t left : {size_t{100}, tiles_bytes - 1, tiles_bytes, tiles_bytes + 20}) {
    room = left;
    assert(!save(9, 0x41, second));
    room = static_cast<size_t>(-1);
    assert(tilesOf(9) == 0x40 && holds(9, first));
    restart();
    assert(tilesOf(9) == 0x40 && holds(9, first));
  }
  // A text longer than any may be: nothing is written.
  TileGridConfig wrong = second;
  wrong.tiles[2].icon_colors = String(701, 'x');
  written = 0;
  assert(!save(9, 0x42, wrong) && !written && holds(9, first));

  // An end that is damaged or cut off: the tiles load, nothing invented.
  const String whole = files.at(tileGridFile(9));
  for (size_t at = tiles_bytes; at < whole.size(); at += 7) {
    files[tileGridFile(9)] = whole;
    files[tileGridFile(9)][at] ^= 0x40;
    restart();
    assert(tilesOf(9) == 0x40 && holds(9, none));
    files[tileGridFile(9)] = String(whole.substr(0, at));
    restart();
    assert(tilesOf(9) == 0x40 && holds(9, none));
  }
  files[tileGridFile(9)] = whole;
  restart();
  assert(holds(9, first));

  // Is it the same as stored? One letter in one text says no.
  auto stored = [&](uint8_t mark, const TileGridConfig& grid) {
    page_texts::Texts texts;
    page_texts::Bytes end;
    assert(collectPageTexts(grid, texts) && page_texts::pack(texts, end));
    const auto now = packed(mark);
    return packedGridMatchesStored(9, now.data(), now.size(), end);
  };
  assert(stored(0x40, first) && !stored(0x41, first) && !stored(0x40, second) && !stored(0x40, none));
  wrong = first;
  wrong.tiles[5].flow_entities.back() = 'X';
  assert(!stored(0x40, wrong));
  oldSave(9, 0x40, first);  // The same tiles from before: written anew once.
  assert(!stored(0x40, first));

  // A save on another task overtakes a read: what the save says stays.
  assert(save(7, 0x50, first));
  restart();
  between_open_and_read = [&] { assert(save(7, 0x51, second)); };
  tilesOf(7);
  assert(tilesOf(7) == 0x51 && holds(7, second));

  // Deleted by hand, or with its folder: nothing of it is left.
  files.erase(tileGridFile(7));
  forgetPageTexts(7);
  { grid_file_cache::Write change(7); }
  assert(!tilesOf(7) && holds(7, none));

  // Any bytes: never read past the end, never taken for texts.
  std::mt19937 chance(27);
  page_texts::Texts got;
  for (int i = 0; i < 20000; ++i) {
    std::vector<uint8_t> bytes(chance() % 80);
    for (uint8_t& b : bytes) b = (uint8_t)chance();
    if (bytes.size() >= 16 && i % 2) {  // A right head over wrong texts.
      page_texts::detail::put(bytes.data(), page_texts::kMagic, 4);
      page_texts::detail::put(bytes.data() + 4, page_texts::kVersion, 2);
      page_texts::detail::put(bytes.data() + 8, (uint32_t)bytes.size() - 16, 4);
      page_texts::detail::put(bytes.data() + 12, page_texts::detail::checksum(bytes.data(), bytes.data() + 16, bytes.size() - 16), 4);
    }
    if (page_texts::unpack(bytes.data(), bytes.size(), got)) for (const auto& one : got) assert(!one.text.empty() && one.text.size() < 80);
    else assert(got.empty());
  }
  assert(page_texts::crc32(0, reinterpret_cast<const uint8_t*>("123456789"), 9) == 0xCBF43926u);
  std::cout << "ok\n";
}
`,
});
if (out !== null) {
  assert.equal(out.trim(), 'ok');
  console.log('Page file: tiles and texts in one write, old files still read, the way back and forth keeps every text');
}
