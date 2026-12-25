// The Web Admin's page and folder answers escape 240 KB of HTML into JSON.
// That was done one character at a time into a growing String; EscapedText
// (web_admin_utils.h) hands it over in parts. The text stays the same.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const read = (file) => readRepoFile(file).replace(/\r\n/g, '\n');
const header = read('src/web/server/web_admin_utils.h');
const collector = header.slice(header.indexOf('class EscapedText {'), header.indexOf('};', header.indexOf('class EscapedText {')) + 2);
const fn = (file, name) => cppFunctionDefinitions(read(file)).find((item) => item.name === name)?.source;
const html = fn('src/web/server/web_admin_utils.cpp', 'appendHtmlEscaped'), json = fn('src/web/server/handlers/web_admin_handler_utils.cpp', 'appendJsonEscaped');
assert.ok(collector.includes('part_[256]') && html && json);
const texts = ['', 'a', '<b>"A & B"</b>', 'line\r\n\tnext \\ "x"', 'ä€😀 <', 'x'.repeat(255) + '"', 'x'.repeat(256) + '&', '"'.repeat(700), 'x'.repeat(254) + '\\"', '<div class="tile" data-x="1">\n'.repeat(40)];
const out = compileAndRun({
  label: 'escaped text',
  harness: `#include <cstddef>
#include <cstdio>
#include <string>
struct String {
  std::string t;
  explicit String(std::string s) : t(std::move(s)) {}
  size_t length() const { return t.size(); }
  const char* c_str() const { return t.c_str(); }
  bool concat(const char* s, unsigned int n) { t.append(s, n); ++parts; return true; }
  int parts = 0;
};
${collector}
${html}
${json}
int main() {
  const char* texts[] = {${texts.map((t) => JSON.stringify(t).replace(/[\u0080-\uffff]/g, (c) => c)).join(',\n    ')}};
  for (const char* text : texts) {
    String h(std::string("=")), j(std::string("="));
    appendHtmlEscaped(h, String(text)); appendJsonEscaped(j, String(text));
    for (const String* s : {&h, &j}) { for (unsigned char c : s->t) std::printf("%02x", c); std::printf(" %d\\n", s->parts); }
  }
}
`,
});
if (out !== null) {
  const lines = out.trim().split('\n').map((line) => line.split(' '));
  const hex = (t) => Buffer.from('=' + t, 'utf8').toString('hex');
  texts.forEach((text, i) => {
    assert.equal(lines[i * 2][0], hex(text.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;').replace(/"/g, '&quot;')), `HTML ${i}`);
    assert.equal(lines[i * 2 + 1][0], hex(text.replace(/[\\"]/g, (c) => '\\' + c).replace(/\n/g, '\\n').replace(/\r/g, '\\r').replace(/\t/g, '\\t')), `JSON ${i}`);
    assert.ok(Number(lines[i * 2 + 1][1]) <= Math.ceil((lines[i * 2 + 1][0].length / 2) / 256) + 1, `in parts ${i}`);
  });
}
console.log(`escaped text: ${texts.length} texts, HTML and JSON`);
