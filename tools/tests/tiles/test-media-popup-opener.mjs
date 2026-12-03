// Several Media tiles of one player: only the tile that opened the popup
// updates it (user 2026-12-03: in the simulator the Bath popup turned into
// Office's "Cover centred" popup after next or stop, because every tile of the
// player sent its own title, layout and color and the last one won). The real
// update_media_popup_from_widgets() and media_popup_opened_from() run against
// stand-ins: Bath (page, place 2) opens it, then Office (place 3) and a
// screensaver tile at place 2 report the same player.
import assert from 'node:assert/strict';

import {readRepoFile} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const renderer = readRepoFile('src/types/media/renderer.cpp');
const tileRenderer = readRepoFile('src/tiles/runtime/tile_renderer.cpp');
const fn = (source, name) => {
  const found = cppFunctionDefinitions(source).filter(f => f.name === name);
  assert.equal(found.length, 1, name);
  return found[0].source;
};

// The click remembers its tile before the popup opens.
assert.match(fn(renderer, 'show_media_popup_event_cb'),
  /g_popup_grid = data->grid_type;\s*g_popup_index = data->grid_index;\s*show_media_popup\(init\);/);
const globals = renderer.match(/^static GridType g_popup_grid = GridType::TAB0;\nstatic uint8_t g_popup_index = 0xFF;$/m);
assert.ok(globals, 'the opener is kept in renderer.cpp');
// Declared in renderer.h for tile_renderer.cpp: defined outside renderer.cpp's
// anonymous namespace (like media_tile_icon_name, b528).
assert.match(readRepoFile('src/types/media/renderer.h'), /bool media_popup_opened_from\(GridType grid_type, uint8_t grid_index\);/);
assert.ok(renderer.indexOf('\nbool media_popup_opened_from(') > renderer.indexOf('\n}  // namespace'),
  'media_popup_opened_from is defined after the anonymous namespace');
const gridType = readRepoFile('src/tiles/runtime/tile_renderer.h').match(/enum class GridType : uint8_t \{[\s\S]*?\n\};/);
assert.ok(gridType, 'GridType');

const harness = String.raw`
#include <cstdint>
#include <cstdio>
#include <string>
struct String {
  std::string s;
  String(const char* c = "") : s(c) {}
  unsigned length() const { return s.size(); }
  const char* c_str() const { return s.c_str(); }
};
struct lv_obj_t {};
struct lv_image_dsc_t {};
struct lv_color_t { uint32_t v; };
constexpr int LV_PART_MAIN = 0;
constexpr int LV_OBJ_FLAG_HIDDEN = 1;
bool lv_obj_has_flag(lv_obj_t*, int) { return false; }
lv_color_t lv_obj_get_style_text_color(lv_obj_t*, int) { return {0xFFFFFF}; }
uint32_t lv_color_to_u32(lv_color_t c) { return c.v; }
${gridType[0]}
constexpr int TILES_PER_GRID = 16;
constexpr int TILE_MEDIA = 7;
struct Tile { int type = TILE_MEDIA; String sensor_entity = "media_player.living_room"; String title; bool centered = false; };
Tile page[TILES_PER_GRID], saver[TILES_PER_GRID];
const Tile* tile_renderer_get_tile_config(GridType grid, uint8_t index) {
  return grid == GridType::SCREENSAVER ? &saver[index] : &page[index];
}
bool media_popup_showing(const String&) { return true; }
String media_popup_title_for_tile(const Tile& tile) { return tile.title; }
String media_tile_icon_name(const Tile&) { return "speaker"; }
String media_label_text(lv_obj_t*) { return ""; }
namespace tile_icon_source { uint32_t popup_background(lv_obj_t*, uint32_t fallback) { return fallback; } }
uint32_t tileBgColorOrDefault(const Tile&, uint32_t fallback) { return fallback; }
uint32_t tileDefaultBgColor() { return 0x2A2A2A; }
bool media_is_playing_state(const String&) { return true; }
struct MediaCoverRef { lv_image_dsc_t* dsc = nullptr; lv_image_dsc_t* popup_dsc = nullptr; uint32_t url_hash = 0; };
struct MediaTileWidgets {
  lv_obj_t *icon_label = nullptr, *media_title_label = nullptr, *media_subtitle_label = nullptr, *cover_clip = nullptr;
  MediaCoverRef* cover_ref = nullptr;
  bool has_media_position = false, has_media_volume = false, media_is_muted = false, available = true;
  float media_position = 0, media_duration = 0, media_volume_level = 0;
  uint32_t media_position_received_ms = 0;
};
bool media_widget_is_playing(const MediaTileWidgets&) { return true; }
bool mediaPopupCoverCentered(const Tile& tile) { return tile.centered; }
struct MediaPopupInit {
  String entity_id, title, icon_name, icon_char, media_title, media_subtitle;
  bool is_playing = false, has_media_position = false, has_volume = false, is_muted = false, available = true;
  float media_position = 0, media_duration = 0, volume_level = 0;
  uint32_t media_position_received_ms = 0, bg_color = 0, icon_color = 0, cover_hash = 0;
  const lv_image_dsc_t* cover_dsc = nullptr;
  bool cover_centered = false;
};
unsigned updates = 0;
void update_media_popup(const MediaPopupInit& init) {
  ++updates;
  std::printf("popup: %s %s\n", init.title.c_str(), init.cover_centered ? "centred" : "left");
}
${globals[0]}
${fn(renderer, 'media_popup_opened_from')}
${fn(tileRenderer, 'update_media_popup_from_widgets')}
int main() {
  page[2].title = "Bath";
  page[3].title = "Office"; page[3].centered = true;
  saver[2].title = "Saver";
  MediaTileWidgets widgets;
  // Nothing opened yet: no tile updates a popup.
  update_media_popup_from_widgets(GridType::TAB0, 2, widgets);
  // Bath opens it (show_media_popup_event_cb).
  g_popup_grid = GridType::TAB0; g_popup_index = 2;
  update_media_popup_from_widgets(GridType::TAB0, 3, widgets, "paused");
  update_media_popup_from_widgets(GridType::SCREENSAVER, 2, widgets, "paused");
  update_media_popup_from_widgets(GridType::TAB0, 2, widgets, "paused");
  // Office opens it later: then Office's updates count.
  g_popup_grid = GridType::TAB0; g_popup_index = 3;
  update_media_popup_from_widgets(GridType::TAB0, 2, widgets, "playing");
  update_media_popup_from_widgets(GridType::TAB0, 3, widgets, "playing");
  std::printf("updates=%u\n", updates);
}
`;
const output = compileAndRun({label: 'Media popup updates from its own tile', harness});
if (output !== null) {
  assert.equal(output.trim(), 'popup: Bath left\npopup: Office centred\nupdates=2',
    'only the opener updates the popup: ' + output);
}

// The update returns early for any other tile, after the entity check.
assert.match(fn(tileRenderer, 'update_media_popup_from_widgets'),
  /if \(!media_popup_showing\(tile\.sensor_entity\)\) return;\s*(?:\/\/[^\n]*\n\s*)*if \(!media_popup_opened_from\(grid_type, grid_index\)\) return;/);

console.log('Media popup: only the opening tile updates it: PASS');
