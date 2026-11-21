// Issue #165: a Sensor tile with decimals set showed a text state such as
// the time "35:15" as "35.00". The formatters only checked that the state
// started with a number. A state that is not a whole number stays as it is,
// on the panel (tile, popup, Web Admin page) and in the browser preview alike.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';

import {extractDeliveredFunction, repoRoot} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const read = (relative) => fs.readFileSync(path.join(repoRoot, relative), 'utf8');

// [language, decimals (255 = as it comes), state, shown]
const cases = [
  ['de', 2, '35:15', '35:15'],
  ['en', 2, '35:15', '35:15'],
  ['de', 255, '35:15', '35:15'],
  ['de', 2, '4, 7, 9m', '4, 7, 9m'],
  ['de', 2, '1.2.3', '1.2.3'],
  ['de', 2, '12 kWh', '12 kWh'],
  ['de', 2, '22.91', '22,91'],
  ['en', 2, '22.91', '22.91'],
  ['de', 1, '22.96', '23,0'],
  ['en', 0, '21.46', '21'],
  ['de', 2, ' 7 ', '7,00'],
  ['de', 2, '21,5', '21,50'],
  ['de', 255, '22.91', '22,91'],
  ['en', 255, '22,91', '22.91'],
];

// ---- Panel: the real i18n functions ----------------------------------------
const i18nSource = read('src/core/i18n/i18n.cpp');
const definitions = cppFunctionDefinitions(i18nSource);
const definition = (name) => {
  const found = definitions.find((entry) => entry.name === name);
  assert.ok(found, `i18n.cpp must define ${name}`);
  return found.source;
};
const harness = String.raw`
#include <cctype>
#include <cmath>
#include <math.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
using std::isfinite;
// The few Arduino String members the number helpers use.
struct String {
  std::string s;
  String() = default;
  String(const char* value) : s(value ? value : "") {}
  String(float value, unsigned digits) {
    char text[64];
    std::snprintf(text, sizeof(text), "%.*f", static_cast<int>(digits), static_cast<double>(value));
    s = text;
  }
  const char* c_str() const { return s.c_str(); }
  unsigned length() const { return static_cast<unsigned>(s.size()); }
  void trim() {
    const size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) { s.clear(); return; }
    s = s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
  }
  void replace(const char* from, const char* to) {
    const std::string a(from), b(to);
    for (size_t at = s.find(a); at != std::string::npos; at = s.find(a, at + b.size())) s.replace(at, a.size(), b);
  }
  bool endsWith(const char* tail) const {
    const std::string t(tail);
    return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
  }
  void remove(unsigned index) { s.erase(index); }
};
namespace i18n {
struct LocaleProfile { const char* decimal_separator; };
const LocaleProfile& locale(const char* code) {
  static const LocaleProfile de{","}, en{"."};
  return code && code[0] == 'd' ? de : en;
}
String format_number(const char* language_code, float value, uint8_t decimals, bool trim_trailing_zeros = false);
${definition('parse_plain_number')}
${definition('localize_numeric_text')}
${definition('format_number')}
${definition('format_decimals')}
}
int main() {
  std::string language, decimals, state;
  while (std::getline(std::cin, language, '\t') && std::getline(std::cin, decimals, '\t') &&
         std::getline(std::cin, state)) {
    std::cout << i18n::format_decimals(language.c_str(), String(state.c_str()),
                                       static_cast<uint8_t>(std::stoi(decimals))).s << "\n";
  }
}
`;
const output = compileAndRun({
  label: 'Sensor decimals text states',
  harness,
  input: cases.map(([language, decimals, state]) => `${language}\t${decimals}\t${state}\n`).join(''),
});
if (output !== null) {
  const shown = output.split('\n');
  cases.forEach(([language, decimals, state, expected], index) => {
    assert.equal(shown[index], expected, `panel ${language} decimals ${decimals}: "${state}"`);
  });
}

// Every panel formatter takes that one function: the tile, the Sensor popup
// and both Web Admin page builders.
const applyBody = (file) => {
  const found = cppFunctionDefinitions(read(file)).find((entry) => entry.name === 'apply_decimals');
  assert.ok(found, `${file} must define apply_decimals`);
  return found.body;
};
for (const file of ['src/tiles/runtime/tile_renderer.cpp', 'src/ui/popups/sensor/sensor_popup.cpp']) {
  const body = applyBody(file);
  assert.match(body, /i18n::format_decimals\(/, `${file} formats through i18n::format_decimals`);
  assert.doesNotMatch(body, /strtof/, `${file} has no own number parser`);
}
const adminPage = read('src/web/server/render/web_admin_html.cpp');
const lambdas = [...adminPage.matchAll(/auto formatSensorValue = \[\]\(const String& raw, uint8_t decimals\) -> String \{([\s\S]*?)\n  \};/g)];
assert.equal(lambdas.length, 2, 'both Web Admin page builders format sensor values');
for (const [, body] of lambdas) {
  assert.match(body, /i18n::format_decimals\(/);
  assert.doesNotMatch(body, /strtof/);
}

// ---- Browser preview: the delivered functions ------------------------------
for (const [locale, language] of [['de-DE', 'de'], ['en-US', 'en']]) {
  const formatSensorValue = new Function(`
    const APP_LOCALE = '${locale}';
    ${extractDeliveredFunction('formatLocalizedNumber')}
    ${extractDeliveredFunction('localizeNumericText')}
    ${extractDeliveredFunction('formatSensorValue')}
    return formatSensorValue;`)();
  for (const [caseLanguage, decimals, state, expected] of cases) {
    if (caseLanguage !== language) continue;
    assert.equal(formatSensorValue(state, decimals === 255 ? -1 : decimals), expected,
      `preview ${language} decimals ${decimals}: "${state}"`);
  }
}

// The empty Decimals field shows no grey "1": empty means the state as it
// comes, as its label says.
const sensorHtml = read('src/types/sensor/web_html.cpp');
assert.match(sensorHtml, /_sensor_decimals" min="0" max="6" step="1">/);
assert.doesNotMatch(sensorHtml, /_sensor_decimals"[^>]*placeholder/);

console.log('Sensor decimals keep text states (#165): PASS');
