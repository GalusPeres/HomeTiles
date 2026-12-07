// A page's folder tile has no place on a bar layout's Home (applyLayoutPlaces
// hides it). v0.9.9 could still keep one: an S3 export (2026-12-07) carried
// the Radio page tile's old place [0,2,1,0.5] under the camera tile
// [0,2,1,1], and every import of it stopped at the head bar layout with
// "Tile overlaps", also on a freshly reset panel. The layout save skips a
// page tile's place (and removes it), and a grid save never writes one.
import assert from 'node:assert/strict';
import fs from 'node:fs';

const read = path => fs.readFileSync(new URL('../../../' + path, import.meta.url), 'utf8');
const slice = (text, start, end) => {
  const from = text.indexOf(start);
  assert.ok(from >= 0, 'missing ' + start);
  const to = text.indexOf(end, from + start.length);
  assert.ok(to > from, 'missing end ' + end);
  return text.slice(from, to);
};

// POST /api/layouts: the places of a bar layout's Home. A page tile's place
// is left out before the size and overlap checks, so a stale one cannot
// refuse the save.
const handlers = read('src/web/server/handlers/web_admin_tiles.cpp');
const readPlaces = slice(handlers, 'const char* readFolderPlaces(', '\n}\n');
const skip = readPlaces.search(
  /if \(pages && tile->type == TILE_FOLDER &&\s*std::find\(pages->begin\(\), pages->end\(\), getNavigateTargetId\(\*tile\)\) != pages->end\(\)\) \{\s*continue;\s*\}/);
assert.ok(skip >= 0, 'A page tile\'s place is skipped');
assert.ok(skip < readPlaces.indexOf('return "Unsupported tile size";'), 'Skipped before the size check');
assert.ok(skip < readPlaces.indexOf('return "Tile overlaps";'), 'Skipped before the overlap check');
assert.ok(skip > readPlaces.indexOf('if (!tile) continue;'), 'Only for a tile that is there');
// Home's pages reach it only in the bar layouts; the classic layout keeps
// every place.
const save = slice(handlers, 'void WebAdminServer::handleSaveLayouts() {', '\n}\n');
assert.match(save, /const bool home_pages = layout != grid_layout::Layout::kClassic && folder_id == TileConfig::rootFolderId\(\);/);
assert.match(save, /readFolderPlaces\(folder\.value\(\)\.as<JsonObjectConst>\(\), \*grid, screen,\s*home_pages \? &pages : nullptr, places\)/);
// The skipped place is not in `places`, so the write removes it.
assert.match(save,
  /if \(entry != places\.end\(\) && tile\.type != TILE_BACK\) \{\s*tile_layouts::set\(layout, folder_id, tile\.view_id, entry->place\);\s*\} else \{\s*tile_layouts::remove\(layout, folder_id, tile\.view_id\);\s*\}/);

// A grid saved under a bar layout: a page tile on Home (shown when the grid
// was loaded with its classic places) gets no bar place, a stale one goes.
const tileConfig = read('src/tiles/config/tile_config.cpp');
const resolve = slice(tileConfig, 'static void resolveLayoutPlaces(', '\n}\n');
assert.match(resolve,
  /const bool page_tile = folder_id == TileConfig::rootFolderId\(\) && tile\.type == TILE_FOLDER &&\s*tile_layouts::page_number\(getNavigateTargetId\(tile\)\) > 0;\s*if \(page_tile\) \{\s*tile_layouts::remove\(active, folder_id, tile\.view_id\);\s*\} else if \(!tile\.layout_hidden && tile\.type != TILE_BACK\) \{\s*tile_layouts::set\(active, folder_id, tile\.view_id,/);
// Only after the classic layout returned: the classic layout keeps a page
// tile's place.
assert.ok(resolve.indexOf('if (active == Layout::kClassic) {') < resolve.indexOf('const bool page_tile'),
          'Pages only in the bar layouts');

console.log('layout page places ok');
