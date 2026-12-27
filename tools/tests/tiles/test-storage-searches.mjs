// Searches in LittleFS while tiles load, save and go. exists() and open() of a
// missing file ask three times in arduino-esp32 4.0 (open, stat, opendir),
// about 14 ms each on the Guition S3 and 4-5 ms on the V2 (logs 2026-12-23),
// and a save does them with the S3's panel dark. The real functions run on a
// file system that counts like that core: a saved page takes 5 searches, a
// page without files of its own none, a deleted folder only those of its
// files, the start none for its list of files, and Home's files from before the folders were numbered still load.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';
import {readTextFileOverFs, textsInOldFiles} from '../../lib/stored-file.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const source = readRepoFile('src/tiles/config/tile_config.cpp').replace(/\r\n?/g, '\n');
const functions = cppFunctionDefinitions(source);
const fn = name => {
  const found = functions.find(f => f.name === name);
  assert.ok(found, name);
  return found.source;
};

// Asking first is left to the recovery after a power cut.
for (const f of functions) {
  if (['replaceFileWithPreparedTmp', 'promoteRecoveryFile'].includes(f.name)) continue;
  assert.doesNotMatch(f.source, /exists\((\w+)\)\) storageFS\(\)\.remove\(\1\);/, f.name);
}
const save = fn('TileConfig::saveGridInPlace');
assert.match(save, /packedGridMatchesStored\([^;]*, end\) &&\s*!storageFS\(\)\.exists\(tileGridFileLegacyV6/,
  'the old files are looked for only when nothing else changed');
assert.match(save, /removeIfThere\(tileGridFileLegacyV6\(folder_id\)\);\n {2}if \(folder_id == kRootFolderId\) removeIfThere\(tileGridFileLegacy\("tab0"\)\);/);
assert.match(fn('TileConfig::deleteFolder'), /writeImagePathSd\(id, i, ""\);\s*writeLongEntityIdSd\(id, i, ""\);/);
const layouts = readRepoFile('src/tiles/config/tile_layouts.cpp').replace(/\r\n?/g, '\n');
assert.match(layouts, /ok = fs\.rename\(tmp, kFile\) \|\| \(fs\.remove\(kFile\) && fs\.rename\(tmp, kFile\)\);/,
  'the layout file is replaced, not removed first');

const out = compileAndRun({
  label: 'Storage searches',
  harness: String.raw`
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>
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
int searches = 0;
constexpr int FILE_READ = 0, FILE_WRITE = 1;
struct File {
  String path;
  std::vector<String> entries;
  size_t cursor = 0;
  bool valid = false, dir = false;
  explicit operator bool() const { return valid; }
  bool isDirectory() const { return dir; }
  const char* name() const { return path.c_str() + path.find_last_of('/') + 1; }
  // Opens the entry: as slow as any other file. The names alone cost nothing.
  File openNextFile() { ++searches; return cursor < entries.size() ? File{entries[cursor++], {}, 0, true, false} : File{}; }
  String getNextFileName(bool* is_dir) {
    if (cursor >= entries.size()) return {};
    *is_dir = directories.count(entries[cursor]) > 0;
    return entries[cursor++];
  }
  String readString() { return files[path]; }
  size_t print(const String& s) { files[path] = s; return s.size(); }
  size_t write(const uint8_t* data, size_t bytes) { files[path].append(reinterpret_cast<const char*>(data), bytes); return bytes; }
  void flush() {}
  void close() {}
};
struct FS {
  bool there(const String& p) { return files.count(p) || directories.count(p); }
  bool exists(const String& p) { searches += there(p) ? 1 : 3; return there(p); }
  bool mkdir(const String& p) { ++searches; directories.insert(p); return true; }
  bool remove(const String& p) { ++searches; return files.erase(p) > 0; }
  bool rename(const String& a, const String& b) {
    searches += 2;
    if (!files.count(a)) return false;
    files[b] = files[a];
    files.erase(a);
    return true;
  }
  File open(const String& p, int mode = FILE_READ) {
    if (directories.count(p)) {
      File f{p, {}, 0, true, true};
      for (const auto& e : files) if (e.first.startsWith(p + "/")) f.entries.push_back(e.first);
      return f;
    }
    if (mode == FILE_WRITE) { ++searches; files[p] = ""; }
    else searches += files.count(p) ? 1 : 3;
    return File{p, {}, 0, files.count(p) > 0, false};
  }
} filesystem;
FS& storageFS() { return filesystem; }
bool storageReady() { return true; }
void yield() {}
struct SerialPort { template <typename... A> void printf(const char*, A...) {} } Serial;
namespace grid_file_cache {
struct Write { explicit Write(uint16_t) {} void written(const void*, size_t) {} };
}
constexpr size_t ENTITY_MAX = 64, TILES_PER_GRID = 64, kPathFileMax = 4096;
namespace page_texts { using Bytes = std::vector<uint8_t>; }
struct PackedQuarterGridV7 { uint8_t bytes[964]; };
const char *kTileGridDir = "/_tile_grids", *kTitlePathDir = "/_tile_titles", *kImagePathDir = "/_tile_links",
           *kEntityPathDir = "/_tile_entities", *kIconColorPathDir = "/_tile_icon_colors",
           *kWeatherSensorPathDir = "/_tile_weather_sensors", *kFlowEntityPathDir = "/_tile_flow_entities";
bool g_sidecar_index_built = false;
std::vector<uint32_t> g_title_sidecar_keys, g_image_sidecar_keys, g_entity_sidecar_keys, g_icon_color_sidecar_keys,
    g_weather_sensor_sidecar_keys, g_flow_entity_sidecar_keys;
using PsString = std::string;
struct SidecarText { uint32_t key; PsString text; };
using SidecarTexts = std::vector<SidecarText>;
SidecarTexts g_image_sidecar_texts, g_entity_sidecar_texts, g_title_sidecar_texts, g_icon_color_sidecar_texts,
    g_weather_sensor_sidecar_texts, g_flow_entity_sidecar_texts;
struct SidecarTextsGuard { SidecarTextsGuard() {} ~SidecarTextsGuard() {} };
` + readTextFileOverFs + textsInOldFiles + ['removeIfThere', 'dirReady', 'ensureImagePathDir', 'ensureEntityPathDir', 'ensureTileGridDir', 'tmpPathFor', 'backupPathFor',
    'replaceFileWithPreparedTmp', 'writeTextFile', 'readStoredText', 'removeStoredText', 'tileGridFile', 'writeGridSd', 'imagePathFile', 'imagePathFileLegacy', 'entityPathFile',
    'entityPathFileLegacy', 'sidecarKey', 'legacySidecarKey', 'sidecarKeyPresent', 'sidecarKeyAdd', 'sidecarTextCached',
    'sidecarTextStore', 'sidecarTextForget', 'sidecarTextsFor', 'sidecarKeyRemove', 'scanSidecarDir', 'ensureSidecarIndexBuilt',
    'readImagePathSd', 'writeImagePathSd', 'readLongEntityIdSd', 'writeLongEntityIdSd'].map(fn).join('\n') + String.raw`
int main() {
  const String entity = "sensor." + std::string(70, 'x');
  // From before: Home's file of its sixth tile, a folder's own, others none.
  files["/_tile_entities/tab0_05.ent"] = entity;
  files["/_tile_links/tab0_07.url"] = "/old.jpg";
  files["/_tile_entities/f3_02.ent"] = entity + "3";
  // The start reads the names, not the files.
  for (int i = 0; i < 50; ++i) files["/_tile_links/f9_" + std::to_string(i) + ".url"] = "/x.jpg";
  ensureSidecarIndexBuilt();
  assert(searches == 0 && g_image_sidecar_keys.size() == 51 && g_entity_sidecar_keys.size() == 2);
  String got;
  assert(readLongEntityIdSd(0, 5, got) && got == entity);
  assert(readImagePathSd(0, 7, got) && got == "/old.jpg");
  assert(!readLongEntityIdSd(0, 7, got) && !readImagePathSd(0, 5, got));
  assert(readLongEntityIdSd(3, 2, got) && got == entity + "3");
  // Tiles without a file: not one search, on Home as in a folder.
  searches = 0;
  for (size_t i = 8; i < TILES_PER_GRID; ++i) {
    assert(!readLongEntityIdSd(0, i, got) && !readImagePathSd(0, i, got));
    assert(!readLongEntityIdSd(3, i, got) && !readImagePathSd(3, i, got));
    assert(writeLongEntityIdSd(3, i, "sensor.short") && writeImagePathSd(3, i, ""));
  }
  assert(searches == 0);
  // The folder goes: its one file is found and removed, with what a power cut
  // may have left beside it.
  for (size_t i = 0; i < TILES_PER_GRID; ++i) assert(writeImagePathSd(3, i, "") && writeLongEntityIdSd(3, i, ""));
  assert(searches == 3 && !files.count("/_tile_entities/f3_02.ent"));
  assert(!readLongEntityIdSd(3, 2, got));
  // A new long entity and its change.
  assert(writeLongEntityIdSd(4, 1, entity) && readLongEntityIdSd(4, 1, got) && got == entity);
  assert(writeLongEntityIdSd(4, 1, entity + "4") && files["/_tile_entities/f4_01.ent"] == entity + "4");
  // A page saved: the old .tmp, the new one, the exchange, the old .bak.
  std::vector<PackedQuarterGridV7> grid(16);
  const page_texts::Bytes texts(300, 7);
  assert(writeGridSd(3, grid.data(), grid.size(), texts));
  files["/_tile_grids/f00003_v7.bin.bak"] = "old";
  files["/_tile_grids/f00003_v7.bin.tmp"] = "cut off";
  grid[0].bytes[0] = 9;
  searches = 0;
  assert(writeGridSd(3, grid.data(), grid.size(), texts));
  assert(searches == 5);
  assert(files["/_tile_grids/f00003_v7.bin"].size() == 16 * 964 + 300 && files["/_tile_grids/f00003_v7.bin"].back() == 7 && files["/_tile_grids/f00003_v7.bin"][0] == 9);
  assert(!files.count("/_tile_grids/f00003_v7.bin.bak") && !files.count("/_tile_grids/f00003_v7.bin.tmp"));
  // A folder deleted by hand (a test build's file manager): the next long
  // entity makes it again.
  directories.erase("/_tile_entities");
  assert(dirReady(nullptr) && writeLongEntityIdSd(5, 1, entity) && directories.count("/_tile_entities"));
  searches = 0;
  assert(dirReady("/_tile_entities") && searches == 0);
  std::cout << "ok\n";
}
`,
});
if (out !== null) {
  assert.equal(out.trim(), 'ok');
  console.log('Storage: a page save takes 5 searches, tiles without files none, old Home files still load');
}
