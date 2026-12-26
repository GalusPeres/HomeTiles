import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import http from "node:http";
import { spawnSync } from "node:child_process";
import { fileURLToPath } from "node:url";
import { findBrowser } from "../../lib/headless-dom.mjs";
import { startDocsBrowser } from "../../lib/docs-browser.mjs";
import { setupSerial, esptool } from "./fixtures/docs-serial.mjs";
import { SerialAccess } from "../../../docs/assets/javascripts/serial-access.mjs";
import { SerialActivity } from "../../../docs/assets/javascripts/serial-activity.mjs";
import { DEVICE_PROFILES, INSTALLER_SCHEMA_VERSION, releaseAssetNames } from "../../../docs/assets/javascripts/installer-contract.mjs";

// A cancelled chooser must leave capture alone. A chosen port must await its
// old reader; a second operation cannot enter while that handoff is pending.
const access = new SerialAccess();
assert.equal(access.acquire("logs"), true);
let stopped = 0;
access.disconnectLogs = async () => { stopped++; access.release("logs"); };
await assert.rejects(access.requestInstallerPort({ requestPort: async () => { throw new DOMException("Cancelled", "NotFoundError"); } }));
assert.equal(stopped, 0);
assert.equal(access.owner, "logs");
let finish;
access.disconnectLogs = () => new Promise(resolve => { finish = () => { access.release("logs"); resolve(); }; });
const handoff = access.requestInstallerPort({ requestPort: async () => "chosen" });
await Promise.resolve();
assert.equal(access.owner, "logs");
assert.equal(access.installerPending, true);
assert.equal(access.acquire("logs"), false);
await assert.rejects(access.requestInstallerPort({ requestPort: () => assert.fail("Duplicate chooser") }));
finish();
assert.equal(await handoff, "chosen");
assert.equal(access.owner, "installer");
access.release("logs");
assert.equal(access.owner, "installer");
access.release("installer");
access.acquire("logs");
access.disconnectLogs = async () => { throw new Error("USB close failed"); };
await assert.rejects(access.requestInstallerPort({ requestPort: async () => "chosen" }), /USB close failed/);
assert.equal(access.owner, "logs");
assert.equal(access.installerPending, false);

// A log in another tab of the site gives its port up before a flash starts
// here, and only then; where no tab holds one the flash hardly waits.
{
  const here = new BroadcastChannel("hometiles-usb-test"), there = new BroadcastChannel("hometiles-usb-test");
  const flasher = new SerialAccess(here), logger = new SerialAccess(there);
  let closed = false;
  logger.disconnectLogs = async () => { await new Promise(resolve => setTimeout(resolve, 300)); closed = true; logger.release("logs"); };
  const idle = Date.now();
  await flasher.requestInstallerPort({ requestPort: async () => "chosen" });
  assert.ok(Date.now() - idle < 1500 && !closed, "Nobody to wait for");
  flasher.release("installer");
  logger.acquire("logs");
  await assert.rejects(flasher.requestInstallerPort({ requestPort: async () => { throw new DOMException("Cancelled", "NotFoundError"); } }));
  assert.equal(logger.owner, "logs", "A cancelled chooser leaves the other tab's log alone");
  assert.equal(await flasher.requestInstallerPort({ requestPort: async () => "chosen" }), "chosen");
  assert.equal(closed, true, "The flash started while the other tab's log held the port");
  assert.equal(logger.owner, null);
  here.close();
  there.close();
}

const activity = new SerialActivity();
let notifications = 0;
activity.subscribe(() => notifications++);
activity.set("logs", "Logs active", "success", true);
activity.set("installer", "Choose USB port", "busy", true);
assert.equal(activity.current.source, "installer");
activity.set("installer", "Flash cancelled");
assert.equal(activity.current.label, "Logs active");
activity.set("logs", "Logs active", "success", true);
assert.equal(notifications, 4, "Unchanged activity must not redraw the header");
activity.clear("installer");
assert.equal(activity.current.label, "Logs active", "Clearing a flash result must preserve active capture status");
activity.clear("logs");
assert.equal(activity.current.label, "USB disconnected");

const executable = findBrowser();
const python = process.env.PYTHON || (process.platform === "win32" ? "python" : "python3");
const check = spawnSync(python, ["-c", "import mkdocs, material"], { encoding: "utf8" });
if (!executable || check.status !== 0) {
  if (process.env.HOMETILES_REQUIRE_DOCS_BROWSER === "1") throw new Error("Docs navigation tests require Chrome and mkdocs-material");
  console.log("SKIP: Docs navigation tests need Chrome or Edge and Python with mkdocs-material; serial ownership checks passed.");
  process.exit(0);
}

const repository = fileURLToPath(new URL("../../../", import.meta.url));
const artifacts = path.join(repository, "build/docs-serial-navigation");
fs.mkdirSync(artifacts, { recursive: true });
const profile = fs.mkdtempSync(path.join(artifacts, "browser-"));
const site = path.join(artifacts, "site");
const device = DEVICE_PROFILES.find(item => item.key === "guition_esp32_4848s040");
const names = releaseAssetNames("v0.6.10", device.key);
const index = { schemaVersion: INSTALLER_SCHEMA_VERSION, partial: true, tag: "v0.6.10", devices: [{ ...device,
  update: { file: names.update, size: 512, sha256: "a".repeat(64) },
  factory: { file: names.factory, size: device.flashSize, sha256: "a".repeat(64) },
}] };
let failEsptool = false;
const server = http.createServer((request, response) => {
  const pathname = new URL(request.url, "http://localhost").pathname;
  response.setHeader("Cache-Control", "no-store");
  if (pathname === "/preview/firmware/latest/release.json") {
    response.setHeader("Content-Type", "application/json");
    response.end(JSON.stringify(index));
    return;
  }
  if (pathname.startsWith("/__test__/")) {
    response.setHeader("Content-Type", "text/javascript");
    if (failEsptool) { response.writeHead(503); response.end("Unavailable"); return; }
    if (!pathname.endsWith("/bundle.js")) { response.writeHead(404); response.end(); return; }
    response.end(esptool);
    return;
  }
  let filename = path.resolve(site, decodeURIComponent(pathname.replace(/^\/preview\//, "")));
  if (!filename.startsWith(site + path.sep) && filename !== site) { response.writeHead(404); response.end(); return; }
  if (fs.existsSync(filename) && fs.statSync(filename).isDirectory()) filename = path.join(filename, "index.html");
  if (!fs.existsSync(filename)) { response.writeHead(404); response.end(); return; }
  const type = { ".html": "text/html", ".js": "text/javascript", ".mjs": "text/javascript", ".css": "text/css", ".json": "application/json", ".xml": "application/xml", ".svg": "image/svg+xml" }[path.extname(filename)];
  if (type) response.setHeader("Content-Type", type);
  if (filename.endsWith(`${path.sep}installer.mjs`)) {
    response.end(fs.readFileSync(filename, "utf8").replaceAll("https://unpkg.com/esptool-js@0.7.0/", "/__test__/"));
  } else response.end(fs.readFileSync(filename));
});
await new Promise(resolve => server.listen(0, "127.0.0.1", resolve));
const origin = `http://127.0.0.1:${server.address().port}`;
const base = origin + "/preview/";
let browser;
try {
  const build = spawnSync(python, ["-c", "import sys; from mkdocs.config import load_config; from mkdocs.commands.build import build; c=load_config('mkdocs.yml', site_url=sys.argv[1], site_dir=sys.argv[2], strict=True); c.extra['sitemap_aliases']=[sys.argv[3]]; build(c)", origin + "/", site, base], { cwd: repository, encoding: "utf8", timeout: 60000 });
  assert.equal(build.status, 0, build.stderr || build.stdout);
  browser = await startDocsBrowser(executable, profile);
  await browser.send("Page.addScriptToEvaluateOnNewDocument", { source: setupSerial });
  const evaluate = browser.evaluate;
  const until = browser.until;
  const click = selector => evaluate(`document.querySelector(${JSON.stringify(selector)}).click()`);
  const headerVisible = () => evaluate("getComputedStyle(document.querySelector('.ht-serial-status')).display !== 'none'");
  const navigate = async (page, selector) => {
    if (selector) await click(selector);
    else await evaluate(`Array.from(document.querySelectorAll('.md-sidebar--primary a')).find(a => a.href === ${JSON.stringify(base + page)}).click()`);
    await until(`window.finishedNavigation === ${JSON.stringify(base + page)} && document.querySelector('h1')`, `Navigate to ${page}`);
    assert.equal(await evaluate("window.navigationToken"), "retained", "Documentation navigation reloaded the document");
  };

  await browser.send("Page.navigate", { url: base + "faq/" });
  await until("!!document.querySelector('.ht-serial-status')", "Global status on ordinary documentation page");
  assert.equal(await headerVisible(), false, "Ordinary documentation must not show an idle USB badge");
  await evaluate("window.navigationToken = 'retained'; void document$.subscribe(() => window.finishedNavigation = location.href)");
  await navigate("device-logs/");
  await until("!document.querySelector('[data-log-connect]').disabled", "Logger loaded after navigation");
  const idleLogger = await browser.send("Page.captureScreenshot");
  fs.writeFileSync(path.join(artifacts, "logger-idle.png"), Buffer.from(idleLogger.data, "base64"));
  await evaluate("window.logRoot = document.querySelector('[data-device-logs]')");
  await click("[data-log-connect]");
  await until("fixture.opened && document.querySelector('.ht-serial-status').textContent === 'Logs active'", "Connected status");
  assert.equal(await headerVisible(), true, "Active capture needs a visible return link");
  await evaluate("fixture.emit('Before navigation\\n')");
  await until("logRoot.querySelector('[data-log-output]').textContent.includes('Before navigation')", "Initial output");
  await navigate("faq/");
  await evaluate("fixture.emit('Captured on another page\\n')");
  assert.equal(await evaluate("logRoot.querySelector('[data-log-output]').textContent.includes('Captured on another page')"), false, "Offscreen log must not repaint");
  await evaluate("history.back()");
  await until(`window.finishedNavigation === ${JSON.stringify(base + "device-logs/")}`, "Browser back navigation");
  await evaluate("history.forward()");
  await until(`window.finishedNavigation === ${JSON.stringify(base + "faq/")}`, "Browser forward navigation");
  assert.equal(await evaluate("window.navigationToken === 'retained' && fixture.requests === 1 && fixture.closes === 0"), true);
  await navigate("device-logs/", ".ht-serial-status");
  await until("document.querySelector('[data-device-logs]') === logRoot && logRoot.querySelector('[data-log-output]').textContent.includes('Captured on another page')", "Capture retained");
  await navigate("faq/");
  await evaluate("document.querySelector('[data-md-component=search-query]').focus()");
  await browser.send("Input.insertText", { text: "serial" });
  await browser.send("Input.dispatchKeyEvent", { type: "keyUp", key: "l", code: "KeyL", windowsVirtualKeyCode: 76 });
  await until("!!document.querySelector('.md-search-result__link[href*=\"device-logs\"]')", "Documentation search results");
  await click('.md-search-result__link[href*="device-logs"]');
  await until("document.querySelector('[data-device-logs]') === logRoot", "Search result navigation");
  assert.equal(await evaluate("window.navigationToken === 'retained' && fixture.opened"), true, "Search result interrupted capture");
  // The start page loads as a whole and would end the log, and so would a page
  // of another site: they open beside it (user 2026-12-26: a click on "Get
  // started" in the head bar ended the live log). Reloading asks first.
  const leaves = "(() => { const event = new Event('beforeunload', { cancelable: true }); window.dispatchEvent(event); return !event.defaultPrevented; })()";
  await evaluate("window.opened = []; window.open = (url) => { opened.push(url); return null; }");
  for (const page of ["faq/", "device-logs/"]) {
    await navigate(page);
    await evaluate("opened.length = 0; document.querySelector('.ht-head__brand').click(); [...document.querySelectorAll('.ht-head a')].find(a => a.textContent.trim() === 'Get started').click()");
    await new Promise(resolve => setTimeout(resolve, 400));
    assert.deepEqual(await evaluate("opened"), [base, base], `From ${page} the start page opens beside the running log`);
    assert.equal(await evaluate("window.navigationToken === 'retained' && fixture.opened && fixture.closes === 0"), true, "The start page ended the log");
    assert.equal(await evaluate("location.href"), base + page);
  }
  await evaluate("{ const away = document.createElement('a'); away.href = 'https://example.org/'; document.body.append(away); opened.length = 0; away.click(); away.remove(); }");
  assert.deepEqual(await evaluate("opened"), ["https://example.org/"]);
  assert.equal(await evaluate(leaves), false, "A running log must hold the page");
  await evaluate("fixture.emit('Still running\\n')");
  await until("logRoot.querySelector('[data-log-output]').textContent.includes('Still running')", "The log goes on");
  await navigate("faq/");
  await navigate("panels/");
  await until("!!document.querySelector('.ht-device-info')", "Panels loaded");
  await click(".ht-device-info");
  await until("!!document.querySelector(':popover-open')", "Device support popover after instant navigation");
  await navigate("faq/");
  await navigate("panels/");
  await click(".ht-device-info");
  await until("!!document.querySelector(':popover-open')", "Revisited device support popover");
  await click(".ht-device-note-close");
  // Every panel's button opens that panel's own note.
  assert.deepEqual(await evaluate(`[...document.querySelectorAll('.ht-device-info')].filter(b => !b.closest('.ht-panels--own')).filter(b => {
    const notes = document.querySelectorAll('#' + b.getAttribute('popovertarget'));
    return notes.length !== 1 || !b.closest('tr').textContent.includes(notes[0].querySelector('.ht-device-note-title').textContent);
  }).map(b => b.closest('tr').textContent.trim())`), [], "A panel opens another panel's note");
  const screenshot = await browser.send("Page.captureScreenshot");
  fs.writeFileSync(path.join(artifacts, "desktop.png"), Buffer.from(screenshot.data, "base64"));
  await browser.send("Emulation.setDeviceMetricsOverride", { width: 390, height: 844, deviceScaleFactor: 1, mobile: false });
  assert.equal(await evaluate("(() => { const r = document.querySelector('.ht-serial-status').getBoundingClientRect(); return r.left >= 0 && r.right <= innerWidth; })()"), true, "USB status clipped on narrow screens");
  const mobile = await browser.send("Page.captureScreenshot");
  fs.writeFileSync(path.join(artifacts, "mobile.png"), Buffer.from(mobile.data, "base64"));
  await browser.send("Emulation.clearDeviceMetricsOverride");
  await navigate("device-logs/", ".ht-serial-status");
  const snapshot = await evaluate("document.querySelector('[data-log-output]').textContent");
  browser.dialogs.length = 0;
  await browser.send("Page.reload");
  await until("!!document.querySelector('[data-log-connect]') && !document.querySelector('[data-log-connect]').disabled", "Reload logger");
  assert.deepEqual(browser.dialogs, ["beforeunload"], "The browser asks before a reload ends the log");
  assert.equal(await evaluate("document.querySelector('[data-log-output]').textContent"), snapshot, "Full reload lost captured output");
  assert.equal(await evaluate("fixture.requests"), 0, "Reload must not reconnect automatically");
  assert.equal(await headerVisible(), false, "A restored log is not an active USB connection");
  assert.equal(await evaluate(leaves), true, "Without a connection nothing holds the page");

  // The addresses of the old docs lead to the start page's steps.
  for (const [page, step] of [["installer/", "#yours"], ["flashing/", "#yours"], ["home-assistant-setup/", "#connect"], ["installer/#add-your-tiles", "#tiles"]]) {
    await browser.send("Page.navigate", { url: base + page });
    await until(`location.href === ${JSON.stringify(base + step)} && !!document.getElementById(${JSON.stringify(step.slice(1))})`, `Old address ${page}`);
  }

  // The start page flashes: the panel of step 1 (here from a sent link) is the
  // installer's device, its own controls drive the installer's inputs.
  const start = base + "?panel=" + device.key;
  await browser.send("Page.navigate", { url: start });
  await until(`document.querySelector('#installer-device')?.value === ${JSON.stringify(device.key)}`, "The chosen panel is the installer's device");
  // Counted in the page: a page left just before may still ask, too.
  assert.equal(await evaluate("performance.getEntriesByType('resource').filter(entry => entry.name.endsWith('/firmware/latest/release.json')).length"), 1, "The release is asked for once");
  assert.equal(await evaluate("document.querySelector('input[name=installer-mode]:checked').value"), "factory", "A new panel is a first install");
  assert.equal(await evaluate("document.querySelector('#installer-flash').disabled"), true, "Nothing is flashed unasked");
  // Without its service worker (this server has none) the demo stays a picture
  // and the page says so; the steps work all the same.
  await until("document.body.innerText.includes('This browser cannot run the live demo.')", "The page says that the demo does not run");
  await click("#sources button[data-s=local]");
  await click("input[name=installer-mode][value=update]");
  await evaluate(`
    const bytes = new Uint8Array(512); const view = new DataView(bytes.buffer);
    bytes[0] = 0xe9; view.setUint32(32, 0xabcd5432, true); view.setUint32(288, 0x44565034, true);
    bytes.set(new TextEncoder().encode('${device.key}'), 324);
    const files = new DataTransfer(); files.items.add(new File([bytes], 'test-update.bin'));
    document.querySelector('#installer-firmware-file').files = files.files;
    document.querySelector('#installer-firmware-file').dispatchEvent(new Event('change', { bubbles: true }));
    document.querySelector('#installer-exact-hardware').click();
  `);
  await until("!document.querySelector('#installer-flash').disabled", "Ready to flash");
  assert.equal(await evaluate("document.querySelector('#binName').textContent"), "test-update.bin");
  await evaluate("fixture.cancelChooser = true");
  await click("#installer-flash");
  await until("!document.querySelector('#installer-flash').disabled && fixture.requests === 1", "Cancelled flash chooser");
  assert.equal(await evaluate("fixture.writes"), 0);
  await evaluate("fixture.cancelChooser = false");
  assert.equal(await evaluate(leaves), true, "Nothing holds the page before a flash");
  await click("#installer-flash");
  await until("!!fixture.finishWrite", "Simulated update reached flash write");
  assert.equal(await evaluate("document.querySelector('.ht-serial-status').textContent"), "Flashing · 48%");
  // The start page loads as a whole page: a link followed now would end the
  // flash. It opens beside it, and the browser asks before a reload.
  assert.equal(await evaluate(leaves), false, "A running flash must hold the page");
  await evaluate("window.navigationToken = 'flashing'; window.opened = []; window.open = (url) => { opened.push(url); return null; }; for (const link of document.querySelectorAll('.ht-head a:not([target]), .ht-serial-status, a.f-link')) link.click()");
  await new Promise(resolve => setTimeout(resolve, 600));
  assert.equal(await evaluate("window.navigationToken"), "flashing", "A link ended the flash");
  assert.equal(await evaluate("location.href.replace(/#.*/, '')"), start);
  assert.ok((await evaluate("opened")).includes(base + "device-logs/") && (await evaluate("opened")).includes(base + "first-dashboard/"), "Docs open beside the flash");
  assert.equal(await evaluate("document.querySelector('#installer-clear-log').disabled"), true, "A running flash must keep its log");
  assert.equal(await evaluate("document.querySelector('#installer-progress-panel').hidden"), false);
  await evaluate("fixture.finishWrite()");
  await until("document.querySelector('#installer-phase').textContent === 'Complete'", "Update finished");
  await until("document.querySelector('#installer-progress').value === 100 && document.querySelector('#installer-log-output').textContent.includes('Simulated flash write')", "Flash progress and log");
  assert.equal(await evaluate("fixture.writes"), 2, "Expected inactive app and OTA selection writes only");
  assert.equal(await evaluate("fixture.events.at(-1)"), "flash-close");
  assert.equal(await evaluate(leaves), true);
  assert.equal(await evaluate("localStorage.getItem('hometiles.webInstaller.lastRun.v1')"), null, "A successful flash must clear its persistent checkpoint");
  await click("#installer-clear-log");
  await until("document.querySelector('#installer-log-output').textContent === ''", "Clear log empties the flash log");
  assert.equal(await evaluate("document.querySelector('#installer-log-action-status').textContent"), "Log cleared.");

  // Preparing the next operation clears a finished one's result.
  await click("#sources button[data-s=published]");
  assert.equal(await evaluate("document.querySelector('#installer-phase').textContent"), "Ready", "Changing firmware must clear the previous completion");
  assert.equal(await evaluate("document.querySelector('#installer-progress-panel').hidden"), true);
  await click("#sources button[data-s=local]");

  // A new failed attempt must not erase, write or leave a stale busy status.
  await evaluate("if (!document.querySelector('#installer-exact-hardware').checked) document.querySelector('#installer-exact-hardware').click(); fixture.wrongChip = true; fixture.finishWrite = null");
  await click("#installer-flash");
  await until("document.querySelector('.ht-serial-status').dataset.kind === 'error' && !document.querySelector('#installer-flash').disabled", "Flash error status");
  assert.equal(await evaluate("fixture.writes"), 2);
  assert.equal(await evaluate(leaves), true);
  const readyInstaller = await browser.send("Page.captureScreenshot");
  fs.writeFileSync(path.join(artifacts, "installer.png"), Buffer.from(readyInstaller.data, "base64"));

  // An old saved success is dropped, an interrupted first install is not.
  const completedFlash = JSON.stringify({ version: 1, deviceKey: device.key, mode: "update",
    busy: false, mutationStarted: true, recoveryRequired: false, progress: 100,
    phase: "Complete", message: "Update complete. Settings were preserved. Please restart the device manually.", kind: "success" });
  await evaluate(`localStorage.setItem('hometiles.webInstaller.lastRun.v1', ${JSON.stringify(completedFlash)})`);
  await browser.send("Page.reload");
  await until("document.querySelector('#installer-phase')?.textContent === 'Ready' && document.querySelector('#installer-device').options.length === 2", "Old completion discarded after reload");
  assert.equal(await evaluate("document.querySelector('#installer-progress-panel').hidden && document.querySelector('#installer-log-panel').hidden"), true, "Old completion must not restore progress or a synthetic flash log");
  assert.equal(await evaluate("localStorage.getItem('hometiles.webInstaller.lastRun.v1')"), null, "Legacy successful results must be removed");
  const interruptedFlash = JSON.stringify({ ...JSON.parse(completedFlash), mode: "factory", busy: true, progress: 48, kind: "info", phase: "Writing firmware" });
  await evaluate(`localStorage.setItem('hometiles.webInstaller.lastRun.v1', ${JSON.stringify(interruptedFlash)})`);
  await browser.send("Page.reload");
  await until("document.querySelector('#installer-phase')?.textContent === 'Recovery required'", "Interrupted factory checkpoint restored");
  assert.equal(await evaluate("JSON.parse(localStorage.getItem('hometiles.webInstaller.lastRun.v1')).recoveryRequired"), true);
  assert.equal(await evaluate("document.querySelector('#installer-progress-panel').hidden"), false, "The page shows what has to be repaired");
  await browser.send("Page.reload");
  await until("document.querySelector('#installer-phase')?.textContent === 'Recovery required'", "Recovery survives another reload");
  assert.deepEqual(browser.errors, [], "Unexpected browser runtime errors");

  // A CDN failure explains itself where the flasher stands.
  failEsptool = true;
  await browser.send("Page.navigate", { url: start });
  await until("document.querySelector('#installer-status')?.textContent.includes('Unable to load')", "Unavailable esptool feedback");
  console.log("Real MkDocs navigation, retained USB capture, old addresses, the start page's flash, errors, recovery and CDN failure passed.");
} finally {
  await browser?.close();
  await new Promise(resolve => server.close(resolve));
  // This is the freshly created browser profile beneath our test artifact path.
  assert.ok(path.resolve(profile).startsWith(path.resolve(artifacts) + path.sep));
  fs.rmSync(profile, { recursive: true, force: true, maxRetries: 20, retryDelay: 100 });
}
