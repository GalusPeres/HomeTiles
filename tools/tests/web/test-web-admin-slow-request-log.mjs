// The loop stall log only names the step ("web-admin took 1100 ms"). The
// Web Admin names the request that held the loop and splits its time into
// building the answer and sending it (V2 b685: 0.4 to 2.6 s per folder tab
// while the page loads, which part costs the time was not in the log).
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');
const has = (source, pattern, message) => assert.ok(pattern.test(source), message);

const server = read('src/web/server/web_admin.cpp');
has(server, /static constexpr uint32_t kSlowRequestMs = 300;/, 'the threshold matches the loop stall log');
has(server, /const uint32_t started_ms = millis\(\);\s*WebSendPacer::takeSendMs\(\);\s*WebSendPacer::takeStorageMs\(\);\s*const bool handled = next\(\);/,
  'send and storage time are cleared before the handler runs');
has(server, /const uint32_t took_ms = millis\(\) - started_ms;\s*const uint32_t send_ms = WebSendPacer::takeSendMs\(\);\s*const uint32_t storage_ms = WebSendPacer::takeStorageMs\(\);\s*if \(took_ms >= kSlowRequestMs\) \{\s*Serial\.printf\("\[WebAdmin\] Slow request %s: %lu ms, of that %lu ms storage, %lu ms sending\\n", path\.c_str\(\),/,
  'a slow request is named with its time, its storage time and its send time');

const html = read('src/web/server/render/web_admin_html.cpp');
has(html, /const uint32_t load_started_ms = millis\(\);\s*tileConfig\.loadFolderGrid\(folder_id, grid\);\s*WebSendPacer::addStorageMs\(millis\(\) - load_started_ms\);/,
  'a folder tab notes the time its tiles took to load');

const utils = read('src/web/server/web_admin_utils.cpp');
has(utils, /started_ms_\(millis\(\)\) \{\}/, 'a paced response notes when it starts');
has(utils, /WebSendPacer::~WebSendPacer\(\) \{\s*g_paced_send_ms \+= millis\(\) - started_ms_;/, 'and adds its time when it ends');
has(utils, /uint32_t WebSendPacer::takeSendMs\(\) \{\s*const uint32_t ms = g_paced_send_ms;\s*g_paced_send_ms = 0;\s*return ms;/,
  'the send time is handed out once');

// The loop's own sending keeps its pacer for the whole send loop. What leaves
// beside the display names its time there (web_background_send.cpp).
has(utils, /WebSendPacer pacer;\s*for \(size_t offset = 0;/, 'the pacer spans the send loop');
has(read('src/web/server/web_background_send.cpp'), /\} else if \(took_ms >= kNamedMs\) \{\s*Serial\.printf\("\[WebAdmin\] Sent %u KB beside the display in %lu ms\\n",/, 'a long transfer beside the display');

console.log('web admin slow request log: ok');
