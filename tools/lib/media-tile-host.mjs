// Stand-ins for two parts of the Media tile that the LVGL host harnesses of
// its renderer leave out:
// - bridgeCoverEdgeHost: the Bridge picture's side (bridge_images.cpp
//   coverEdge, which needs the popup and grid layouts). The values are the
//   firmware's on S3 480x480 (251), 1024x600 (336) and V2 (400, also used
//   for the other P4 panels here). Put it before content_layout.cpp.
// - mediaTileExtrasHost: the tile's extra controls (tile_extras.h with empty
//   build/apply; test-media-tile-extras.mjs covers tile_extras.cpp). Put it
//   after the harness's Tile and widgets.h.
import fs from 'node:fs';
import path from 'node:path';

export function bridgeCoverEdgeHost() {
  return `namespace bridge_images {
inline uint16_t coverEdge() {
#if defined(DEVICE_LAYOUT_480X480)
  return 251;
#elif defined(DEVICE_LAYOUT_1024X600)
  return 336;
#else
  return 400;
#endif
}
}  // namespace bridge_images
`;
}

export function mediaTileExtrasHost(root) {
  const header = fs.readFileSync(path.join(root, 'src/types/media/tile_extras.h'), 'utf8')
    .replace(/\r\n/g, '\n').replace(/^#include.*$/gm, '').replaceAll('#pragma once', '');
  return `${header}
void media_tile_extras::build(lv_obj_t*, const Tile&, MediaTileWidgets&) {}
void media_tile_extras::apply(const MediaTileWidgets&, const media_tile_extras::Report&) {}
`;
}
