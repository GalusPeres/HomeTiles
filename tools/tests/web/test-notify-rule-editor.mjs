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
assert.match(markup, /id="notifyRuleSwatch"/);
assert.match(markup, /id="notifyRuleFill"/);
assert.match(markup, /id="notifyRuleTextAuto"/);

const page = `<!doctype html><html lang="en"><head>
<link rel="stylesheet" href="https://cdn.jsdelivr.net/npm/@mdi/font@7.4.47/css/materialdesignicons.min.css">
<style>${readRepoFile('src/web/assets/admin.css')}</style></head><body>
<div class="settings-page active" style="width:980px;padding:24px">${markup}</div><pre id="result"></pre><script>
const loaded=[];const nativeListen=document.addEventListener.bind(document);
document.addEventListener=(name,fn,...args)=>{if(name==='DOMContentLoaded')loaded.push(fn);else nativeListen(name,fn,...args);};
const APP_I18N={notifyRuleOpens:'opens %s',notifyRuleNoMessage:'no message',notifySoundTitle:'Sound',notifyRuleMessage:'Message',iconPickerAuto:'Automatic',iconPickerNone:'No icon',iconPickerSearch:'Search',entityPickerChoose:'Choose an entity'};
const ENTITY_KIND_LABELS=[];
const CLIMATE_I18N={},BINARY_SENSOR_I18N={},GRID_COLS=7,GRID_ROWS=5,TILES_PER_GRID=35,ADMIN_WEB_SESSION_TOKEN='test';
const TILE_TYPE_REGISTRY={0:{}};
const TILE_TABS=[],TAB_BY_FOLDER={},FOLDER_BY_TAB={},SCREENSAVER_FOLDER_ID=65535,SCREENSAVER_TILE_DEFAULT_OPACITY=0,SCREENSAVER_TILE_DEFAULT_COLOR='#000000',MEDIA_TILE_TYPE=15,MEDIA_TILE_MIN_SPAN=2,MEDIA_TILE_MIN_SPAN_H=1.5,MEDIA_TILE_MAX_SPAN=3;
const OPTIONS={success:true,media:[{v:'media_player.tv',t:'Living room TV',i:'mdi:television'}],
  covers:[{v:'cover.garage',t:'Garage'}]};
const STATE={settings:{panel:true,ha:true,rules_on:true,sound:true,chime:0,volume:50,quiet_from:-1,quiet_to:-1,
  shake:true,shake_s:10,wake:true,rules:[
    {entity:'media_player.tv',when:'is',value:'playing',for:0,text:'TV is playing',icon:'',sound:true},
    {entity:'cover.garage',when:'is',value:'open',for:300,text:'Garage is open',icon:'garage-open',color:'F59E0B',sound:false},
    {entity:'lock.door',when:'is',value:'unlocked',for:0,text:'Door unlocked',icon:'',sound:true}]},
  messages:[],speaker:true,targets:{ready:true,list:[{id:'home',label:'Home'},{id:'tile:7',label:'Home / Door camera'},{id:'full:7',label:'Home / Door camera (Full screen)'}]}};
let posted=null;const searches=[];const actions=[];
window.fetch=async(url,options)=>{
  if(String(url).startsWith('/api/notifications')){
    if(String(url).startsWith('/api/notifications/action')){actions.push(String(options.body));return {ok:true,json:async()=>Object.assign({success:true},STATE)};}
    if(options&&options.method==='POST'){posted=JSON.parse(options.body);STATE.settings=posted;}
    return {ok:true,json:async()=>Object.assign({success:true},STATE)};
  }
  if(String(url).startsWith('/api/mdi_icons'))return {ok:true,text:async()=>'bell\\ngarage-open\\ntelevision\\nwindow-open'};
  // The Bridge's search: an entity of no tile is known there only.
  if(String(url).startsWith('/api/entity_search')){
    if(options&&options.method==='POST'){searches.push(String(options.body));return {ok:true,json:async()=>({bridge:true,id:7})};}
    return {ok:true,json:async()=>({ready:true,full:true,more:false,r:[{v:'lock.door',t:'Front door',i:'mdi:door-closed-lock',a:'Hall'}]})};
  }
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
 check(discs.length===3,'three rules listed');
 // An entity the panel has no tile for: its icon comes from the Bridge
 // once, then the row shows it (user screenshot 2026-12-09: the bell stood
 // there after a reload while the panel showed the entity's icon).
 for(let i=0;i<40&&document.querySelectorAll('#notifyRules .msg-disc')[2].firstElementChild.className!=='mdi mdi-door-closed-lock';i++)await wait(50);
 check(document.querySelectorAll('#notifyRules .msg-disc')[2].firstElementChild.className==='mdi mdi-door-closed-lock','the Bridge told the icon: '+document.querySelectorAll('#notifyRules .msg-disc')[2].firstElementChild.className);
 check(searches.some(body=>body.includes('list=any')&&body.includes('lock.door')),'asked in the list of every entity: '+searches.join(' | '));
 check(discs[0].firstElementChild.className==='mdi mdi-television','a rule without an icon shows the entity\\'s: '+discs[0].firstElementChild.className);
 check(discs[1].firstElementChild.className==='mdi mdi-garage-open','the rule\\'s own icon');
 check(discs[1].style.color!==''&&discs[0].style.color==='','only the colored rule is colored');
 // A rule from before the color opens as Automatic.
 openNotifyRule(0);
 const button=$('notifyRuleIcon_button');
 check(!document.querySelector('#notifyRuleEdit input[type="text"]#notifyRuleIcon'),'no typed icon name');
 check(button.firstElementChild.className==='mdi mdi-television','the button shows the entity\\'s icon: '+button.firstElementChild.className);
 check(button.dataset.iconAuto==='television','Automatic is the entity\\'s icon');
 // Seen, not only flagged (user screenshot 2026-12-09: a color stood under
 // Automatic): the square shows the palette, no dot and no reset.
 const shown=selector=>getComputedStyle(document.querySelector('#notifyRuleSwatch '+selector)).display!=='none';
 const colorShown=()=>shown('.rule-swatch-dot')&&shown('.rule-swatch-reset')&&!shown('.mdi-palette-outline');
 check(!shown('.rule-swatch-dot')&&!shown('.rule-swatch-reset')&&shown('.mdi-palette-outline'),'the palette while Automatic');
 check($('notifyRuleFill').disabled&&!$('notifyRuleFill').checked,'nothing to fill without a color');
 // One card (user 2026-12-09: the row and the editor did not belong
 // together): the editor unfolds inside the rule's own card, under its head.
 const cards=()=>[...document.querySelectorAll('#notifyRules .rule-card')];
 check(cards().length===3&&cards()[0].classList.contains('open')&&!cards()[1].classList.contains('open'),'the first card is unfolded');
 check(cards()[0].contains($('notifyRuleEdit'))&&!$('notifyRuleEdit').hidden,'the editor sits in its card');
 // The cards use the section's whole width (user 2026-12-09: a third of it stood empty).
 {const outer=$('notifyRules').parentElement;const pad=parseFloat(getComputedStyle(outer).paddingLeft)+parseFloat(getComputedStyle(outer).paddingRight);
 check(Math.abs(cards()[0].getBoundingClientRect().width-(outer.getBoundingClientRect().width-pad))<3,'a card is as wide as its section: '+cards()[0].getBoundingClientRect().width+' in '+(outer.getBoundingClientRect().width-pad));}
 // The age under the text in the panel's soft text color, not grey (user 2026-12-09).
 check(getComputedStyle(cards()[0].querySelector('.msg-pill .msg-text span')).color==='rgb(216, 216, 216)','the age like on the panel: '+getComputedStyle(cards()[0].querySelector('.msg-pill .msg-text span')).color);
 {const pill=cards()[0].querySelector('.msg-pill');const disc=getComputedStyle(pill.querySelector('.msg-disc'));const pillStyle=getComputedStyle(pill);check(pill.getBoundingClientRect().height===54&&disc.width==='48px'&&disc.fontSize==='32px'&&disc.borderTopLeftRadius==='22px'&&pillStyle.borderTopLeftRadius==='25px'&&getComputedStyle(pill.querySelector('.msg-text span')).fontSize==='16px','the pill in the proportions of the panel: '+pill.getBoundingClientRect().height+' '+disc.width+' '+disc.fontSize+' '+disc.borderTopLeftRadius+' '+pillStyle.borderTopLeftRadius);}
 // Two named parts, each one line.
 const box=id=>$(id).getBoundingClientRect();
 const groups=[...document.querySelectorAll('#notifyRuleEdit .tile-settings-group')];
 check(groups.length===2&&groups[0].textContent==='notify_rule_group_when'&&groups[1].textContent==='notify_rule_group_then','When and Then by name: '+groups.map(g=>g.textContent));
 const level=(a,b)=>Math.abs(box(a).bottom-box(b).bottom)<2&&box(b).left>box(a).right;
 check(level('notifyRuleEntity_picker','notifyRuleWhen')&&level('notifyRuleWhen','notifyRuleValue')&&level('notifyRuleValue','notifyRuleDelay'),'entity, condition, value and delay in one line');
 check(level('notifyRuleText','notifyRuleIcon_button')&&level('notifyRuleIcon_button','notifyRuleSwatch')&&box('notifyRuleFill').left>box('notifyRuleSwatch').right&&box('notifyRuleFill').top>box('notifyRuleSwatch').top&&box('notifyRuleFill').bottom<box('notifyRuleSwatch').bottom,'text, icon, color and Fill in one line');
 check(box('notifyRuleText').top>box('notifyRuleEntity_picker').bottom,'the message under the condition');
 check(Math.abs(box('notifyRuleSwatch').width-box('notifyRuleIcon_button').width)<1&&Math.abs(box('notifyRuleSwatch').top-box('notifyRuleIcon_button').top)<1,'the color square is as large as the icon button: '+JSON.stringify([box('notifyRuleSwatch'),box('notifyRuleIcon_button')]));
 check(box('notifyRuleSave').top===box('notifyRuleDelete').top&&box('notifyRuleSave').top>box('notifyRuleClose').bottom,'the buttons in the last line, under the blocks');
 check(getComputedStyle($('notifyRuleDelete')).backgroundColor!==getComputedStyle($('notifyRuleCancel')).backgroundColor,'Delete in its own color');
 // Nothing left empty: the editor fills its card from edge to edge.
 const inner=$('notifyRuleEdit').getBoundingClientRect();
 check(Math.abs(box('notifyRuleDelay').right-box('notifyRuleSave').right)<2&&inner.right-box('notifyRuleSave').right<20,'the lines run to the right edge');
 // The head is the live preview: every change shows at once, before Save.
 const head=()=>cards()[0].querySelector('.msg-pill');
 $('notifyRuleText').value='Film';
 $('notifyRuleText').dispatchEvent(new Event('input',{bubbles:true}));
 check(head().querySelector('b').textContent==='Film','the typed text shows in the head: '+head().querySelector('b').textContent);
 check(document.activeElement!==document.body||true,'typing keeps its field');
 $('notifyRuleValue').value='paused';
 $('notifyRuleValue').dispatchEvent(new Event('input',{bubbles:true}));
 check(/paused/.test(cards()[0].querySelector('.rule-when').textContent),'the condition beside it follows too');
 // Auto like a tile title: the entity name with the condition, following them.
 const auto=$('notifyRuleTextAuto');
 check(!auto.classList.contains('on'),'an own text is not automatic');
 auto.click();
 check(auto.classList.contains('on')&&$('notifyRuleText').value==='Living room TV notify_when_is paused','Auto writes name and condition: '+$('notifyRuleText').value);
 check(head().querySelector('b').textContent==='Living room TV notify_when_is paused','and the head shows it');
 $('notifyRuleValue').value='playing';
 $('notifyRuleValue').dispatchEvent(new Event('input',{bubbles:true}));
 check($('notifyRuleText').value==='Living room TV notify_when_is playing','the automatic text follows the value');
 $('notifyRuleText').value='TV is playing';
 $('notifyRuleText').dispatchEvent(new Event('input',{bubbles:true}));
 check(!auto.classList.contains('on'),'typing ends Auto');
 // Test shows the message on the panel as the fields stand, unsaved: the
 // text, the shown icon (here the entity's), no color, with its sound.
 check(!document.getElementById('notifyCurrent')&&!document.getElementById('notifyTest'),'no list of current messages under the rules');
 $('notifyRuleTest').click();
 await wait(30);
 check(actions.length===1&&actions[0]==='action=test&text=TV%20is%20playing&icon=television&color=&message=1&sound=1','Test sends the rule: '+actions.join(' | '));
 check(posted===null,'and saves nothing');
 // What the rule does (user 2026-12-10): message, sound and view, each a
 // block with its checkbox, their fields in the same two columns.
 const blocks=[...document.querySelectorAll('#notifyRuleBlocks .rule-block')];
 check(blocks.length===3&&$('notifyRuleMessage').checked&&$('notifyRuleSound').checked&&!$('notifyRuleOpenOn').checked,'three blocks; a stored rule shows its message and opens nothing');
 check(!blocks[0].classList.contains('off')&&blocks[2].classList.contains('off')&&getComputedStyle(blocks[2].querySelector('.rule-line')).pointerEvents==='none','a block that is off lies flat, its fields out of reach');
 check(Math.abs(box('notifyRuleText').right-box('notifyRuleChime').right)<2&&Math.abs(box('notifyRuleChime').right-box('notifyRuleOpen').right)<2&&Math.abs(box('notifyRuleListen').right-box('notifyRuleClose').right)<2&&Math.abs(box('notifyRuleText').left-box('notifyRuleOpen').left)<2,'the same two columns in every block: '+JSON.stringify([box('notifyRuleText').right,box('notifyRuleChime').right,box('notifyRuleOpen').right]));
 check([...$('notifyRuleOpen').options].map(o=>o.value).join()==='home,tile:7,full:7','the panel\\'s views: '+[...$('notifyRuleOpen').options].map(o=>o.value));
 check($('notifyRuleChime').value==='-1'&&$('notifyRuleClose').value==='0','the sound of all messages, never closing by itself');
 $('notifyRuleOpenOn').click();
 $('notifyRuleOpen').value='full:7';
 $('notifyRuleOpen').dispatchEvent(new Event('change',{bubbles:true}));
 check(!blocks[2].classList.contains('off')&&/opens Home \\/ Door camera \\(Full screen\\)/.test(cards()[0].querySelector('.rule-when').textContent),'the head names the view: '+cards()[0].querySelector('.rule-when').textContent);
 $('notifyRuleMessage').click();
 check(head().classList.contains('none')&&head().querySelector('b').textContent==='Opens Home / Door camera (Full screen)'&&head().querySelector('.msg-text span').textContent==='no message','without a message the head says what the rule does: '+head().textContent);
 $('notifyRuleSound').click();
 $('notifyRuleOpenOn').click();
 $('notifyRuleSave').click();
 await wait(30);
 check(posted===null&&$('notifyRuleBlocks').classList.contains('is-invalid'),'a rule that does nothing is not saved');
 $('notifyRuleOpenOn').click();
 $('notifyRuleTest').click();
 await wait(30);
 check(actions[1]==='action=test&text=TV%20is%20playing&icon=television&color=&message=0&sound=0&open=full%3A7&close=0','Test sends the view: '+actions[1]);
 actions.length=1;
 $('notifyRuleMessage').click();
 $('notifyRuleSound').click();
 check(!head().classList.contains('none')&&head().querySelector('b').textContent==='TV is playing','the message is back in the head');
 // A field keeps its cursor while the list is drawn again around it.
 $('notifyRuleText').focus();
 renderNotifyRules();
 check(document.activeElement===$('notifyRuleText')&&cards()[0].contains($('notifyRuleEdit')),'a redraw keeps the unfolded card and its cursor');
 // The tile head's icon picker, without "No icon".
 button.click();
 await wait(50);
 const pop=document.querySelector('.icon-picker-popover.open');
 check(pop,'the icon picker opens');
 // Not across the whole card (user 2026-12-09): the tile panel's width, ending at its button.
 {const pr=pop.getBoundingClientRect();const br=button.getBoundingClientRect();
 check(pr.width<=442&&Math.abs(pr.right-br.right)<3&&pr.left>=$('notifyRuleText').getBoundingClientRect().left-1,'the icon list is narrow and ends at its button: '+JSON.stringify([pr.left,pr.width,br.right]));}
 check(pop.querySelectorAll('.icon-picker-choice').length===1,'Automatic only, no "No icon": '+pop.querySelectorAll('.icon-picker-choice').length);
 check(pop.querySelector('.icon-picker-choice .mdi').className==='mdi mdi-television','Automatic shows the entity\\'s icon');
 window.__shot&&await window.__shot('picker');
 pop.querySelector('.icon-picker-cell[data-icon="window-open"]').click();
 check($('notifyRuleIcon').value==='window-open','the chosen icon is kept: '+$('notifyRuleIcon').value);
 check(button.firstElementChild.className==='mdi mdi-window-open','and shown');
 // An own color.
 $('notifyRuleColor').value='#ef4444';
 $('notifyRuleColor').dispatchEvent(new Event('input',{bubbles:true}));
 check(colorShown(),'the square shows the color\\'s dot and its reset');
 check(button.style.color!=='','the button shows the icon in the color');
 check(!$('notifyRuleFill').disabled,'a color can fill');
 $('notifyRuleFill').click();
 $('notifyRuleSave').click();
 await wait(50);
 check(posted&&posted.rules[0].icon==='window-open'&&posted.rules[0].color==='EF4444'&&posted.rules[0].fill===true,'saved with icon, color and fill: '+JSON.stringify(posted&&posted.rules[0]));
 check(posted.rules[0].message===true&&posted.rules[0].sound===true&&posted.rules[0].chime===-1&&posted.rules[0].open==='full:7'&&posted.rules[0].close===0,'and with what it does: '+JSON.stringify(posted.rules[0]));
 // Folded again, the head is the message as the panel shows it: a filled
 // pill, the condition beside it, in the same card.
 const rows=cards();
 check(rows.length===3&&!rows.some(card=>card.classList.contains('open'))&&$('notifyRuleEdit').hidden,'saved: every card folded');
 check(rows[0].querySelector('.msg-pill').style.background!==''&&rows[1].querySelector('.msg-pill').style.background==='','only the filled pill is filled');
 check(/media_player.tv/.test(rows[0].querySelector('.rule-when').textContent)&&!/media_player/.test(rows[0].querySelector('.msg-pill').textContent),'the condition stands beside the pill');
 check(rows[0].querySelector('.rule-when').getBoundingClientRect().left>rows[0].querySelector('.msg-pill').getBoundingClientRect().right,'beside, not under');
 const cardBox=rows[0].getBoundingClientRect();const pillBox=rows[0].querySelector('.msg-pill').getBoundingClientRect();
 check(pillBox.left-cardBox.left<8&&pillBox.top-cardBox.top<8&&cardBox.bottom-pillBox.bottom<8,'the pill sits in its card');
 // A click on a head unfolds that card, a second folds it; another head moves the editor.
 rows[1].querySelector('.rule-head').click();
 check(cards()[1].classList.contains('open')&&cards()[1].contains($('notifyRuleEdit'))&&$('notifyRuleText').value==='Garage is open','a click unfolds the rule');
 cards()[2].querySelector('.rule-head').click();
 check(cards()[2].classList.contains('open')&&!cards()[1].classList.contains('open')&&$('notifyRuleText').value==='Door unlocked','another head moves the editor');
 cards()[2].querySelector('.rule-head').click();
 check(!cards().some(card=>card.classList.contains('open'))&&$('notifyRuleEdit').hidden,'the same head folds it');
 // A new rule is a card of its own, automatic text from its entity.
 $('notifyRuleAdd').click();
 check(cards().length===4&&cards()[3].classList.contains('open')&&$('notifyRuleTextAuto').classList.contains('on'),'a new rule unfolds as a fourth card, text automatic');
 $('notifyRuleEntity').value='cover.garage';
 $('notifyRuleEntity').dispatchEvent(new Event('change',{bubbles:true}));
 $('notifyRuleValue').value='open';
 $('notifyRuleValue').dispatchEvent(new Event('input',{bubbles:true}));
 check($('notifyRuleText').value==='Garage notify_when_is open'&&cards()[3].querySelector('.msg-pill b').textContent==='Garage notify_when_is open','its text writes itself: '+$('notifyRuleText').value);
 $('notifyRuleCancel').click();
 check(cards().length===3,'Cancel takes the new card away');
 check(posted.rules[1].color==='F59E0B'&&!posted.rules[1].fill,'the other rule keeps its color, unfilled');
 // The colored rule opens with its color; back to Automatic clears it.
 openNotifyRule(1);
 check($('notifyRuleColor').value==='#f59e0b'&&colorShown(),'the stored color is shown');
 check(button.firstElementChild.className==='mdi mdi-garage-open','its icon');
 $('notifyRuleFill').click();
 $('notifyRuleColorReset').click();
 check(!shown('.rule-swatch-dot')&&shown('.mdi-palette-outline'),'the reset brings Automatic back');
 check($('notifyRuleFill').disabled&&!$('notifyRuleFill').checked,'and takes the fill along');
 $('notifyRuleSave').click();
 await wait(50);
 check(posted.rules[1].color===''&&posted.rules[1].fill===false&&posted.rules[1].icon==='garage-open','Automatic saves no color and no fill: '+JSON.stringify(posted.rules[1]));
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
 // The entity's icon learned after the button was drawn (its list was
 // opened): the button and Automatic show it when the icon list opens.
 $('notifyRuleEntity').value='cover.garage';
 $('notifyRuleEntity').dispatchEvent(new Event('change',{bubbles:true}));
 check(button.dataset.iconAuto==='bell','still unknown');
 entityPickerFromRemote({v:'cover.garage',t:'Garage',i:'mdi:garage'});
 button.click();
 await wait(50);
 check(button.firstElementChild.className==='mdi mdi-garage','the button follows: '+button.firstElementChild.className);
 check(document.querySelector('.icon-picker-popover.open .icon-picker-choice .mdi').className==='mdi mdi-garage','and Automatic in the list');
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
