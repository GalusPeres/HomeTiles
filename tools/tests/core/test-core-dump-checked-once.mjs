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
assert.match(erase, /esp_core_dump_image_erase\(\);\n {2}if \(err != ESP_OK\) \{[^}]*\}\n {2}CrashLog::coreDumpErased\(\);/);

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
${fn('coreDumpSummaryLine')}
int main() {
  for (int page = 0; page < 3; ++page) {
    assert(hasCoreDump());
    assert(coreDumpSummaryLine() == "task=loopTask pc=0x4ff12345 mcause=0x0");
  }
  assert(checks == 1 && summaries == 1);
  coreDumpErased();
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
}
`,
});
if (out !== null) console.log('Core dump: checked once per run, gone after the erase button');
