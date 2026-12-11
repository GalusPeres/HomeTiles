// The Camera tile's picture head in the preview (user 2026-12-11, mockup
// build/design-mockups/camera-head "A"): the circle always shows, as on every
// tile; behind it one pill in the card's color (--camera-head-card), as high
// as the circle, from the circle's middle to the title's end; a cut title
// takes the pill to the right inset. Like the panel
// (camera_picture_layout::head). The size rule of icons above a title
// (.tile:is(.scene, ..., .switch:not(.switch-bar))) weighs one class more
// than it looks and used to win over the camera rules. Checked on the
// computed styles of the real admin.css in a browser.
import {readRepoFile} from '../../lib/admin-source.mjs';
import {runDomHarness} from '../../lib/headless-dom.mjs';

const css = readRepoFile('src/web/assets/admin.css');
const html = `<!doctype html><html><head><style>${css}
:root{--tile-radius:11px;--compact-inset:2px;--icon-disc-corner:34px;--icon-disc-round:30px;--corner-disc-shrink:2px;
--tile-header-icon-top:14px;--tile-header-icon-left:10px;--camera-title-pad:10px;--icon-size:20px;}
.tile{position:relative;width:92px;height:76px}
</style></head><body>
<div class="tile camera camera-picture camera-head-cut" id="cut" style="--camera-head-card:rgb(29, 57, 70)"><i class="mdi tile-icon">V</i><div class="tile-title">Waveshare Camera</div></div>
<div class="tile camera camera-picture" id="whole" style="width:194px;--camera-head-card:rgb(29, 57, 70)"><i class="mdi tile-icon">V</i><div class="tile-title">Livingroom</div></div>
<div class="tile camera camera-picture" id="filled" style="width:194px;--camera-head-card:rgb(29, 57, 70);--tile-cut:#1d4a3a"><i class="mdi tile-icon">V</i><div class="tile-title">Filled</div></div>
<pre id="result"></pre><script>
try {
  const check = (ok, message) => { if (!ok) throw Error(message); };
  const tile = id => document.getElementById(id).getBoundingClientRect();
  const circle = id => {
    const icon = document.querySelector('#' + id + ' > .tile-icon');
    const after = getComputedStyle(icon, '::after');
    const box = icon.getBoundingClientRect();
    const left = box.left + parseFloat(after.left), top = box.top + parseFloat(after.top);
    return {left, top, width: parseFloat(after.width), height: parseFloat(after.height), opacity: after.opacity};
  };
  const title = id => document.querySelector('#' + id + ' > .tile-title');
  for (const id of ['cut', 'whole']) {
    const c = circle(id), pill = title(id).getBoundingClientRect();
    check(c.opacity === '1', id + ': the circle shows, opacity ' + c.opacity);
    check(c.width === c.height, id + ': a square corner circle');
    check(pill.height === c.height, id + ': pill ' + pill.height + ' as high as the circle ' + c.height);
    check(Math.abs(pill.top - c.top) <= 0.5, id + ': pill and circle on one line');
    // At the circle's left edge: its rounding lies under the circle, no
    // notch where both meet (user 2026-12-11).
    check(Math.abs(pill.left - c.left) <= 0.5, id + ': the pill starts at the left edge of the circle, ' + pill.left + ' vs ' + c.left);
    const before = getComputedStyle(title(id), '::before');
    check(before.backgroundColor === 'rgb(29, 57, 70)', id + ': the pill in the card color, ' + before.backgroundColor);
    const textStart = pill.left + parseFloat(getComputedStyle(title(id)).paddingLeft);
    check(textStart >= c.left + c.width, id + ': the title after the circle');
  }
  // Cut: the pill up to the right inset (compact inset + corner shrink).
  const cut = title('cut').getBoundingClientRect();
  check(Math.abs(cut.right - (tile('cut').right - 4)) <= 0.5, 'cut: the pill to the right inset, ends at ' + cut.right);
  check(getComputedStyle(title('cut')).textOverflow === 'ellipsis', 'cut: the title ends with dots');
  // With Fill the card's tinted color (--tile-cut from applyIconDiscTint).
  check(getComputedStyle(title('filled'), '::before').backgroundColor === 'rgb(29, 74, 58)',
    'filled: the pill in the fill, ' + getComputedStyle(title('filled'), '::before').backgroundColor);
  // Whole: the pill ends after the title.
  check(title('whole').getBoundingClientRect().right < tile('whole').right - 10, 'whole: the pill ends after the title');
  document.body.dataset.result = 'pass';
} catch (error) { document.body.dataset.result = 'fail'; document.getElementById('result').textContent = error.message; }
</script></body></html>`;
try { runDomHarness({label: 'Camera head CSS', html, tmpPrefix: 'hometiles-camera-head-'}); }
catch (error) { throw Error(error.message.match(/<pre id="result">([\s\S]*?)<\/pre>/)?.[1] || error.message.slice(0, 300)); }
console.log('Camera head: the circle always shows, a card-colored pill as high as it from its left edge, cut to the right inset');
