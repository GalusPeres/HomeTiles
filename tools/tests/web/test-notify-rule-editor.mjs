// A notification rule's icon and color (user 2026-12-09: the icon was a
// typed name, a wrong one left an empty circle, and a rule had no color).
// Runs the real bundle on the page's own markup (web_admin_html.cpp) in a
// headless browser: the icon button opens the tile head's icon picker
// without "No icon", Automatic shows the entity's own icon, the color row is
// the tile's Automatic / Custom choice, and the saved rule carries both. A
// rule stored without a color opens as Automatic.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';

import {inlineScriptSafe, readAdminDeliverySource, readRepoFile} from '../../lib/admin-source.mjs';
import {runDomHarness} from '../../lib/headless-dom.mjs';

// The page's markup as the server writes it; a label is its Strings name.
const cpp = readRepoFile('src/web/server/render/web_admin_html.cpp').replace(/\r\n/g, '\n');
const body = cpp.slice(cpp.indexOf('static void appendNotificationSettingsHtml'), cpp.indexOf('// One entry of the Settings list'));
let markup = '';
for (const part of body.matchAll(/R"html\(([\s\S]*?)\)html"|appendHtmlEscaped\(html, tr\.(\w+)\);/g)) {
  markup += part[1] !== undefined ? part[1] : part[2];
}
assert.match(markup, /id="notifyRuleIcon_button"/);
assert.match(markup, /id="notifyRuleColorModes"/);

const page = `<!doctype html><html lang="en"><head>
<link rel="stylesheet" href="https://cdn.jsdelivr.net/npm/@mdi/font@7.4.47/css/materialdesignicons.min.css">
<style>${readRepoFile('src/web/assets/admin.css')}</style></head><body>
<div class="settings-page active" style="width:980px;padding:24px">${markup}</div><pre id="result"></pre><script>
const loaded=[];const nativeListen=document.addEventListener.bind(document);
document.addEventListener=(name,fn,...args)=>{if(name==='DOMContentLoaded')loaded.push(fn);else nativeListen(name,fn,...args);};
const APP_I18N={iconPickerAuto:'Automatic',iconPickerNone:'No icon',iconPickerSearch:'Search',entityPickerChoose:'Choose an entity'};
const ENTITY_KIND_LABELS=[];
const CLIMATE_I18N={},BINARY_SENSOR_I18N={},GRID_COLS=7,GRID_ROWS=5,TILES_PER_GRID=35,ADMIN_WEB_SESSION_TOKEN='test';
const TILE_TYPE_REGISTRY={0:{}};
const TILE_TABS=[],TAB_BY_FOLDER={},FOLDER_BY_TAB={},SCREENSAVER_FOLDER_ID=65535,SCREENSAVER_TILE_DEFAULT_OPACITY=0,SCREENSAVER_TILE_DEFAULT_COLOR='#000000',MEDIA_TILE_TYPE=15,MEDIA_TILE_MIN_SPAN=2,MEDIA_TILE_MAX_SPAN=3;
const OPTIONS={success:true,media:[{v:'media_player.tv',t:'Living room TV',i:'mdi:television'}],
  covers:[{v:'cover.garage',t:'Garage'}]};
const STATE={settings:{panel:true,ha:true,rules_on:true,sound:true,chime:0,volume:50,quiet_from:-1,quiet_to:-1,
  shake:true,shake_s:10,wake:true,rules:[
    {entity:'media_player.tv',when:'is',value:'playing',for:0,text:'TV is playing',icon:'',sound:true},
    {entity:'cover.garage',when:'is',value:'open',for:300,text:'Garage is open',icon:'garage-open',color:'F59E0B',sound:false}]},
  messages:[]};
let posted=null;
window.fetch=async(url,options)=>{
  if(String(url).startsWith('/api/notifications')){
    if(options&&options.method==='POST'){posted=JSON.parse(options.body);STATE.settings=posted;}
    return {ok:true,json:async()=>Object.assign({success:true},STATE)};
  }
  if(String(url).startsWith('/api/mdi_icons'))return {ok:true,text:async()=>'bell\\ngarage-open\\ntelevision\\nwindow-open'};
  if(String(url).startsWith('/api/entity_search'))return {ok:true,json:async()=>({bridge:false})};
  return {ok:true,json:async()=>OPTIONS,text:async()=>''};
};
${inlineScriptSafe(readAdminDeliverySource())}
(async()=>{try{
 const check=(v,m)=>{if(!v)throw Error(m);};
 const $=id=>document.getElementById(id);
 const wait=ms=>new Promise(r=>setTimeout(r,ms));
 await fetchEntityOptions();
 bindNotifications();
 await loadNotifications();
 // The list: the entity's own icon without one of the rule, the rule's icon in its color.
 const discs=[...document.querySelectorAll('#notifyRules .msg-disc')];
 check(discs.length===2,'two rules listed');
 check(discs[0].firstElementChild.className==='mdi mdi-television','a rule without an icon shows the entity\\'s: '+discs[0].firstElementChild.className);
 check(discs[1].firstElementChild.className==='mdi mdi-garage-open','the rule\\'s own icon');
 check(discs[1].style.color!==''&&discs[0].style.color==='','only the colored rule is colored');
 // A rule from before the color opens as Automatic.
 openNotifyRule(0);
 const button=$('notifyRuleIcon_button');
 check(!document.querySelector('#notifyRuleEdit input[type="text"]#notifyRuleIcon'),'no typed icon name');
 check(button.firstElementChild.className==='mdi mdi-television','the button shows the entity\\'s icon: '+button.firstElementChild.className);
 check(button.dataset.iconAuto==='television','Automatic is the entity\\'s icon');
 check($('notifyRuleColorRow').hidden,'no color field while Automatic');
 check(document.querySelector('[data-notify-color="auto"]').classList.contains('active'),'Automatic is chosen');
 // The tile head's icon picker, without "No icon".
 button.click();
 await wait(50);
 const pop=document.querySelector('.icon-picker-popover.open');
 check(pop,'the icon picker opens');
 check(pop.querySelectorAll('.icon-picker-choice').length===1,'Automatic only, no "No icon": '+pop.querySelectorAll('.icon-picker-choice').length);
 check(pop.querySelector('.icon-picker-choice .mdi').className==='mdi mdi-television','Automatic shows the entity\\'s icon');
 window.__shot&&await window.__shot('picker');
 pop.querySelector('.icon-picker-cell[data-icon="window-open"]').click();
 check($('notifyRuleIcon').value==='window-open','the chosen icon is kept: '+$('notifyRuleIcon').value);
 check(button.firstElementChild.className==='mdi mdi-window-open','and shown');
 // An own color.
 document.querySelector('[data-notify-color="own"]').click();
 check(!$('notifyRuleColorRow').hidden,'the color field shows');
 $('notifyRuleColor').value='#ef4444';
 $('notifyRuleColor').dispatchEvent(new Event('input',{bubbles:true}));
 check(button.style.color!=='','the button shows the icon in the color');
 $('notifyRuleSave').click();
 await wait(50);
 check(posted&&posted.rules[0].icon==='window-open'&&posted.rules[0].color==='EF4444','saved with icon and color: '+JSON.stringify(posted&&posted.rules[0]));
 check(posted.rules[1].color==='F59E0B','the other rule keeps its color');
 // The colored rule opens with its color; back to Automatic clears it.
 openNotifyRule(1);
 check($('notifyRuleColor').value==='#f59e0b'&&!$('notifyRuleColorRow').hidden,'the stored color is shown');
 check(button.firstElementChild.className==='mdi mdi-garage-open','its icon');
 document.querySelector('[data-notify-color="auto"]').click();
 $('notifyRuleSave').click();
 await wait(50);
 check(posted.rules[1].color===''&&posted.rules[1].icon==='garage-open','Automatic saves no color: '+JSON.stringify(posted.rules[1]));
 // Another entity: another automatic icon.
 openNotifyRule(0);
 $('notifyRuleIcon').value='';
 $('notifyRuleIcon').dispatchEvent(new Event('input',{bubbles:true}));
 $('notifyRuleEntity').value='cover.garage';
 $('notifyRuleEntity').dispatchEvent(new Event('change',{bubbles:true}));
 check(button.dataset.iconAuto==='bell','an entity without an icon: the bell');
 $('notifyRuleEntity').value='media_player.tv';
 $('notifyRuleEntity').dispatchEvent(new Event('change',{bubbles:true}));
 check(button.firstElementChild.className==='mdi mdi-television','the entity\\'s icon again');
 document.body.dataset.result='pass';
}catch(error){document.body.dataset.result='fail';document.getElementById('result').textContent=error.stack;}})();
</script></body></html>`;

// For a look at it: node tools/tests/web/test-notify-rule-editor.mjs --page <file>
const keep = process.argv.indexOf('--page');
if (keep > 0) {
  fs.mkdirSync(path.dirname(process.argv[keep + 1]), {recursive: true});
  fs.writeFileSync(process.argv[keep + 1], page, 'utf8');
}
let checked = false;
try {
  checked = runDomHarness({label: 'Notification rule editor', html: page, tmpPrefix: 'hometiles-notify-rule-',
    extraArgs: ['--virtual-time-budget=5000']}) !== false;
} catch (error) {
  throw Error(error.message.match(/<pre id="result">([\s\S]*?)<\/pre>/)?.[1] || error.message.slice(0, 800));
}
console.log(checked ? 'notification rule: icon picker and color like a tile, saved with the rule'
  : 'SKIP: notification rule editor needs a browser');
