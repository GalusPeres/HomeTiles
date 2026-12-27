# Pages and tiles from Home Assistant

Developer reference: how Home Assistant reads and changes a panel's dashboard
(user 2026-12-27: Claude builds a page). The panel runs its own Web Admin's
handlers for it, so sizes, places, types and saving follow one set of rules.

| Part | Where |
| --- | --- |
| Requests, allow-list, answers | firmware `src/web/server/handlers/web_admin_remote.*` |
| A handler without a browser | firmware `src/web/server/admin_http_server.h` |
| Questions over the link | Bridge `dashboard_link.py` |
| Tile types and options in words | Bridge `dashboard_tiles.py` |
| Read, set, move, delete, undo, free places | Bridge `dashboard.py` |
| Several tiles of a page in one go | Bridge `dashboard_fill.py`, firmware `handleSaveTilesTogether()` |
| Export and import | Bridge `dashboard_backup.py` |
| Home Assistant: entities, undo store, screenshot | Bridge `dashboard_panel.py`, `dashboard_entities.py` |
| Actions, the assistant's tools and its guide | Bridge `dashboard_actions.py`, `dashboard_llm.py`, `dashboard_guide.py` |

## Wire format

Only over the direct link (`bridge-link.md`), whose session keys prove both
sides; a panel on an MQTT broker ignores the topic. The panel announces the
capability `dashboard`.

- `{base}/cmnd/dashboard`, not retained:
  `{"v":1,"id":"<16 hex>","m":"GET"|"POST","p":"/api/tiles","q":"folder=0&index=3"}`;
  `q` is the URL encoded form, a JSON body goes as `plain`. `"t"`, for several
  tiles, has a form for each of them, a line each. At most 62,000 bytes.
- `{base}/stat/dashboard/<id>`: `<status> <content type>\n` and the answer's
  bytes (JSON, or the screenshot's JPEG), above 4 KB as a stream.

The panel answers one request after the other from `WebAdminServer::handle()`,
awake and asleep; up to four wait, a fifth gets 503.

A message can get lost inside the panel (full queues after a start or a save).
Without an answer the Bridge sends the same text again every 3 s, 20 s in all.
The panel knows the `id`: one that waits stays one, the last answer goes out
again for 30 s, and no change is done twice (`resend` in `/api/dashboard`; to an
older panel only reading goes again).

## What is allowed

The table `kRoutes` is the allow-list; everything else is 404. Reading and the
screenshot are always possible. Changes need the Web Admin's switch
(`DeviceConfig::ha_setup`, off from the start), else 403. A folder's PIN never
leaves the panel this way (`AdminHttpServer::remote()`). In Home Assistant only
administrators change something. A new route needs a thought and a line in
`tools/tests/web/test-web-admin-remote.mjs`: never passwords, the network, files,
updates or the pairing.

- `GET /api/dashboard`: model, firmware, the shown layout, its grid
  (`cols`, `rows`), the slots per page, whether changes are on, every layout's grid.
- `GET /api/tiles?folder=<id>&filled=1`: only the slots with a tile, each with its `index`.
- `POST /api/tiles/move` (`folder`, `index`, `to`, `col`, `row`): the tile keeps
  its stable ID, colors and the page behind a folder tile.
- `POST /api/tiles/together` (`folder`, and the forms in `t`): each form as
  `POST /api/tiles` takes it, through the same handler, into the page in memory;
  overlaps are looked at in the end, then one save. One refused: nothing is
  saved, `tile` is its number in the list. A slot can be emptied (`type=0`) and
  filled again in the same list. Folder tiles go by themselves: they make and
  rename pages at once. Answers with the page's tiles like `filled=1`.
- `POST /api/dashboard/show` (`folder`): brings the page up and answers once it
  has shown for 1.5 s, at most after 10 s; a page behind a PIN is refused. The
  View select cannot do this: the panel drops its command while the list of
  views is new, as after every changed tile.

## A new tile type or option

Add it to `KINDS` in the Bridge's `dashboard_tiles.py`: its form fields in
`form_of()` as the importer posts them (`import-export.js` postTile), and its
options with their words. `form_of()` has to give back every field of the type:
what a form leaves out, the panel clears.

## Room for a tile, and several places at once (Bridge v0.9.14b2)

`dashboard_room.py` in the Bridge is the Web Admin's drag rule (`src/web/admin/tiles/placement.js`, `simulateGridReorderLayouts`): a tile in the way takes the nearest free place to its own, the first of them the nearest to where the moved tile was. The firmware has the same rule in `applySmartReorder()`. Whoever changes one of them changes all three; `tests/dashboard_room_cases.json` in the Bridge holds answers of the JavaScript.

The places go to the panel in one `POST /api/layouts` for the layout it shows: one save, one new picture, one step back. That request always names every tile of the page, a tile that is missing would leave the layout.

## Several tiles in one go (firmware and Bridge v0.9.14)

One tile by itself costs six to ten requests and a save of the whole page (0.1 to 0.8 s). `dashboard_fill.py` works out the whole page first (what goes, what is new, who steps aside), so the usual page is three questions and one `POST /api/tiles/together`. Only when a folder tile has to move, the places go first, all at once. All of it is one step back; what goes wrong half way takes the first half back.

The save itself is one file: tiles and their texts (long titles and entity ids, colors, weather sensors, power flow nodes, picture addresses) lie together in `/_tile_grids/fNNNNN_v7.bin` (`src/tiles/config/page_texts.h`). Until v0.9.13 every text was a file of its own, half a second each on the Guition S3, 19 s for a page of 18 tiles. Those files are still read until the page's next save, and stay for the way back to an older firmware.

The test bench on the PC is built without `assert` (Release): an assert of the core stays silent there. v0.9.14b2 and b3 restarted the panels that way (`WebServer::_collectHeader`).
