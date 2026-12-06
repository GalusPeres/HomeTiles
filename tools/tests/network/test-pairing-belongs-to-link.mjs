// Pairing belongs to the direct link (user 2026-12-06, Waveshare 4B). A panel
// paired over MQTT with v0.8.0 showed "Paired" while it still ran over MQTT,
// and Pair was refused until the user unpaired by hand: there was no visible
// way to the direct link. Now "Paired" needs the link, a panel on MQTT offers
// Pair with or without an old key, and that key keeps working until Home
// Assistant sent the Bridge address.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';

import {readRepoFile, repoRoot} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

// --- The two rules, run from the production header ----------------------------------------------
const harness = String.raw`
#include <cstdio>
#include "src/network/secure/command_channel_core.h"

using namespace command_channel;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main() {
  // A key from an MQTT pairing, no direct link: not shown as paired, and Pair
  // makes the panel discoverable instead of refusing.
  CHECK(!shownAsPaired(PairingState::Active, false));
  CHECK(pairStart(true, false) == PairStart::Discoverable);
  // A new panel.
  CHECK(!shownAsPaired(PairingState::Off, false));
  CHECK(pairStart(false, false) == PairStart::Discoverable);
  // The Bridge address is stored, the key is not there yet (or was refused).
  CHECK(!shownAsPaired(PairingState::Off, true));
  CHECK(pairStart(false, true) == PairStart::Attempt);
  // Paired over the direct link: unpair first.
  CHECK(shownAsPaired(PairingState::Active, true));
  CHECK(pairStart(true, true) == PairStart::Refused);
  std::printf("ok\n");
  return 0;
}
`;
const stdout = compileAndRun({
  label: 'Pairing rules',
  harness,
  sources: ['src/core/security/ht_crypto.cpp'],
});
if (stdout !== null) assert.equal(stdout.trim(), 'ok');

// --- Every place that decides or shows it uses those rules --------------------------------------
const channel = readRepoFile('src/network/secure/command_channel.cpp').replace(/\r\n?/g, '\n');
assert.match(channel, /bool shownAsPaired\(\) \{\s*return shownAsPaired\(state\(\), networkManager\.linkConfigured\(\)\);\s*\}/);
const start = channel.slice(channel.indexOf('bool startPairing() {'), channel.indexOf('PairingPhase pairingPhase() {'));
assert.match(start, /begin\(\);\s*const PairStart start = pairStart\(g_state != nullptr, networkManager\.linkConfigured\(\)\);\s*if \(start == PairStart::Refused\) return false;[^\n]*\n\s*if \(attemptRunning\(\)\) return true;\s*if \(start == PairStart::Discoverable\) \{/,
  'Pair asks the rule before anything else');
assert.doesNotMatch(start, /if \(g_state\) return false;/, 'an MQTT key no longer refuses Pair');
const window = start.slice(start.indexOf('if (start == PairStart::Discoverable) {'), start.indexOf('const String& base'));
assert.doesNotMatch(window, /releaseState|turnOff|writeRecord/, 'opening the window leaves the old key alone');

// The panel's System page and setup, and the Web Admin row.
const model = readRepoFile('src/ui/tabs/settings/tab_settings.cpp').replace(/\r\n?/g, '\n');
assert.match(model, /v\.pairing = command_channel::shownAsPaired\(\) \? PairState::Paired : PairState::NotPaired;/);
const admin = readRepoFile('src/web/server/render/web_admin_html.cpp').replace(/\r\n?/g, '\n');
assert.match(admin, /const bool paired = command_channel::shownAsPaired\(\);/);
// No view decides "paired" from the key alone: every file of the panel's
// Settings and of the Web Admin pages is checked.
const views = [];
for (const folder of ['src/ui/tabs/settings', 'src/web/server/render']) {
  for (const name of fs.readdirSync(path.join(repoRoot, folder))) {
    if (/\.(cpp|h)$/.test(name)) views.push(`${folder}/${name}`);
  }
}
assert.ok(views.length > 10, `the view files were found: ${views.length}`);
for (const file of views) {
  assert.doesNotMatch(readRepoFile(file), /PairingState::Active/, `${file} shows the pairing through shownAsPaired()`);
}

// --- The Bridge address replaces the old key and stays ------------------------------------------
// handleLinkSetup stores the address, drops the MQTT key and switches. turnOff
// calls forgetLink(), which must not clear the address just stored: it leaves
// at once while the panel is not on the link yet.
const handlers = readRepoFile('src/web/server/handlers/web_admin_handlers.cpp').replace(/\r\n?/g, '\n');
const setup = handlers.slice(handlers.indexOf('void WebAdminServer::handleLinkSetup() {'),
  handlers.indexOf('void WebAdminServer::handleLinkInfo() {'));
const order = ['link_config::save(settings)', 'command_channel::replaceByLink()', 'command_channel::acceptLinkSetup('];
const positions = order.map(text => setup.indexOf(text));
assert.ok(positions.every(position => position > 0) && positions[0] < positions[1] && positions[1] < positions[2],
  `address stored, old key dropped, then the switch: ${positions}`);
assert.match(channel, /void forgetLink\(const char\* why\) \{\s*if \(!networkManager\.linkConfigured\(\)\) return;\s*link_config::clear\(\);/,
  'removing a key on MQTT leaves the stored Bridge address');
const manager = readRepoFile('src/network/network_manager.cpp').replace(/\r\n?/g, '\n');
assert.match(manager, /void HomeTilesNetworkManager::switchToLink\(const char\* host, uint16_t port\) \{[\s\S]*?link_configured_ = true;/,
  'the panel counts as linked only from the switch on');

// The old key goes without an unpair to the Bridge: told in the middle of
// connecting the panel, Home Assistant would report "encryption was turned off
// on the display". The Bridge's link pairing replaces its key anyway
// (with_pairing_key() in its config flow).
assert.match(channel, /bool replaceByLink\(\) \{\s*begin\(\);(?:\s*\/\/[^\n]*)*\s*return !g_state \|\| turnOff\(false, nullptr, "the direct link pairs anew"\);\s*\}/);
assert.doesNotMatch(setup, /command_channel::disable\(/, 'the link setup never sends an unpair');

// Cancel or the two-minute timeout only close the window.
const end = channel.slice(channel.indexOf('void endPairing() {'), channel.indexOf('bool disable('));
assert.match(end, /if \(g_link_window_until\) \{[\s\S]*?closeLinkWindow\(\);\s*\}\s*if \(!g_attempt\) \{[\s\S]*?if \(!g_state\) forgetLink\("setup cancelled"\);/,
  'a cancelled Pair keeps the key and the MQTT connection');

console.log('Pairing belongs to the direct link: an MQTT panel offers Pair, its old key stays until the Bridge address arrives');
