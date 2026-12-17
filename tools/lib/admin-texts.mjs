// The Web Admin's browser texts as the firmware sends them: the keys of
// web_admin_scripts.cpp with the values of the real language tables.
import assert from 'node:assert/strict';

import {readRepoFile} from './admin-source.mjs';
import {compileAndRun} from './cpp-host.mjs';

// {de: {key: text}, en: {...}, ...} for every key that begins with `prefix`;
// null when this computer has no C++ compiler (compileAndRun says so).
export function adminTexts(prefix) {
  const scripts = readRepoFile('src', 'web', 'server', 'render', 'web_admin_scripts.cpp');
  const entries = [...scripts.matchAll(/appendJsEntry\("(\w+)", tr\.(\w+)\);/g)]
    .filter(([, key]) => key.startsWith(prefix));
  assert.ok(entries.length, `no Web Admin text begins with ${prefix}`);
  const source = readRepoFile('src', 'core', 'i18n', 'i18n.cpp').replace(/\r\n/g, '\n');
  const tables = source.slice(source.indexOf('namespace i18n {'), source.indexOf('static size_t find_language_index('));
  assert.ok(tables.includes('kLanguages[] = {'), 'the language tables');
  const output = compileAndRun({
    label: 'Web Admin texts',
    files: {'Arduino.h': '#pragma once\n#include <cstddef>\n#include <cstdint>\nclass String {};\n'},
    harness: `#include <cstdio>
#include "src/core/i18n/i18n.h"
#ifdef __clang__
#pragma clang diagnostic ignored "-Wunused-const-variable"
#endif
${tables}
}  // namespace i18n
static void text(const char* key, const char* value) {
  std::printf("%s\\t", key);
  for (const char* p = value ? value : ""; *p; ++p) *p == '\\n' ? std::printf("\\\\n") : std::printf("%c", *p);
  std::printf("\\n");
}
int main() {
  for (const auto& language : i18n::kLanguages) {
    const i18n::Strings& tr = *language.strings;
    std::printf("=%s\\n", language.locale->code);
${entries.map(([, key, member]) => `    text("${key}", tr.${member});`).join('\n')}
  }
}
`});
  if (output === null) return null;
  const languages = {};
  let current;
  for (const line of output.split('\n').filter(Boolean)) {
    if (line.startsWith('=')) { current = languages[line.slice(1)] = {}; continue; }
    const [key, value] = line.split('\t');
    current[key] = value.replaceAll('\\n', '\n');
  }
  return languages;
}
