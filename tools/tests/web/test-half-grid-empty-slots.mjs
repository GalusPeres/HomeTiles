import assert from 'node:assert/strict';
import {extractDeliveredFunction, inlineScriptSafe, readRepoFile} from '../../lib/admin-source.mjs';
import {runDomHarness} from '../../lib/headless-dom.mjs';

// One free slot (1x1, or 1x0.5 where no whole cell fits) is centred under the pointer in half-cell steps; a new
// tile grows when a type needs more room, and a type without room cannot be chosen. Other empty tiles stay
// hidden.
const helpers=['clampInt','clampHalf','isCompactSensorType','isEditableValueType','supportsHalfSize','supportedTileLayout',
  'normalizeLayoutForTileType','normalizeTileLayout','constrainLayoutToTab','setGridItemPosition',
  'setTileGridPosition','layoutTiles','headBarLayout','placeCols','placeRows','tileTakesRoom','emptyOccupancy','markOccupied','slotFits','freeSlotNear','pointerGridPoint','firstFreeSlot',
  'occupiedFromGrid','freeSlotElement','enableFreeSlotHover','getTileElementLayout',
  'minimumTileSize','grownTileLayout','canPlaceTileLayout','canPlaceGridLayout','rectsOverlap','getTileLayoutFromData'].map(extractDeliveredFunction).join('\n');
const html=`<!doctype html><html><head><style>${readRepoFile('src/web/assets/admin.css')}
:root{--grid-cols:3;--grid-rows:3;--preview-cell-w:100px;--preview-cell-h:100px;--preview-gap:12px;--preview-pad:4px;--tile-radius:16px;}</style></head><body>
<div id="tab-tiles-test"><div class="tile-grid">${[14,14,5,0,0,0,0,0,0].map((type,i)=>`<div class="tile ${type?'filled':'empty'}" id="test-tile-${i}" data-index="${i}" data-type="${type}" onclick="selected=${i}"></div>`).join('')}</div></div><pre id="result"></pre><script>
${inlineScriptSafe(helpers)}
const GRID_COLS=3,GRID_ROWS=3,MEDIA_TILE_TYPE=15,MEDIA_TILE_MIN_SPAN=2,MEDIA_TILE_MIN_SPAN_H=1.5,MEDIA_TILE_MAX_SPAN=3,FREE_SLOT_SIZES=[[1,1],[1,.5]];
let currentTileTab='test',currentTileIndex=-1,selected=-1,firstRow=0,dragSource=null,resizeState=null,newTileSpot=null;
function firstAllowedGridRow(){return firstRow;}
function getTileGrid(){return document.querySelector('#tab-tiles-test .tile-grid');}
function getTilesData(){return window.testTiles||[];}
function getTileGridMetrics(){const grid=getTileGrid(),rect=grid.getBoundingClientRect();return {rect,padLeft:4,padTop:4,cellW:100,cellH:100,gapX:12,gapY:12};}
function selectTile(index){selected=index;}
const check=(v,m)=>{if(!v)throw Error(m);};
const visibleEmpty=()=>[...document.querySelectorAll('.tile.empty')].filter(el=>el.style.display!=='none');
const at=(col,row)=>{const r=getTileGrid().getBoundingClientRect();return {clientX:r.left+4+col*112+6,clientY:r.top+4+row*112+6};};
const move=(col,row)=>{const p=at(col,row);getTileGrid().dispatchEvent(new PointerEvent('pointermove',{bubbles:true,pointerType:'mouse',...p}));};
try{
 const tiles=[{type:14,col:0,row:0,span_w:3,span_h:.5},{type:14,col:0,row:.5,span_w:1.5,span_h:.5},{type:5,col:1,row:1,span_w:2,span_h:1},...Array.from({length:6},()=>({type:0}))];
 window.testTiles=tiles;
 layoutTiles('test',tiles);
 check(visibleEmpty().length===1,'Exactly one free slot is shown');
 const rest=getTileElementLayout('test',Number(visibleEmpty()[0].dataset.index));
 check(rest.col===0 && rest.row===1 && rest.span_w===1 && rest.span_h===1,'The resting slot is the first aligned 1x1 spot');
 enableFreeSlotHover('test');
 move(2,0.5);
 const half=getTileElementLayout('test',Number(document.querySelector('.tile.empty[data-free-slot="1"]').dataset.index));
 check(half.col===1.5 && half.row===.5 && half.span_w===1 && half.span_h===.5,'Only half a row is free there, so the slot is 1x0.5 on a half column');
 move(1.2,2.2);
 const whole=getTileElementLayout('test',Number(document.querySelector('.tile.empty[data-free-slot="1"]').dataset.index));
 check(whole.row===2 && whole.span_w===1 && whole.span_h===1 && whole.col<=1.2 && 1.2<whole.col+1,'Where a whole cell fits the slot is 1x1, centred under the pointer '+JSON.stringify(whole));
 check(visibleEmpty().length===1,'Hover never leaves a second placeholder behind');
 const slotEl=document.querySelector('.tile.empty.free-slot-hover');
 const r=slotEl.getBoundingClientRect();
 document.elementFromPoint(r.left+r.width/2,r.top+r.height/2).click();
 check(selected===Number(slotEl.dataset.index),'Clicking the hovered slot selects that new tile');
 // A picked new tile keeps its spot when a re-render recreates its element.
 const picked=Number(slotEl.dataset.index);
 currentTileIndex=picked;newTileSpot={tab:'test',index:picked,layout:{col:1.5,row:.5,span_w:1,span_h:.5}};
 ['col','row','spanW','spanH'].forEach(k=>delete slotEl.dataset[k]);
 layoutTiles('test',tiles);
 const kept=getTileElementLayout('test',picked);
 check(kept.col===1.5 && kept.row===.5 && kept.span_h===.5,'A picked 1x0.5 new tile never jumps back to a 1x1 slot');
 check(visibleEmpty().filter(el=>el!==slotEl).length===1,'Another free slot remains for the next new tile');
 // A new 1x0.5 tile grows for types that need a whole cell, or blocks them.
 newTileSpot={tab:'test',index:picked,layout:{col:0,row:1,span_w:1,span_h:.5}};
 // Weather needs a whole cell height; Switch may be half a row high since
 // its header layouts (tile_geometry::compact_switch), Text since 2026-10-12.
 const grown=grownTileLayout('test',12);
 check(grown && grown.col===0 && grown.row===1 && grown.span_h===1,'A weather tile grows the new tile downwards to 1x1');
 check(grownTileLayout('test',10).span_h===.5,'A text tile keeps the half height');
 check(grownTileLayout('test',5).span_h===.5,'A switch keeps the half height');
 check(grownTileLayout('test',1).span_h===.5,'A sensor keeps the half height');
 newTileSpot.layout={col:1.5,row:.5,span_w:1,span_h:.5};
 check(grownTileLayout('test',12)===null,'Without room a larger type cannot be chosen');
 // Media needs 2x2: without a free 2x2 spot it cannot be chosen, never
 // stretched over the neighbours (user 2026-10-31); an existing tile grows
 // to it where the room is free.
 newTileSpot.layout={col:0,row:2,span_w:1,span_h:1};
 check(grownTileLayout('test',15)===null,'A new tile without a free 2x2 spot cannot become Media');
 newTileSpot=null;currentTileIndex=1;
 check(grownTileLayout('test',15)===null,'An existing tile without room cannot become Media');
 currentTileIndex=2;
 const media=grownTileLayout('test',15);
 check(media && media.col===1 && media.row===1 && media.span_w===2 && media.span_h===2,'An existing tile grows to 2x2 where it is free '+JSON.stringify(media));
 const own=grownTileLayout('test',5);
 check(own && own.span_w===2 && own.span_h===1,'Its own type keeps its size');
 currentTileIndex=-1;newTileSpot=null;
 // A selected new tile still of type Empty does not block the free slot; the
 // slot may lie half a cell over it and takes the click.
 layoutTiles('test',tiles);
 const chosen=[...document.querySelectorAll('.tile.empty')].find(el=>el.style.display==='none');
 chosen.dataset.selected='1';chosen.classList.add('active');setTileGridPosition(chosen,0,2,1,1);chosen.style.display='';
 move(1,2.2);
 const hoverEl=document.querySelector('.tile.empty.free-slot-hover');
 const over=getTileElementLayout('test',Number(hoverEl.dataset.index));
 check(over.col===.5 && over.row===2,'The free slot may lie half a cell over a selected Empty tile '+JSON.stringify(over));
 const hr=hoverEl.getBoundingClientRect();
 document.elementFromPoint(hr.left+hr.width*.25,hr.top+hr.height/2).click();
 check(selected===Number(hoverEl.dataset.index),'The free slot takes the click where it lies over the selected tile');
 const typeSel=document.createElement('select');typeSel.id='test_tile_type';
 typeSel.innerHTML='<option value="0"></option><option value="5"></option>';document.body.append(typeSel);typeSel.value='5';
 move(1,2.2);
 const blocked=getTileElementLayout('test',Number(document.querySelector('.tile.empty.free-slot-hover').dataset.index));
 check(blocked.col===1 && blocked.row===2,'Once a type is chosen the selected tile blocks the free slot '+JSON.stringify(blocked));
 typeSel.remove();delete chosen.dataset.selected;chosen.classList.remove('active');chosen.style.display='none';
 check(supportedTileLayout(9,{col:0,row:0,span_w:1,span_h:.5}),'Clocks accept the half-height size');
 check(supportedTileLayout(5,{col:0,row:0,span_w:1,span_h:.5}),'Switches accept the half-height size');
 check(supportedTileLayout(10,{col:0,row:0,span_w:1,span_h:.5}),'Text accepts the half-height size');
 check(!supportedTileLayout(12,{col:0,row:0,span_w:1,span_h:.5}),'Weather still needs a whole cell height');
 check(supportedTileLayout(5,{col:.5,row:0,span_w:1.5,span_h:1}) && supportedTileLayout(12,{col:0,row:0,span_w:2.5,span_h:1.5}),'Every type resizes in half steps');
 check(supportedTileLayout(7,{col:0,row:0,span_w:1.5,span_h:1}),'Settings supports half-step widths');
 document.querySelectorAll('.tile-grid > .tile').forEach(el=>{el.className='tile empty';el.dataset.type='0';delete el.dataset.selected;});
 layoutTiles('test',Array.from({length:9},()=>({type:0})));
 check(visibleEmpty().length===1,'An empty grid shows one resting slot');
 firstRow=1;
 layoutTiles('test',Array.from({length:9},()=>({type:0})));
 for(const el of visibleEmpty())check(getTileElementLayout('test',Number(el.dataset.index)).row>=1,'Reserved screensaver rows stay untouched');
 document.body.dataset.result='pass';
}catch(error){document.body.dataset.result='fail';document.getElementById('result').textContent=error.stack;}
</script></body></html>`;
runDomHarness({label:'Half-grid free slot',html,tmpPrefix:'hometiles-half-empty-'});
