// Every load of the Web Admin read and checksummed the stored crash dump
// twice in the UI loop, and logged "Core dump data check failed" for a
// partition without a valid one (V2 logs, December 2026). It changes only in
// a crash, which restarts the panel, and by the erase button.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const source = readRepoFile('src/core/diagnostics/crash_log.cpp').replace(/\r\n?/g, '\n');
const functions = cppFunctionDefinitions(source);
const fn = name => {
  const found = functions.find(f => f.name.split('::').pop() === name);
  assert.ok(found, name);
  return found.source;
};
const from = source.indexOf('enum class StoredDump');
const state = source.slice(from, source.indexOf('g_stored_dump_line;', from) + 'g_stored_dump_line;'.length);
assert.equal((source.match(/esp_core_dump_image_check\(/g) || []).length, 1);
const erase = readRepoFile('src/web/server/handlers/web_admin_diagnostics.cpp').replace(/\r\n?/g, '\n');
assert.match(erase, /CrashLog::eraseCoreDump\(\);\n {2}if \(err != ESP_OK\) \{[^}]*\}\n {2}server\.send\(200/);
// Sector by sector. ESP-IDF's own call has the flash erase 64 KB at once, and a
// Guition S3 stayed black after it (user 2026-12-27).
for (const text of [source, erase]) assert.doesNotMatch(text, /esp_core_dump_image_erase\(/);

const out = compileAndRun({
  label: 'Core dump check',
  harness: `#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
struct String : std::string { using std::string::string; using std::string::operator=; };
#define ESP_OK 0
struct esp_core_dump_summary_t { char exc_task[16]; uint32_t exc_pc; struct { uint32_t mcause; } ex_info; };
static bool stored = true, readable = true;
static int checks = 0, summaries = 0;
static int esp_core_dump_image_check() { ++checks; return stored ? 0 : -1; }
struct esp_partition_t { size_t size; size_t erase_size; };
using esp_err_t = int;
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_PARTITION_TYPE_DATA 1
#define ESP_PARTITION_SUBTYPE_DATA_COREDUMP 3
static const esp_partition_t dump_area = {0x10000, 0x1000};
static const esp_partition_t* found = &dump_area;
static uint32_t erased = 0;   // a bit for every sector
static int guarded = 0, writes = 0, breaks_at = -1;
static const esp_partition_t* esp_partition_find_first(int type, int subtype, const char* label) {
  assert(type == 1 && subtype == 3 && !label);
  return found;
}
namespace Device {
enum class StorageWrite { Long, SmallFiles, Brief };
struct ScopedStorageWrite {
  explicit ScopedStorageWrite(StorageWrite kind) { assert(kind == StorageWrite::SmallFiles); ++guarded; }
  ~ScopedStorageWrite() { --guarded; }
};
}
static int esp_partition_erase_range(const esp_partition_t* part, size_t at, size_t size) {
  assert(part == found && guarded == 1 && size == 0x1000 && at % 0x1000 == 0 && at < part->size);
  if (breaks_at == static_cast<int>(at / 0x1000)) return 0x103;
  erased |= 1u << (at / 0x1000);
  return ESP_OK;
}
static int esp_partition_write(const esp_partition_t*, size_t at, const void* data, size_t size) {
  assert(guarded == 1 && at == 0 && size == 16 && *static_cast<const uint32_t*>(data) == 0xFFFFFFFF);
  ++writes;
  return ESP_OK;
}
static void delay(int) {}
static int esp_core_dump_get_summary(esp_core_dump_summary_t* s) {
  ++summaries;
  if (!readable) return -1;
  std::snprintf(s->exc_task, sizeof(s->exc_task), "loopTask");
  s->exc_pc = 0x4ff12345;
  return 0;
}
${state}
${fn('hasCoreDump')}
${fn('coreDumpErased')}
${fn('eraseCoreDump')}
${fn('coreDumpSummaryLine')}
int main() {
  for (int page = 0; page < 3; ++page) {
    assert(hasCoreDump());
    assert(coreDumpSummaryLine() == "task=loopTask pc=0x4ff12345 mcause=0x0");
  }
  assert(checks == 1 && summaries == 1);
  assert(eraseCoreDump() == ESP_OK && erased == 0xFFFF && writes == 1 && guarded == 0);
  assert(!hasCoreDump() && coreDumpSummaryLine().empty() && checks == 1);
  // The next start asks again; none stored asks once as well.
  g_stored_dump = StoredDump::Unknown;
  stored = false;
  for (int page = 0; page < 3; ++page) assert(!hasCoreDump() && coreDumpSummaryLine().empty());
  assert(checks == 2 && summaries == 1);
  // A dump whose summary cannot be read keeps its section without the line.
  g_stored_dump = StoredDump::Unknown;
  stored = true;
  readable = false;
  assert(hasCoreDump() && coreDumpSummaryLine().empty() && checks == 3);
  // An error stops it; without its first sector the dump is gone all the same.
  breaks_at = 0;
  assert(eraseCoreDump() == 0x103 && hasCoreDump());
  breaks_at = 3;
  assert(eraseCoreDump() == 0x103 && !hasCoreDump() && writes == 1 && guarded == 0);
  found = nullptr;
  assert(eraseCoreDump() == ESP_ERR_NOT_FOUND);
}
`,
});
if (out !== null) console.log('Core dump: checked once per run, gone after the erase button');
