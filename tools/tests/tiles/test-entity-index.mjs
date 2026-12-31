// Every state that came, and every tile of a page that was shown, looked for
// its entity from the start of the state cache, letter by letter: 0.3 to 0.4 ms
// each with some 150 entities, "switch steps" states=2.6 to 5.4 ms (V2 and S3
// logs, December 2026). entity_index.h compares hashes that lie side by side.
// The cache's own functions run here against a plain list: the same payload
// for every spelling, the newer one stays, and once all places are used the
// oldest is written over without a trace of its id.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const tiles = readRepoFile('src/ui/tabs/tiles/tab_tiles_unified.cpp').replace(/\r\n?/g, '\n');
const all = cppFunctionDefinitions(tiles);
const from = tiles.indexOf('struct EntityCacheEntry {');
const statics = tiles.slice(from, tiles.indexOf('static bool ensure_entity_cache_storage()'));
const wanted = ['ensure_entity_cache_storage', 'find_cached_entity', 'hash_entity_payload', 'refresh_entity_payload_signature',
  'cache_entity_payload_at', 'get_cached_entity_payload', 'tiles_get_cached_entity_payload_signature'];
const code = wanted.flatMap(name => {
  const found = all.filter(f => f.name === name);
  assert.ok(found.length >= 1, name);
  return found.map(f => f.source);
}).join('\n');
// Nobody walks the entries any more.
assert.doesNotMatch(code.replace(/ensure_entity_cache_storage\(\) \{[\s\S]*?\n\}/, ''), /for \(size_t i = 0; i < kEntityCacheSize/);

const out = compileAndRun({
  label: 'entity index',
  harness: String.raw`
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>
#include "src/ui/tabs/tiles/entity_index.h"
class String {
  std::string v;
public:
  String() = default;
  String(const char* t) : v(t) {}
  size_t length() const { return v.size(); }
  const char* c_str() const { return v.c_str(); }
  bool equals(const char* o) const { return v == o; }
  bool equalsIgnoreCase(const char* o) const {
    return v.size() == std::strlen(o) && std::equal(v.begin(), v.end(), o, [](char a, char b) { return std::tolower(a) == std::tolower(b); });
  }
  int indexOf(const char* t) const { const auto at = v.find(t); return at == std::string::npos ? -1 : static_cast<int>(at); }
};
constexpr int TILES_PER_GRID = 32;
constexpr uint32_t MALLOC_CAP_SPIRAM = 1, MALLOC_CAP_8BIT = 2;
// As the panel's memory: not empty.
void* heap_caps_malloc(size_t n, uint32_t) { void* p = std::malloc(n); std::memset(p, 0xA5, n); return p; }
struct Log { template <class... T> void printf(const char*, T...) {} } Serial;
uint32_t g_now = 1;
uint32_t millis() { return g_now; }
bool merge_cached_cover_fields(const String&, String&) { return false; }
${statics}
${code}
struct Plain { std::string id, payload; uint32_t ms; };
std::string lower(std::string s) { for (char& c : s) c = static_cast<char>(std::tolower(c)); return s; }
int main() {
  std::srand(5);
  String out;
  if (get_cached_entity_payload("sensor.none", out) || get_cached_entity_payload("", out) || get_cached_entity_payload(nullptr, out)) return 1;
  std::vector<Plain> plain;
  size_t cursor = 0;
  long checked = 0;
  for (int step = 0; step < 60000; ++step) {
    ++g_now;
    // More entities than places in the second half.
    std::string id = "sensor.room_" + std::to_string(std::rand() % (step < 30000 ? 200 : 300)) + "_temperature";
    if (std::rand() % 5 == 0) std::transform(id.begin(), id.end(), id.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    const std::string payload = std::to_string(std::rand() % 6);
    const bool keep_newer = std::rand() % 3 == 0;
    const uint32_t ms = keep_newer && std::rand() % 2 ? g_now - 50 : g_now;
    auto at = std::find_if(plain.begin(), plain.end(), [&](const Plain& p) { return lower(p.id) == lower(id); });
    bool expected = true;
    if (at != plain.end()) {
      if (keep_newer && static_cast<int32_t>(at->ms - ms) > 0) expected = false;
      else if (at->payload == payload) { expected = false; at->ms = ms; }
      else { at->payload = payload; at->ms = ms; }
    } else if (plain.size() < kEntityCacheSize) plain.push_back({id, payload, ms});
    else plain[cursor++ % kEntityCacheSize] = {id, payload, ms};
    if (cache_entity_payload_at(id.c_str(), payload.c_str(), ms, keep_newer) != expected) { std::printf("step %d %s\n", step, id.c_str()); return 2; }
    if (step % 97) continue;
    for (int n = 0; n < 310; ++n) {
      const std::string ask = "Sensor.Room_" + std::to_string(n) + "_temperature";
      const auto want = std::find_if(plain.begin(), plain.end(), [&](const Plain& p) { return lower(p.id) == lower(ask); });
      uint32_t hash = 0; size_t length = 0;
      const bool got = get_cached_entity_payload(ask.c_str(), out);
      if (got != (want != plain.end()) || (got && want->payload != out.c_str())) { std::printf("step %d ask %s\n", step, ask.c_str()); return 3; }
      if (tiles_get_cached_entity_payload_signature(ask.c_str(), hash, length) != got) return 4;
      if (got && (hash != hash_entity_payload(out.c_str(), out.length()) || length != out.length())) return 5;
      ++checked;
    }
  }
  std::printf("%ld %zu\n", checked, cursor);
}
`,
});
if (out === null) process.exit(0);
const [checked, over] = out.trim().split(' ').map(Number);
assert.ok(checked > 100000 && over > 1000, out);
console.log(`Entity index: ${checked} questions answered as by the plain list, ${over} places written over`);
