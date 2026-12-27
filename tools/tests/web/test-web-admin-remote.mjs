// Pages and tiles from Home Assistant (user 2026-12-27: Claude builds a page):
// the Bridge's requests run through the Web Admin's own handlers, only the
// listed ones, changes only with the switch, never over an MQTT broker, and
// an answer never lands in a browser that is still connected.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';

import {repoRoot} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const read = file => fs.readFileSync(path.join(repoRoot, file), 'utf8').replace(/\r\n/g, '\n');
const remote = read('src/web/server/handlers/web_admin_remote.cpp');

// --- What Home Assistant may ask -------------------------------------------------
const table = remote.slice(remote.indexOf('constexpr Route kRoutes[]'), remote.indexOf('};', remote.indexOf('constexpr Route kRoutes[]')));
const routes = [...table.matchAll(/\{"([^"]+)", HTTP_(GET|POST), ([^,]+), (true|false)\}/g)]
  .map(([, url, method, run, changes]) => ({url, method, run, changes: changes === 'true'}));
assert.deepEqual(routes.map(({url, method}) => `${method} ${url}`).sort(), [
  'GET /api/dashboard', 'GET /api/folders', 'GET /api/layouts', 'GET /api/screensaver', 'GET /api/tiles',
  'POST /api/dashboard/show', 'POST /api/layouts', 'POST /api/screensaver', 'POST /api/screenshot', 'POST /api/tiles',
  'POST /api/tiles/move', 'POST /api/tiles/together'],
  'a new entry needs a thought: never passwords, the network, files, updates or the pairing');
for (const {url, method, run, changes} of routes) {
  assert.equal(changes, method === 'POST' && url !== '/api/screenshot', `${method} ${url} needs the switch when it changes something`);
  // Bringing a page up writes nothing, but it is the user's display: the switch.
  if (changes && url !== '/api/dashboard/show') {
    assert.match(run, /^store</, `${url} writes flash: the camera waits like in the browser's way`);
  }
}
// The browser's routes to the same handlers hold the camera off too.
const server = read('src/web/server/web_admin.cpp');
for (const {run} of routes.filter(route => route.run.startsWith('store<'))) {
  // Several tiles with one save: only Home Assistant asks for it.
  if (run.includes('::handleSaveTilesTogether>')) {
    assert.doesNotMatch(server, /handleSaveTilesTogether/);
    continue;
  }
  const handler = run.match(/::(handle\w+)/)[1];
  assert.match(server, new RegExp(`guarded\\(withStorageHold\\(\\[this\\]\\(\\) \\{ this->${handler}\\(\\); \\}\\)\\)`), `${handler} in the browser`);
}

const receive = remote.slice(remote.indexOf('bool handleMqttMessage('), remote.indexOf('void service('));
const at = text => { const i = receive.indexOf(text); assert.ok(i > 0, text); return i; };
assert.ok(at('!networkManager.linkConfigured()') < at('deserializeJson'), 'an MQTT broker is not Home Assistant');
assert.ok(at('valid_id(') < at('for (const Route& known : kRoutes)'), 'the id becomes a topic');
assert.ok(at('route->changes && !configManager.getConfig().ha_setup') < at('new (std::nothrow) Request()'), 'refused before it waits');
assert.match(read('src/network/mqtt/mqtt_handlers.cpp'), /if \(networkManager\.linkConfigured\(\)\) \{\s*const char\* dashboard_topic = web_admin_remote::commandTopic\(\);/);

// --- The switch: off from the start ------------------------------------------------
const config = read('src/core/config/config_manager.cpp');
assert.match(read('src/core/config/config_manager.h'), /bool ha_setup = false;/);
assert.equal([...config.matchAll(/config\.ha_setup = false;/g)].length, 2, 'after a reset too');
assert.match(config, /prefs\.getBool\("ha_setup", false\)/);

// --- A folder's PIN stays on the panel ---------------------------------------------
const sources = ['web_admin_tiles.cpp', 'web_admin_screensaver.cpp', 'web_admin_diagnostics.cpp']
  .flatMap(file => cppFunctionDefinitions(read('src/web/server/handlers/' + file)));
let pins = 0;
for (const {run} of routes) {
  const name = run.match(/::(handle\w+)/)?.[1];
  if (!name) continue;
  const body = sources.find(one => one.name === name || one.name === 'WebAdminServer::' + name)?.source;
  assert.ok(body, `${name} is found`);
  const asked = [...body.matchAll(/getFolderPin\(/g)].length;
  assert.equal([...body.matchAll(/!web_admin_auth::storedSecretsHidden\(\) && !server\.remote\(\) &&\s*tileConfig\.getFolderPin\(/g)].length, asked,
    `${name} gives no PIN to Home Assistant`);
  pins += asked;
}
assert.equal(pins, 2, 'both answers that carry one were looked at');

// --- The server that answers into memory, run ----------------------------------------
// The core's own code for the request headers, the same the panels are built
// with: it keeps a list of wanted headers from the start on, and an answer to
// Home Assistant had thrown it away. The next browser restarted the panel
// (Guition S3, user log 2026-12-27).
const core = cppFunctionDefinitions(
  ['WebServer.cpp', 'Parsing.cpp'].map(file => read('pc/third_party/arduino-esp32/WebServer/' + file)).join('\n'));
const headerCode = ['collectAllHeaders', 'collectHeaders', '_clearRequestHeaders', '_collectHeader'].map(name => {
  const found = core.filter(one => one.name === 'WebServer::' + name);
  assert.equal(found.length, 1, name);
  return 'inline ' + found[0].source;
}).join('\n');
const said = compileAndRun({label: 'Admin server without a browser', files: {
  'esp_heap_caps.h': `#pragma once
#include <cstdint>
#include <cstdlib>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
inline void* heap_caps_realloc(void* old, size_t size, int) { return realloc(old, size); }
`,
  // The core's class where the answer passes through it.
  'WebServer.h': `#pragma once
#include <cassert>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <map>
#include <string>
typedef const char* PGM_P;
#define FPSTR(text) text
#define log_v(...)
#define AUTHORIZATION_HEADER "Authorization"
#define ETAG_HEADER "If-None-Match"
struct String : std::string {
  using std::string::string;
  String() {}
  String(const std::string& s) : std::string(s) {}
  bool equalsIgnoreCase(const String& other) const {
    if (size() != other.size()) return false;
    for (size_t i = 0; i < size(); ++i) if (std::tolower((*this)[i]) != std::tolower(other[i])) return false;
    return true;
  }
};
enum HTTPMethod { HTTP_ANY, HTTP_GET, HTTP_POST };
#define CONTENT_LENGTH_NOT_SET ((size_t)-2)
#define CONTENT_LENGTH_UNKNOWN ((size_t)-1)
struct NetworkClient { std::string got; int number = -1; size_t write(const char* b, size_t n) { got.append(b, n); return n; } int fd() const { return number; } };
struct WebServer {
  explicit WebServer(int) {}
  virtual ~WebServer() {}
  virtual NetworkClient& client() { return _currentClient; }
  void setContentLength(size_t n) { _contentLength = n; }
  void sendHeader(const String& name, const String& value) { headers[name] = value; }
  const String& responseHeader(const String& name) { return headers[name]; }
  int responseCode() const { return code_; }
  String arg(const String& name) const { auto i = args.find(name); return i == args.end() ? String() : i->second; }
  void collectAllHeaders();
  void collectHeaders(const char* headerKeys[], const size_t headerKeysCount);
  String header(const String& name) const {
    for (RequestArgument* one = _currentHeaders; one; one = one->next) if (one->key.equalsIgnoreCase(name)) return one->value;
    return String();
  }
  HTTPMethod method() const { return _currentMethod; }
  String uri() const { return _currentUri; }
  void send(int code, const char* type, const String& body) {
    code_ = code; headers["Content-Type"] = type;
    if (_contentLength == CONTENT_LENGTH_UNKNOWN && _currentVersion) _chunked = true;
    const std::string head = "HTTP/1.1 " + std::to_string(code) + "\\r\\n\\r\\n";
    _currentClientWrite(head.c_str(), head.size());
    if (body.size()) sendContent(body.c_str(), body.size());
  }
  void sendContent(const char* bytes, size_t n) {
    if (_chunked) client().write("<chunk>", 7);
    _currentClientWrite(bytes, n);
  }
 protected:
  virtual size_t _currentClientWrite(const char* b, size_t l) { return client().write(b, l); }
  virtual size_t _currentClientWrite_P(PGM_P b, size_t l) { return client().write(b, l); }
  struct RequestArgument { String key, value; RequestArgument* next = nullptr; };
  void _clearRequestHeaders();
  bool _collectHeader(const char* headerName, const char* headerValue);
  RequestArgument* _currentHeaders = nullptr; int _headerKeysCount = 0; bool _collectAllHeaders = false;
  void _clearResponseHeaders() { headers.clear(); }
  void _parseArguments(const String& form) {
    args.clear(); size_t at = 0;
    while (at < form.size()) { size_t end = form.find('&', at); if (end == std::string::npos) end = form.size();
      const std::string pair = form.substr(at, end - at); const size_t eq = pair.find('='); args[pair.substr(0, eq)] = pair.substr(eq + 1); at = end + 1; }
  }
  NetworkClient _currentClient; HTTPMethod _currentMethod = HTTP_ANY; String _currentUri; uint8_t _currentVersion = 1;
  size_t _contentLength = CONTENT_LENGTH_NOT_SET; bool _chunked = false;
  std::map<std::string, String> headers, args; int code_ = 0;
};
${headerCode}
`}, harness: `
#include <cassert>
#include "src/web/server/admin_http_server.h"
struct Server : AdminHttpServer { using AdminHttpServer::AdminHttpServer; NetworkClient& browser() { return _currentClient; }
  // What the core does with a browser's headers, one after the other.
  void browserAsks(std::initializer_list<std::pair<const char*, const char*>> sent) {
    for (RequestArgument* header = _currentHeaders; header; header = header->next) header->value = String();
    for (const auto& [name, value] : sent) _collectHeader(name, value);
  }
};
int main() {
  Server server(80);
  const char* wanted[] = {"Cookie", "Accept-Encoding"};
  server.collectHeaders(wanted, 2);
  server.browserAsks({{"Host", "panel"}, {"Cookie", "session=1"}, {"Accept-Encoding", "gzip"}});
  assert(server.header("Cookie") == "session=1");
  server.browser().number = 7;  // A browser is still connected.
  PsramBytes out;
  server.answer(HTTP_POST, "/api/tiles", "folder=3&index=5", out, [&]() {
    assert(server.remote() && server.method() == HTTP_POST && server.uri() == "/api/tiles");
    assert(server.arg("folder") == "3" && server.arg("index") == "5");
    assert(server.client().fd() < 0);
    // Not the browser's session, nor what it can unpack.
    assert(server.header("Cookie").empty() && server.header("Accept-Encoding").empty());
    server.send(409, "application/json", "{\\"error\\":\\"Tile overlaps\\"}");
  });
  printf("%.*s|", (int)out.size(), (const char*)out.data());
  assert(!server.remote() && server.arg("folder").empty() && server.client().fd() == 7 && server.uri().empty());
  // The next browser: its headers are read as before.
  server.browserAsks({{"Host", "panel"}, {"cookie", "session=2"}, {"X-Other", "1"}});
  assert(server.header("Cookie") == "session=2" && server.header("X-Other").empty());
  // Home Assistant asks again and again, browsers in between.
  for (int i = 0; i < 100; ++i) {
    out.reset();
    server.answer(HTTP_GET, "/api/folders", "", out, [&]() { server.send(200, "application/json", "{}"); });
    if (i % 3) continue;
    server.browserAsks({{"Host", "panel"}, {"Accept-Encoding", "gzip"}});
    assert(server.header("Accept-Encoding") == "gzip" && server.header("Cookie").empty());
  }
  // Several forms with one request: each through the handler of a single one,
  // whose answer stays inside; the request's own answer is the only one out.
  out.reset();
  server.answer(HTTP_POST, "/api/tiles/together", "folder=3", out, [&]() {
    std::string inside;
    for (const char* form : {"index=1&type=9", "index=2"}) {
      PsramBytes said;
      const int status = server.part(form, said, [&]() {
        assert(server.remote() && server.arg("folder").empty() && server.client().fd() < 0);
        const bool whole = server.arg("type").size() > 0;
        server.send(whole ? 200 : 400, "application/json", "tile " + server.arg("index"));
      });
      inside += std::to_string(status) + "/" + std::string((const char*)said.data(), said.size()) + ";";
    }
    assert(inside == "200/200 application/json\\ntile 1;400/400 application/json\\ntile 2;");
    server.arguments("filled=1&folder=3");
    assert(server.arg("filled") == "1" && server.arg("index").empty());
    server.send(200, "application/json", "[]");
  });
  assert(std::string((const char*)out.data(), out.size()) == "200 application/json\\n[]");
  assert(!server.remote() && server.arg("filled").empty() && server.browser().got.empty());
  // In pieces, of a length nobody said: no chunk marks in between.
  out.reset();
  server.answer(HTTP_GET, "/api/screenshot", "", out, [&]() {
    server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    server.send(200, "image/jpeg", "");
    server.sendContent("\\xff\\0", 2);
    server.sendContent("\\n\\xd9", 2);
  });
  assert(out.size() == strlen("200 image/jpeg\\n") + 4 && !memcmp(out.data() + out.size() - 4, "\\xff\\0\\n\\xd9", 4));
  assert(server.browser().got.empty());
  // A browser is answered as before.
  server.send(200, "text/plain", "hello");
  assert(server.browser().got.find("hello") != std::string::npos);
  printf("ok");
}
`});
if (said !== null) assert.equal(said, '409 application/json\n{"error":"Tile overlaps"}|ok');
console.log('PASS: Home Assistant reads and changes pages through the Web Admin\'s own handlers, only what is listed and only when allowed');
