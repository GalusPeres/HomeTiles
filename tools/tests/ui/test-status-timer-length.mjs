// The status card's Timer tab keeps the length set on its rollers across a
// restart (user 2026-12-13: after a restart it was back at 5 min). The
// length is read once before the tab first shows it and stored when the tab
// goes, only when it changed (one flash write per change, never per roller
// tick).
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const card = fs.readFileSync(path.join(root, 'src/ui/status/status_menu.cpp'), 'utf8').replace(/\r\n?/g, '\n');

const section = (from, to) => {
  const start = card.indexOf(from);
  assert.ok(start >= 0, `missing: ${from}`);
  const end = card.indexOf(to, start + from.length);
  assert.ok(end > start, `missing after ${from}: ${to}`);
  return card.slice(start, end);
};

// Default 5 min, stored in seconds under its own key.
assert.match(card, /#include <Preferences\.h>/);
assert.match(card, /int g_length\[kFieldCount\] = \{0, 5, 0\};/);
assert.match(card, /constexpr const char\* kLengthPrefsNamespace = "status_card";/);
assert.match(card, /constexpr const char\* kLengthPrefsKey = "timer_len";/);

// Read once; a missing or out-of-range value keeps the default.
const load = section('void load_length() {', '\n}\n');
assert.match(load, /if \(g_length_loaded\) return;\s*g_length_loaded = true;/);
assert.match(load, /prefs\.begin\(kLengthPrefsNamespace, true\)/);
assert.match(load, /prefs\.getUInt\(kLengthPrefsKey, 0\)/);
assert.match(load, /if \(!seconds \|\| seconds > voice_timer::kMaxSeconds \|\|\s*seconds \/ 3600u >= static_cast<uint32_t>\(kFieldLimit\[0\]\)\) \{\s*return;/);
assert.match(load, /g_length\[0\] = static_cast<int>\(seconds \/ 3600u\);\s*g_length\[1\] = static_cast<int>\(seconds \/ 60u % 60u\);\s*g_length\[2\] = static_cast<int>\(seconds % 60u\);/);

// Stored only when it changed, never 0.
const save = section('void save_length() {', '\n}\n');
assert.match(save, /if \(!g_length_loaded\) return;/);
assert.match(save, /if \(!seconds \|\| seconds == g_length_stored\) return;/);
assert.match(save, /prefs\.putUInt\(kLengthPrefsKey, seconds\);/);

// Read before the rollers show it; stored whenever the tab goes.
const timer = section('void build_timer(', 'void build_bottom(');
assert.ok(timer.indexOf('load_length();') >= 0 && timer.indexOf('load_length();') < timer.indexOf('length_roller('),
          'the Timer tab reads the kept length before its rollers');
assert.match(section('void teardown() {', '\n}\n'), /\n  save_length\(\);$/);
// Start uses the same length.
assert.match(card, /void on_start\(lv_event_t\*\) \{\s*start_timer\(length_seconds\(\)\);\s*\}/);

console.log('status card timer length is kept');
