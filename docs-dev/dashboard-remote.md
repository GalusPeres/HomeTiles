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
| Export and import | Bridge `dashboard_backup.py` |
| Home Assistant: entities, undo store, screenshot | Bridge `dashboard_panel.py`, `dashboard_entities.py` |
| Actions, the assistant's tools and its guide | Bridge `dashboard_actions.py`, `dashboard_llm.py`, `dashboard_guide.py` |

## Wire format

Only over the direct link (`bridge-link.md`), whose session keys prove both
sides; a panel on an MQTT broker ignores the topic. The panel announces the
capability `dashboard`.

- `{base}/cmnd/dashboard`, not retained:
  `{"v":1,"id":"<16 hex>","m":"GET"|"POST","p":"/api/tiles","q":"folder=0&index=3"}`;
  `q` is the URL encoded form, a JSON body goes as `plain`. At most 62,000 bytes.
- `{base}/stat/dashboard/<id>`: `<status> <content type>\n` and the answer's
  bytes (JSON, or the screenshot's JPEG), above 4 KB as a stream.

The panel answers one request after the other from `WebAdminServer::handle()`,
awake and asleep; up to four wait, a fifth gets 503.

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

## A new tile type or option

Add it to `KINDS` in the Bridge's `dashboard_tiles.py`: its form fields in
`form_of()` as the importer posts them (`import-export.js` postTile), and its
options with their words. `form_of()` has to give back every field of the type:
what a form leaves out, the panel clears.
