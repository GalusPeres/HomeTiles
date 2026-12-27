// A power cut at any moment of a save leaves the old content or the new one,
// never neither. The real writers and readers run on a file system that keeps
// what LittleFS keeps: a new file is there (empty) once opened, its content
// only once closed, rename() replaces in one step. Every save is cut off after
// each of its steps, the panel "restarts", reads, saves again and restarts.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';
import {readTextFileOverFs, storedFileOverFs, textsInOldFiles} from '../../lib/stored-file.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const functions = cppFunctionDefinitions(readRepoFile('src/tiles/config/tile_config.cpp').replace(/\r\n?/g, '\n'));
const names = ['removeIfThere', 'dirReady', 'ensureImagePathDir', 'ensureEntityPathDir', 'ensureTileGridDir', 'tmpPathFor',
  'backupPathFor', 'replaceFileWithPreparedTmp', 'promoteRecoveryFile', 'writeTextFile', 'readStoredText', 'removeStoredText',
  'tileGridFile', 'writeGridSd', 'readPackedGridFileV7', 'readGridFilesSd', 'imagePathFile', 'imagePathFileLegacy',
  'entityPathFile', 'entityPathFileLegacy', 'titlePathFile', 'iconColorPathFile', 'weatherSensorPathFile', 'flowEntityPathFile',
  'sidecarKey', 'legacySidecarKey', 'sidecarKeyPresent', 'sidecarKeyAdd', 'sidecarTextCached', 'sidecarTextStore',
  'sidecarTextForget', 'sidecarTextsFor', 'sidecarKeyRemove', 'scanSidecarDir', 'ensureSidecarIndexBuilt',
  'readImagePathSd', 'writeImagePathSd', 'readLongEntityIdSd', 'writeLongEntityIdSd', 'readLongTitleSd', 'writeLongTitleSd',
  'readIconColorsSd', 'writeIconColorsSd', 'readWeatherSensorsSd', 'writeWeatherSensorsSd', 'readFlowEntitiesSd',
  'writeFlowEntitiesSd'];
// The helpers a version of the file does not have (yet) are left out.
const optional = new Set(['writeTextFile', 'readStoredText', 'removeStoredText']);
const code = names.map(name => {
  const found = functions.find(f => f.name === name);
  assert.ok(found || optional.has(name), name);
  return found ? found.source : '';
}).join('\n');

const out = compileAndRun({
  label: 'Power cuts',
  files: {'esp_heap_caps.h': `#pragma once
#include <cstdlib>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
inline void* heap_caps_malloc(size_t bytes, int) { return std::malloc(bytes); }
inline void heap_caps_free(void* p) { std::free(p); }
`},
  harness: String.raw`
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "src/tiles/config/grid_slots.h"
#include "src/tiles/config/page_texts.h"
#define CHECK(x) do { if (!(x)) { std::cerr << "line " << __LINE__ << ": " #x << " | " << where << std::endl; std::exit(1); } } while (0)
std::string where;
class String : public std::string {
 public:
  using std::string::string;
  using std::string::operator=;
  String() = default;
  String(const std::string& s) : std::string(s) {}
  bool startsWith(const String& s) const { return rfind(s, 0) == 0; }
  void trim() {}
};
struct PowerCut {};
std::map<String, String> files;
std::set<String> directories;
int steps = 0, cut_after = -1;
size_t room = static_cast<size_t>(-1);
// One change of the flash; the power may go right before it.
void step() {
  if (cut_after >= 0 && steps == cut_after) throw PowerCut();
  ++steps;
}
constexpr int FILE_READ = 0, FILE_WRITE = 1;
struct File {
  String path;
  std::vector<String> entries;
  size_t cursor = 0;
  bool valid = false, dir = false, writes = false;
  String text;
  explicit operator bool() const { return valid; }
  bool isDirectory() const { return dir; }
  String getNextFileName(bool* is_dir) {
    *is_dir = false;
    return cursor < entries.size() ? entries[cursor++] : String();
  }
  size_t size() const { return files[path].size(); }
  String readString() { return files[path]; }
  size_t read(uint8_t* out, size_t bytes) {
    const String& held = files[path];
    bytes = std::min(bytes, held.size() - cursor);
    memcpy(out, held.data() + cursor, bytes);
    cursor += bytes;
    return bytes;
  }
  size_t print(const String& s) { return write(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }
  size_t write(const uint8_t* data, size_t bytes) {
    bytes = std::min(bytes, room);
    text.append(reinterpret_cast<const char*>(data), bytes);
    return bytes;
  }
  void flush() { if (writes) { step(); files[path] = text; } }
  void close() { if (writes) { step(); files[path] = text; writes = false; } }
};
struct FS {
  bool exists(const String& p) { return files.count(p) || directories.count(p); }
  bool mkdir(const String& p) { step(); directories.insert(p); return true; }
  bool remove(const String& p) {
    if (!files.count(p)) return false;
    step();
    files.erase(p);
    return true;
  }
  bool rename(const String& a, const String& b) {
    if (!files.count(a)) return false;
    step();
    files[b] = files[a];
    files.erase(a);
    return true;
  }
  File open(const String& p, int mode = FILE_READ) {
    File f;
    f.path = p;
    if (directories.count(p)) {
      f.valid = f.dir = true;
      for (const auto& e : files) if (e.first.startsWith(p + "/")) f.entries.push_back(e.first);
      return f;
    }
    if (mode == FILE_WRITE) {
      if (!files.count(p)) { step(); files[p] = ""; }
      f.writes = true;
    }
    f.valid = files.count(p) > 0;
    return f;
  }
} filesystem;
namespace Device { FS& storageFS() { return filesystem; } }
using Device::storageFS;
bool storageReady() { return true; }
void yield() {}
struct SerialPort { template <typename... A> void printf(const char*, A...) {} } Serial;
namespace grid_file_cache {
struct Write { explicit Write(uint16_t) {} void written(const void*, size_t) {} };
}
namespace hometiles_title { constexpr size_t kMaxBytes = 255; }
namespace tile_icon_colors { constexpr size_t kMaxRecordBytes = 400; }
constexpr size_t ENTITY_MAX = 64, TITLE_MAX = 32, QUARTERS_PER_GRID = 2,
                 LEGACY_QUARTERS_PER_GRID = 1, kPathFileMax = 4096, kWeatherSensorRecordMax = 400, kFlowEntityRecordMax = 400;
struct PackedQuarterGridV7 { uint8_t version, quarter_index, reserved[2]; uint8_t tiles[60]; };
const char *kTileGridDir = "/_tile_grids", *kTitlePathDir = "/_tile_titles", *kImagePathDir = "/_tile_links",
           *kEntityPathDir = "/_tile_entities", *kIconColorPathDir = "/_tile_icon_colors",
           *kWeatherSensorPathDir = "/_tile_weather_sensors", *kFlowEntityPathDir = "/_tile_flow_entities";
bool g_sidecar_index_built = false;
std::vector<uint32_t> g_title_sidecar_keys, g_image_sidecar_keys, g_entity_sidecar_keys, g_icon_color_sidecar_keys,
    g_weather_sensor_sidecar_keys, g_flow_entity_sidecar_keys;
struct SidecarText { uint32_t key; PsString text; };
using SidecarTexts = std::vector<SidecarText>;
SidecarTexts g_image_sidecar_texts, g_entity_sidecar_texts, g_title_sidecar_texts, g_icon_color_sidecar_texts,
    g_weather_sensor_sidecar_texts, g_flow_entity_sidecar_texts;
struct SidecarTextsGuard { SidecarTextsGuard() {} ~SidecarTextsGuard() {} };
` + storedFileOverFs + readTextFileOverFs + textsInOldFiles.replace(/^namespace page_texts .*$/m, '') + code + String.raw`
void restart() {
  g_sidecar_index_built = false;
  for (auto* keys : {&g_title_sidecar_keys, &g_image_sidecar_keys, &g_entity_sidecar_keys, &g_icon_color_sidecar_keys,
                     &g_weather_sensor_sidecar_keys, &g_flow_entity_sidecar_keys}) keys->clear();
  for (auto* texts : {&g_title_sidecar_texts, &g_image_sidecar_texts, &g_entity_sidecar_texts, &g_icon_color_sidecar_texts,
                      &g_weather_sensor_sidecar_texts, &g_flow_entity_sidecar_texts}) texts->clear();
  dirReady(nullptr);
  cut_after = -1;
  room = static_cast<size_t>(-1);
}
struct Kind {
  const char* name;
  bool (*write)(const String&);
  String (*read)();
  bool can_go;  // an empty text deletes it
};
template <bool (*kRead)(uint16_t, size_t, String&)>
String text_of() { String out; return kRead(3, 2, out) ? out : String(); }
template <bool (*kWrite)(uint16_t, size_t, const String&)>
bool put(const String& s) { return kWrite(3, 2, s); }
bool put_grid(const String& s) {
  PackedQuarterGridV7 grid[2] = {};
  for (int q = 0; q < 2; ++q) {
    grid[q].version = 7;
    grid[q].quarter_index = static_cast<uint8_t>(q);
    memcpy(grid[q].tiles, s.data(), std::min<size_t>(s.size(), sizeof(grid[q].tiles)));
  }
  // The tiles' texts go with them, in the same file.
  page_texts::Texts texts{page_texts::Text{page_texts::Kind::Colors, 5, PsString(s.data(), s.size())}};
  page_texts::Bytes end;
  CHECK(page_texts::pack(texts, end));
  return writeGridSd(3, grid, 2, end);
}
String grid_text() {
  PackedQuarterGridV7 grid[2] = {};
  page_texts::Texts texts;
  bool own = false;
  if (!readGridFilesSd(3, grid, 2, texts, own)) return String();
  // Tiles and texts of the same save.
  CHECK(own && texts.size() == 1 && texts[0].slot == 5);
  CHECK(memcmp(grid[0].tiles, texts[0].text.data(), sizeof(grid[0].tiles)) == 0);
  CHECK(memcmp(grid[0].tiles, grid[1].tiles, sizeof(grid[0].tiles)) == 0);
  return String(std::string(reinterpret_cast<const char*>(grid[0].tiles), sizeof(grid[0].tiles)));
}
int main() {
  const Kind kinds[] = {
      {"page", put_grid, grid_text, false},
      {"title", put<writeLongTitleSd>, text_of<readLongTitleSd>, true},
      {"colors", put<writeIconColorsSd>, text_of<readIconColorsSd>, true},
      {"weather", put<writeWeatherSensorsSd>, text_of<readWeatherSensorsSd>, true},
      {"flow", put<writeFlowEntitiesSd>, text_of<readFlowEntitiesSd>, true},
      {"entity", put<writeLongEntityIdSd>, text_of<readLongEntityIdSd>, true},
      {"picture", put<writeImagePathSd>, text_of<readImagePathSd>, true},
  };
  const String a = "sensor.a" + std::string(52, 'a'), b = "sensor.b" + std::string(52, 'b'), c = "sensor.c" + std::string(52, 'c');
  // As long as an entity id must be to get a file of its own.
  const auto sized = [](const Kind& kind, const String& s) { return std::string(kind.name) == "page" ? s : String(s + "_long_enough"); };
  int cuts = 0;
  for (const Kind& kind : kinds) {
    const String first = sized(kind, a), second = sized(kind, b), third = sized(kind, c);
    for (const String& old : {String(), first}) {
      for (const String& next : {second, String()}) {
        if (next.empty() && (old.empty() || !kind.can_go)) continue;
        for (int at = 0;; ++at) {
          files.clear();
          directories.clear();
          restart();
          if (!old.empty()) CHECK(kind.write(old));
          restart();
          steps = 0;
          cut_after = at;
          where = std::string(kind.name) + (old.empty() ? ", new" : next.empty() ? ", deleted" : ", changed") + ", cut after step " + std::to_string(at);
          bool cut = false;
          try { CHECK(kind.write(next)); } catch (const PowerCut&) { cut = true; }
          restart();
          const String found = kind.read();
          CHECK(found == old || found == next);
          if (!cut) CHECK(found == next);
          // What the cut left behind does not disturb the next saves.
          CHECK(kind.write(third) && kind.read() == third);
          restart();
          CHECK(kind.read() == third);
          if (kind.can_go) {
            CHECK(kind.write(String()));
            restart();
            CHECK(kind.read().empty());
          }
          if (!cut) break;
          ++cuts;
        }
      }
    }
    // A full flash: the save says so and the old content stays.
    where = std::string(kind.name) + ", full";
    files.clear();
    directories.clear();
    restart();
    CHECK(kind.write(first));
    room = 10;
    CHECK(!kind.write(second));
    restart();
    CHECK(kind.read() == first);
  }
  std::cout << cuts << "\n";
}
`,
});
if (out !== null) {
  assert.ok(Number(out) > 40, out);
  console.log(`Saves: ${out.trim()} power cuts and a full flash, always the old content or the new one`);
}
