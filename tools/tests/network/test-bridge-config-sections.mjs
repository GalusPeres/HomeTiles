// A configuration from the Bridge held the panel for 60 to 100 ms (user logs
// 2026-10-11): for each of its 20 lists the rest of the message was copied,
// each name rebuilt the whole map of names, and comparing two equal lists
// copied every line for every line. The functions as they were, kept here, and
// the new ones must give the same lists, maps and answers for random messages
// with spaces, empty names, repeated and differently written entities and cut
// off ends.
import assert from 'node:assert/strict';
import {readRepoFile} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const source = readRepoFile('src/network/bridge/ha_bridge_config.cpp').replace(/\r\n?/g, '\n');
assert.doesNotMatch(source, /Section\(json\.substring\((?!energy_idx)/, 'no copy of the message per list');
const functions = cppFunctionDefinitions(source);
const fn = name => functions.find(f => f.name === name)?.source ?? assert.fail(name);

const former = String.raw`
static bool sensorExistsInListBefore(const String& list, const String& candidate) {
  if (!candidate.length()) return true;
  int start = 0;
  while (start < list.length()) {
    int end = list.indexOf('\n', start);
    if (end < 0) end = list.length();
    String line = list.substring(start, end);
    line.trim();
    if (line.equalsIgnoreCase(candidate)) {
      return true;
    }
    start = end + 1;
  }
  return false;
}
static void parseArraySectionBefore(const String& body, String& out) {
  int start = body.indexOf('[');
  int end = body.indexOf(']', start);
  if (start < 0 || end < start) {
    out = "";
    return;
  }
  String result;
  String list = body.substring(start + 1, end);
  int pos = 0;
  while (pos < list.length()) {
    int q1 = list.indexOf('"', pos);
    if (q1 < 0) break;
    int q2 = list.indexOf('"', q1 + 1);
    if (q2 < 0) break;
    String value = list.substring(q1 + 1, q2);
    value.trim();
    if (value.length()) {
      if (result.length()) result += '\n';
      result += value;
    }
    pos = q2 + 1;
  }
  out = result;
}
static void parseObjectSectionBefore(const String& body, String& out) {
  int start = body.indexOf('{');
  int end = findMatchingJsonObjectEnd(body, start);
  if (start < 0 || end < start) {
    out = "";
    return;
  }
  String result;
  String obj = body.substring(start + 1, end);
  int pos = 0;
  while (pos < obj.length()) {
    int k1 = obj.indexOf('"', pos);
    if (k1 < 0) break;
    int k2 = obj.indexOf('"', k1 + 1);
    if (k2 < 0) break;
    String key = obj.substring(k1 + 1, k2);
    int colon = obj.indexOf(':', k2);
    if (colon < 0) break;
    int v1 = obj.indexOf('"', colon);
    if (v1 < 0) break;
    int v2 = obj.indexOf('"', v1 + 1);
    if (v2 < 0) break;
    String value = obj.substring(v1 + 1, v2);
    key.trim();
    value.trim();
    if (key.length() && value.length()) {
      if (result.length()) result += '\n';
      result += key + "=" + value;
    }
    pos = v2 + 1;
  }
  out = result;
}
static bool extractStringFieldBefore(const String& object, const char* key, String& out) {
  if (!key || !*key) return false;
  String pattern = String("\"") + key + "\"";
  int idx = object.indexOf(pattern);
  if (idx < 0) return false;
  int colon = object.indexOf(':', idx);
  if (colon < 0) return false;
  int q1 = object.indexOf('"', colon);
  if (q1 < 0) return false;
  int q2 = object.indexOf('"', q1 + 1);
  if (q2 < 0) return false;
  out = object.substring(q1 + 1, q2);
  out = decodeJsonEscapes(out);
  out.trim();
  return out.length() > 0;
}
static void upsertKeyValueMapBefore(String& text, const String& key, const String& value) {
  if (!key.length() || !value.length()) return;

  // Same allocation-per-line problem as lookupKeyValue() above (2 substring()
  // calls per scanned line), except this one also rebuilds the whole map on
  // every call -- parseEnergySection() calls this up to 3x per entry, so with
  // sensor_values_map-sized maps a single call could itself be a large block.
  // Scan the raw buffer for the matching line; only allocate a substring for
  // lines that get copied through unchanged (one call per kept line instead
  // of two), and reserve the output buffer once instead of growing it
  // incrementally.
  const char* buf = text.c_str();
  const int len = static_cast<int>(text.length());
  const char* key_buf = key.c_str();
  const int key_len = static_cast<int>(key.length());

  String newMap;
  newMap.reserve(static_cast<unsigned int>(len) + key.length() + value.length() + 2);
  bool found = false;

  int line_start = 0;
  while (line_start < len) {
    int line_end = line_start;
    while (line_end < len && buf[line_end] != '\n') ++line_end;

    int eq = line_start;
    while (eq < line_end && buf[eq] != '=') ++eq;

    bool is_match = false;
    if (eq > line_start && eq < line_end) {
      int lhs_start = line_start;
      int lhs_end = eq;
      while (lhs_start < lhs_end && isspace(static_cast<unsigned char>(buf[lhs_start]))) ++lhs_start;
      while (lhs_end > lhs_start && isspace(static_cast<unsigned char>(buf[lhs_end - 1]))) --lhs_end;
      is_match = (lhs_end - lhs_start == key_len && strncasecmp(buf + lhs_start, key_buf, key_len) == 0);
    }

    if (is_match) {
      if (newMap.length()) newMap += '\n';
      newMap += key;
      newMap += '=';
      newMap += value;
      found = true;
    } else if (line_end > line_start) {
      if (newMap.length()) newMap += '\n';
      newMap += text.substring(line_start, line_end);
    }

    line_start = line_end + 1;
  }

  if (!found) {
    if (newMap.length()) newMap += '\n';
    newMap += key;
    newMap += '=';
    newMap += value;
  }

  text = newMap;
}
static void parseEntityNameSectionBefore(const String& body, const char* key, String& names) {
  if (!key || !*key) return;
  String pattern = String("\"") + key + "\"";
  int meta_idx = body.indexOf(pattern);
  if (meta_idx < 0) return;
  int array_start = body.indexOf('[', meta_idx);
  int array_end = findMatchingJsonArrayEnd(body, array_start);
  if (array_start < 0 || array_end < array_start) return;

  String segment = body.substring(array_start + 1, array_end);
  int obj_start = segment.indexOf('{');
  while (obj_start >= 0) {
    int obj_end = findMatchingJsonObjectEnd(segment, obj_start);
    if (obj_end < 0) break;
    String object = segment.substring(obj_start, obj_end + 1);
    String entity;
    String name;
    if (extractStringFieldBefore(object, "entity_id", entity) &&
        extractStringFieldBefore(object, "name", name)) {
      upsertKeyValueMapBefore(names, entity, name);
    }
    obj_start = segment.indexOf('{', obj_end + 1);
  }
}
static bool listEqualsIgnoringOrderBefore(const String& a, const String& b) {
  if (countListEntries(a) != countListEntries(b)) return false;

  int start = 0;
  while (start < a.length()) {
    int end = a.indexOf('\n', start);
    if (end < 0) end = a.length();
    String line = normalizeLineLocal(a.substring(start, end));
    if (line.length() && !sensorExistsInListBefore(b, line)) {
      return false;
    }
    start = end + 1;
  }

  start = 0;
  while (start < b.length()) {
    int end = b.indexOf('\n', start);
    if (end < 0) end = b.length();
    String line = normalizeLineLocal(b.substring(start, end));
    if (line.length() && !sensorExistsInListBefore(a, line)) {
      return false;
    }
    start = end + 1;
  }

  return true;
}
static bool mapEqualsIgnoringOrderBefore(const String& a, const String& b) {
  if (countMapEntries(a) != countMapEntries(b)) return false;

  int start = 0;
  while (start < a.length()) {
    int end = a.indexOf('\n', start);
    if (end < 0) end = a.length();
    String line = normalizeLineLocal(a.substring(start, end));
    if (line.length()) {
      int eq = line.indexOf('=');
      if (eq > 0) {
        String key = line.substring(0, eq);
        String value = line.substring(eq + 1);
        key.trim();
        value.trim();
        if (key.length()) {
          String other = lookupKeyValue(b, key);
          if (!other.equals(value)) {
            return false;
          }
        }
      }
    }
    start = end + 1;
  }

  start = 0;
  while (start < b.length()) {
    int end = b.indexOf('\n', start);
    if (end < 0) end = b.length();
    String line = normalizeLineLocal(b.substring(start, end));
    if (line.length()) {
      int eq = line.indexOf('=');
      if (eq > 0) {
        String key = line.substring(0, eq);
        String value = line.substring(eq + 1);
        key.trim();
        value.trim();
        if (key.length()) {
          String other = lookupKeyValue(a, key);
          if (!other.equals(value)) {
            return false;
          }
        }
      }
    }
    start = end + 1;
  }

  return true;
}
`;

const harness = String.raw`
#ifdef __clang__
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#else
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#ifdef _WIN32
#include <string.h>
#define strncasecmp _strnicmp
#else
#include <string.h>
#include <strings.h>
#endif
#include "src/core/json_scan.h"
class String : public std::string {
 public:
  using std::string::string; using std::string::operator=;
  String() = default; String(const std::string& v) : std::string(v) {}
  unsigned length() const { return static_cast<unsigned>(size()); }
  int indexOf(char c, int from = 0) const { auto p = find(c, std::max(0, from)); return p == npos ? -1 : static_cast<int>(p); }
  int indexOf(const String& s, int from = 0) const { auto p = find(s, std::max(0, from)); return p == npos ? -1 : static_cast<int>(p); }
  String substring(int a) const { return static_cast<size_t>(a) >= size() ? String() : String(substr(a)); }
  String substring(int a, int b) const { return static_cast<size_t>(a) >= size() || b <= a ? String() : String(substr(a, b - a)); }
  char charAt(unsigned i) const { return i < size() ? (*this)[i] : 0; }
  bool equals(const String& o) const { return *this == o; }
  bool equalsIgnoreCase(const String& o) const { return size() == o.size() && strncasecmp(c_str(), o.c_str(), size()) == 0; }
  void toLowerCase() { for (char& c : *this) c = static_cast<char>(tolower(static_cast<unsigned char>(c))); }
  void replace(const char* a, const char* b) { for (size_t p = find(a); p != npos; p = find(a, p)) std::string::replace(p, strlen(a), b); }
  void trim() { size_t a = 0, b = size(); while (a < b && isspace(static_cast<unsigned char>((*this)[a]))) ++a; while (b > a && isspace(static_cast<unsigned char>((*this)[b - 1]))) --b; *this = String(substr(a, b - a)); }
};
struct KeyValueUpdate { String key; String value; };
static String decodeJsonEscapes(const String& value) { return value; }  // unchanged
${['normalizeLineLocal', 'countListEntries', 'countMapEntries', 'lookupKeyValue', 'findMatchingJsonObjectEnd', 'findMatchingJsonArrayEnd',
  'sensorExistsInList', 'parseArraySection', 'parseObjectSection', 'extractStringField', 'noteUpdate', 'upsertKeyValueMapBatch',
  'parseEntityNameSection', 'listEqualsIgnoringOrder', 'mapEqualsIgnoringOrder'].map(fn).join('\n')}
${former}
static uint32_t g_random = 5;
static uint32_t rnd(uint32_t below) { g_random = g_random * 1664525u + 1013904223u; return (g_random >> 9) % below; }
static String entity() {
  static const char* kKinds[] = {"light.", "Light.", "cover.", "sensor.", " switch."};
  return String(kKinds[rnd(5)]) + std::string(1, static_cast<char>('a' + rnd(6))) + (rnd(6) ? "" : " ");
}
static String message() {
  static const char* kLists[] = {"lights", "covers", "sensors", "locks"};
  static const char* kMeta[] = {"cover_meta", "lock_meta"};
  String out = "{";
  for (const char* list : kLists) {
    if (!rnd(5)) continue;
    out += String("\"") + list + "\"" + (rnd(2) ? ": [" : ":[");
    const uint32_t count = rnd(9);
    for (uint32_t i = 0; i < count; ++i) out += String(i ? "," : "") + "\"" + (rnd(8) ? entity() : String()) + "\"";
    out += "],";
  }
  for (const char* meta : kMeta) {
    if (!rnd(5)) continue;
    out += String("\"") + meta + "\":[";
    const uint32_t count = rnd(9);
    for (uint32_t i = 0; i < count; ++i) {
      out += String(i ? "," : "") + "{\"entity_id\":\"" + entity() + "\"" + (rnd(5) ? String(",\"name\":\"N") + std::to_string(rnd(40)) + "\"" : String(",\"name\":\"\"")) + "}";
    }
    out += "],";
  }
  out += "\"scene_map\":{\"evening\": \"scene.evening\",\"b\":\"scene.b\"}}";
  return rnd(12) ? out : String(out.substr(0, rnd(static_cast<uint32_t>(out.size()))));
}
static String list_text() {
  String out;
  const uint32_t count = rnd(6);
  for (uint32_t i = 0; i < count; ++i) out += String(i ? "\n" : "") + (rnd(9) ? entity() : String());
  return out;
}
int main() {
  long compared = 0, equal_lists = 0;
  for (int round = 0; round < 40000; ++round) {
    const String json = message();
    for (const char* key : {"\"lights\"", "\"covers\"", "\"sensors\"", "\"locks\"", "\"scene_map\""}) {
      const int at = json.indexOf(key);
      if (at < 0) continue;
      String now = "x", then = "x";
      if (key[2] == 'c' && key[1] == 's') { parseObjectSection(json, at, now); parseObjectSectionBefore(json.substring(at), then); }
      else { parseArraySection(json, at, now); parseArraySectionBefore(json.substring(at), then); }
      ++compared;
      if (now != then) { printf("%s in %s\n<%s>\n<%s>\n", key, json.c_str(), now.c_str(), then.c_str()); return 1; }
    }
    String names = rnd(2) ? "light.a=Old\ncover.b=Old b\nx=y" : "", names_before = names;
    for (const char* key : {"cover_meta", "lock_meta"}) {
      parseEntityNameSection(json, key, names);
      parseEntityNameSectionBefore(json, key, names_before);
    }
    ++compared;
    if (names != names_before) { printf("names of %s\n<%s>\n<%s>\n", json.c_str(), names.c_str(), names_before.c_str()); return 1; }
    const String a = list_text(), b = rnd(3) ? list_text() : a, one = entity();
    ++compared;
    const bool same = listEqualsIgnoringOrder(a, b);
    equal_lists += same;
    if (sensorExistsInList(a, one) != sensorExistsInListBefore(a, one) || same != listEqualsIgnoringOrderBefore(a, b)) {
      printf("lists <%s> <%s> %s\n", a.c_str(), b.c_str(), one.c_str());
      return 1;
    }
  }
  const String map = "a=1\nb=2", turned = "b=2\na=1", other = "a=1\nb=3";
  for (const String& to : {map, turned, other}) {
    if (mapEqualsIgnoringOrder(map, to) != mapEqualsIgnoringOrderBefore(map, to)) return 1;
  }
  printf("{\"compared\":%ld,\"equal_lists\":%ld}\n", compared, equal_lists);
  return 0;
}
`;
const out = compileAndRun({label: 'bridge config sections', harness});
if (out !== null) {
  const run = JSON.parse(out.trim().split('\n').at(-1));
  assert.ok(run.compared > 200000 && run.equal_lists > 1000, JSON.stringify(run));
  console.log(`PASS: a Bridge configuration is read as before ${JSON.stringify(run)}`);
}
