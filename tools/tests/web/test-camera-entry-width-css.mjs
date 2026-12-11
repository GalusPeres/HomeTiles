// A Camera tile's open entry stays as wide as its frame (user 2026-12-11: the
// new Button field made the entry wider than the panel, the icon field and the
// pickers' arrows were cut off and the list scrolled sideways). A child with a
// long unbroken line is laid into an open entry; the real admin.css must keep
// the entry, its body and every field within the list. Checked on the
// computed layout in a browser.
import {readRepoFile} from '../../lib/admin-source.mjs';
import {runDomHarness} from '../../lib/headless-dom.mjs';

const css = readRepoFile('src/web/assets/admin.css');
// A picker field as entity-picker.js draws it (entityPickerRowHtml): icon,
// name and the area line, each one line.
const long = 'OG Wohnbereich ▸ Guition JC8012P4A1 V2 Kamerabild '.repeat(3);
const wide = '<span class="entity-picker-icon"><i class="mdi mdi-video"></i></span><span class="entity-picker-text">' +
  '<span class="entity-picker-name">' + long + '</span><span class="entity-picker-context">' + long + '</span></span>';
const html = `<!doctype html><html><head><style>${css}
#wrap{width:300px}
</style></head><body><div class="tile-settings" id="wrap"><div class="camera-entries-wrap" data-tab="t">
<div class="camera-entries" id="list"><div class="camera-entry"><div class="camera-entry-body" id="body">
<div><label>Image or camera</label><div class="entity-picker"><button type="button" class="entity-picker-field" id="source">${wide}</button></div></div>
<div class="tile-head-row"><div><input type="text" value="Kamerabild"></div><div><button type="button" class="tile-icon-picker" id="icon">x</button></div></div>
<div class="camera-entry-action"><label>Button</label><div class="entity-picker"><button type="button" class="entity-picker-field" id="field">${wide}</button></div></div>
</div></div></div></div></div>
<pre id="result"></pre><script>
try {
  const check = (ok, message) => { if (!ok) throw Error(message); };
  const box = id => document.getElementById(id).getBoundingClientRect();
  const list = document.getElementById('list');
  check(list.scrollWidth <= list.clientWidth, 'the list scrolls sideways: ' + list.scrollWidth + ' > ' + list.clientWidth);
  check(box('body').right <= box('list').right + 0.5, 'the entry body ends at ' + box('body').right + ', the list at ' + box('list').right);
  check(box('icon').right <= box('list').right + 0.5, 'the icon field is cut off at ' + box('icon').right);
  check(box('field').right <= box('list').right + 0.5, 'the Button field is cut off at ' + box('field').right);
  check(box('source').right <= box('list').right + 0.5, 'the source field is cut off at ' + box('source').right);
  document.body.dataset.result = 'pass';
} catch (error) { document.body.dataset.result = 'fail'; document.getElementById('result').textContent = error.message; }
</script></body></html>`;
try { runDomHarness({label: 'Camera entry width', html, tmpPrefix: 'hometiles-camera-entry-'}); }
catch (error) { throw Error(error.message.match(/<pre id="result">([\s\S]*?)<\/pre>/)?.[1] || error.message.slice(0, 300)); }
console.log('Camera entry: one column as wide as its frame, a long picker line never pushes the icon or the Button field out');
