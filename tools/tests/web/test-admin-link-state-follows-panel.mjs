// The Web Admin's System page follows the panel (user 2026-12-06: the page
// said "Connected" while the panel did not). The Home Assistant row and the
// pairing were written once when the page loaded; after an unpair, a pairing
// or the move from MQTT to the direct link the page kept the old state. The
// poll (/api/language) now carries "connected" and a key of the route and the
// pairing: the row follows in place, a changed key reloads the page.
import assert from 'node:assert/strict';

import {extractDeliveredFunction, inlineScriptSafe, readRepoFile} from '../../lib/admin-source.mjs';
import {runDomHarness} from '../../lib/headless-dom.mjs';

// --- Server: page and poll use the same sources -------------------------------------------------
const html = readRepoFile('src/web/server/render/web_admin_html.cpp').replace(/\r\n?/g, '\n');
const handlers = readRepoFile('src/web/server/handlers/web_admin_handlers.cpp').replace(/\r\n?/g, '\n');
const key = html.slice(html.indexOf('String adminLinkStateKey() {'), html.indexOf('static void appendSettingsTabHtml('));
assert.match(key, /settings_model::bridge_route\(route, sizeof\(route\)\);/, 'the key holds the route text');
assert.match(key, /mix\(networkManager\.linkConfigured\(\) \? 1u : 0u\);\s*mix\(command_channel::shownAsPaired\(\) \? 1u : 0u\);/,
  'the key holds the direct link and the pairing as the page shows it');
const language = handlers.slice(handlers.indexOf('void WebAdminServer::handleLanguage() {'),
  handlers.indexOf('static bool linkTopicRootValid('));
assert.match(language, /json \+= networkManager\.isMqttConnected\(\) \? ",\\"ha\\":1" : ",\\"ha\\":0";\s*json \+= ",\\"link_state\\":\\"";\s*json \+= adminLinkStateKey\(\);/,
  'the poll answers with "connected" and the current key');
const tab = html.slice(html.indexOf('static void appendSettingsTabHtml('), html.indexOf('String WebAdminServer::getAdminPage() {'));
assert.match(tab, /const bool ha_connected = networkManager\.isMqttConnected\(\);/, 'the row and the poll read the same flag');
assert.match(tab, /String ha_attributes = R"html\( id="ha_state_row" data-link-state="\)html";\s*ha_attributes \+= adminLinkStateKey\(\);/,
  'the row carries the key the page was built with');
assert.match(tab, /data-on="\)html";\s*appendHtmlEscaped\(ha_attributes, tr\.security_value_connected\);\s*ha_attributes \+= R"html\(" data-off="\)html";\s*appendHtmlEscaped\(ha_attributes, tr\.security_value_offline\);/,
  'both words come from the central translations');
assert.match(tab, /ha_connected \? tr\.security_value_connected : tr\.security_value_offline,\s*ha_connected \? "check" : nullptr, ha_attributes\);/);
// The panel's own row uses the same two entries.
const screen = readRepoFile('src/ui/tabs/settings/settings_screen.cpp').replace(/\r\n?/g, '\n');
assert.match(screen, /good_state\(ha\.row, s\.security_value_connected, "check", false\);[\s\S]{0,80}trailing_text\(ha\.row, s\.security_value_offline,/);

// The poll runs faster while the System page is on screen.
const source = readRepoFile('src/web/admin/core/localization.js').replace(/\r\n?/g, '\n');
const fast = Number(source.match(/const DEVICE_LINK_POLL_MS = (\d+);/)?.[1]);
const slow = Number(source.match(/const DEVICE_LANGUAGE_POLL_MS = (\d+);/)?.[1]);
assert.ok(fast >= 2000 && fast <= 5000 && slow > fast, `poll intervals: ${fast} / ${slow}`);

// --- Browser: the delivered functions ------------------------------------------------------------
const functions = ['settingsTabActive', 'adminEditsPending', 'applyPanelClockFormats', 'pageWebAuth',
  'applyHomeAssistantState', 'checkDeviceLanguage', 'watchDeviceLanguage']
  .map(name => extractDeliveredFunction(name))
  // location.reload() cannot be replaced in the browser; count it instead.
  .map(code => code.replaceAll('location.reload()', 'window.reloads++'))
  .join('\n');

// The row as appendSettingsStateRow() writes it for a connected panel.
const row = connected => `<div class="settings-state-row" id="ha_state_row" data-link-state="aaaa0001" data-on="Verbunden" data-off="Nicht verbunden"><i class="mdi mdi-lan-connect settings-state-icon"></i><div class="settings-state-text"><div class="settings-state-title">Home Assistant</div><div class="settings-state-sub">MQTT · Broker 192.168.1.10</div></div>` +
  (connected ? '<div class="settings-state-value is-good">Verbunden<i class="mdi mdi-check"></i></div>'
             : '<div class="settings-state-value">Nicht verbunden</div>') + '</div>';
assert.match(html, /<div class="settings-state-row"\)html";\s*html \+= attributes;/, 'the row takes its attributes');
assert.match(html, /R"html\(<div class="settings-state-value is-good">\)html"\s*: R"html\(<div class="settings-state-value">\)html";/);

const harness = `<!doctype html><html lang="de"><body>
<div id="tab-network" class="tab-content active">${row(true)}<input id="field"></div>
<pre id="result">running</pre>
<script>
window.reloads = 0;
try { sessionStorage.removeItem('linkStateReload'); } catch (e) {}
const DEVICE_LANGUAGE_POLL_MS = ${slow}, DEVICE_LINK_POLL_MS = ${fast};
let deviceLanguageCheckBusy = false;
let activeSettingsPage = 'system';
let dragSource = null, resizeState = null, fileManagerUploadBusy = false, hardwareIoDirty = false;
let autoSaveTimers = {}, saveInFlightByTile = {}, queuedSaveByTile = {};
const APP_LOCALE = 'de';
let answer = {language: 'de', ha: 1, link_state: 'aaaa0001'};
let fetches = 0, hold = null;
window.fetch = async () => {
  fetches++;
  if (hold) await hold;
  return {ok: true, status: 200, json: async () => JSON.parse(JSON.stringify(answer))};
};
${inlineScriptSafe(functions)}
(async () => {
  const check = (value, message) => { if (!value) throw new Error(message); };
  const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
  const value = () => document.querySelector('#ha_state_row .settings-state-value');
  const shown = () => value().textContent + '|' + value().classList.contains('is-good') + '|' + value().querySelectorAll('i.mdi-check').length;
  try {
    await checkDeviceLanguage();
    check(shown() === 'Verbunden|true|1' && window.reloads === 0, 'the same state keeps the row: ' + shown());

    // Home Assistant goes away and comes back: the row follows without a reload.
    answer = {...answer, ha: 0};
    await checkDeviceLanguage();
    check(shown() === 'Nicht verbunden|false|0', 'disconnected on the panel shows on the page: ' + shown());
    check(window.reloads === 0, 'a lost connection does not reload the page');
    answer = {...answer, ha: 1};
    await checkDeviceLanguage();
    check(shown() === 'Verbunden|true|1', 'connected again: ' + shown());
    check(window.reloads === 0, 'a connection that is back does not reload the page');

    // The panel moved to the direct link (or was paired, unpaired): the page
    // reloads, but never over an edit.
    answer = {...answer, link_state: 'bbbb0002'};
    document.getElementById('field').focus();
    await checkDeviceLanguage();
    check(window.reloads === 0, 'no reload while a field is being edited');
    document.getElementById('field').blur();
    await checkDeviceLanguage();
    check(window.reloads === 1, 'a changed route or pairing reloads the page: ' + window.reloads);
    // The page would now carry the new key. If it does not, it stays instead
    // of reloading on every poll.
    await checkDeviceLanguage();
    await checkDeviceLanguage();
    check(window.reloads === 1, 'the same key never reloads twice: ' + window.reloads);
    answer = {...answer, link_state: 'cccc0003'};
    await checkDeviceLanguage();
    check(window.reloads === 2, 'the next change reloads again');

    // A firmware without these fields leaves the row alone.
    document.getElementById('ha_state_row').dataset.linkState = 'cccc0003';
    answer = {language: 'de'};
    await checkDeviceLanguage();
    check(shown() === 'Verbunden|true|1' && window.reloads === 2, 'an answer without the fields changes nothing');

    // One request at a time: a slow panel does not collect polls.
    answer = {language: 'de', ha: 1, link_state: 'cccc0003'};
    let release;
    hold = new Promise(resolve => { release = resolve; });
    const before = fetches;
    const first = checkDeviceLanguage();
    await checkDeviceLanguage();
    check(fetches === before + 1, 'a second poll waits for the first: ' + (fetches - before));
    hold = null; release(); await first;

    // The faster poll runs only while Settings > System is on screen.
    watchDeviceLanguage();
    const start = fetches;
    await wait(${fast} + 200);
    check(fetches === start + 1, 'System on screen: one poll after ${fast} ms, got ' + (fetches - start));
    activeSettingsPage = 'network';
    await wait(${fast} + 200);
    check(fetches === start + 1, 'another page: no faster poll, got ' + (fetches - start));
    activeSettingsPage = 'system';
    document.getElementById('tab-network').classList.remove('active');
    await wait(${fast} + 200);
    check(fetches === start + 1, 'another tab: no faster poll, got ' + (fetches - start));
    document.body.dataset.result = 'pass';
    document.getElementById('result').textContent = 'pass';
  } catch (error) {
    document.body.dataset.result = 'fail';
    document.getElementById('result').textContent = error.stack || String(error);
  }
})();
</script></body></html>`;

try {
  if (!runDomHarness({label: 'Web Admin link state', html: harness, tmpPrefix: 'hometiles-link-state-',
    extraArgs: ['--virtual-time-budget=15000']})) {
    console.log('Web Admin link state: server contract passed.');
  }
} catch (error) {
  throw Error(error.message.match(/<pre id="result">([\s\S]*?)<\/pre>/)?.[1] || error.message.slice(0, 800));
}
console.log('Web Admin link state: the Home Assistant row follows the panel, a changed route or pairing reloads the page once');
