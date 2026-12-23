# HomeTiles shared project context

Last reviewed: 2026-12-23

## Sources of truth

- Version: `version.txt`; code: `git status`, recent commits; finished work: git, `docs-dev/project-history.md`
- Device support and validation: `docs/index.md`; core patches: `tools/esp-*-4.0.0-*/README.md`
- Release: `RELEASING.md`. Bug status: newest GitHub comments; recheck before changing it.
- Bridge publishing needs separate authorization. Docs: `docs/`, `mkdocs.yml`, `overrides/` (gh-pages).

## Releases and builds

- FW + Bridge v0.9.11 released 2026-12-18.
- Pairing by IP, no mDNS (#114, Bridge #16): `GET /api/link`.
- arduino-esp32 4.0.0 (IDF 6.1.1) on main: TFLM/GFX/HWCDC in `tools/`; Tab5 M5GFX 0.2.27/M5Unified 0.2.20 (0.3 rotates).
- Test builds: `v0.9.12b10` (b4 SD/exFAT HW pending; `firmware_version.h`, GitHub too).
- Local builds: `-FastOnly`; FULL is often only a newer file date.
- Docs CI: Chrome for Testing 154.
- Factory images carry the icon file (`release-helper/factory-icon-file.js`); test builds need icons on HomeTiles-staging (tag FW_VERSION).

## Active work

- All v0.9.12 work is on `perf/frame-list`. Guition S3 = b10; HW pending: `rgb_scanout_watch.h`, `turned_copy.h` (rotation 2; ours runs 0). `experiment/p4-page-slide`: page follows the finger (V2 b12 ok), head fixed + Home from below in work. Next: b14. I/O: buttons/encoders, DHT, LED strips (`local_devices`), HW pending.
- Vacuum tile 29 (#50, `src/types/vacuum/`), Bridge level 6; V2 HW ok, others pending.
- #166 JC1060F570C (ESP32-S31, leuwenn): `build.flash_size=16MB`; installer chip 32.
- Camera tile (v0.9.8, `camera_entries.h`): one source, entries in `/_tile_flow_entities`, 7th field popup button (#178); Bridge makes `camera.ht_*`. Head: circle + card-color pill.
- Power flow tile 28 (`src/types/power_flow/`): nodes in `/_tile_flow_entities` (lines 6/7: second sensor, HW pending), options in key_code; V2 HW ok.
- Media: layout `sensor_display_mode` 0 left/1 centre; controls by HA feature; menu row on/off, stop, lists (#179); volume `volume_curve.h`; tile extras in `key_code` (`tile_extras.*`, #159).
- #119 (Guition V1): Helix (`src/audio/helix_mp3`), TLS in PSRAM. Bridge speaker audio (`docs-dev/audio-stream.md`): FFmpeg mono PCM over the camera tcp-ack listener (`HTAUD/1`), HW ok; lip-synced camera sound b507 ok, b508 pending.
- Status card, "Benachrichtigungen" (`src/ui/status/`), new message = middle card; Timer tile, V2 ok.
- Audio page: 4 switches/speaker, limit #182, timer sound + boost 100-200 %. Wake sounds `timer_chime` 5-7 (mic shut 0.57 s). Card text needs Bridge >= b7; V2 card ok; HA STT often empty. HA 2025.10+ beeps for same-area devices.
- Voice: mic/wake word off on a new panel (b500), on = listens (b852). Mic button: mockup first; #91 declined.

## Do not retry (rejected with evidence)

- Guition S3 XIP/`-O2` (`5279456`): risk, no gain; XIP needs 5.4 of the 8 MB PSRAM.
- LVGL 2 draw threads: shared font RLE state, glyph artifacts.
- LVGL drawing into PSRAM (b576): frame 385 vs 170 ms.
- Page pictures by CPU copy (b579); S3 page wipe in strips (b13): looks slow.
- V2 band 100 KB (b588/b589): PPA hung on a 614x71 piece.
- S3 bands by GDMA (b9, b11): the picture slips. P4 saver in bands: 400 vs 319 ms.
- Page turn in tile columns (b587).
- S3 GT911 (fw 0x1060) steps slow drags and ignores config writes.
- P4 OTA: throttling, PSRAM staging, TLS-to-flash streaming, Hosted restart, permanent SDIO buffers.
- Issue #30: a8204 markers, 20 MHz, 1-bit alone, 2.9.3 rollback. `JC-C6-slave_v2.3.2.bin` is packet mode: never flash it alone.
- Camera: `-skip_loop_filter` (drift, PSNR 18.6 dB), key-frame-only fallback (1 FPS), H.264 on the panel (no HW decoder), `-flags low_delay` (one thread).
- Picker lists from the Bridge (b232-235 loop); b126 cover fade, b128/b582/b14 frame swap (lag); Wi-Fi power saving (P4 Hosted TX asserts, S3 link drops).
- Tab5 second DPI framebuffer by re-creating M5GFX's panel after `M5.begin()` (b795/b796): picture shifted; needs `num_fbs = 2` at the first init.

## Hardware validation

- Maintainer hardware: Tab5, Waveshare 4B/8-inch, Guition S3 and V2 (JC8012P4A1C_I_W_Y1, SKU10153002-V2; PPA/SD confirmed). 
- P4 code is shared; panel/touch init, timings, revision and images stay profile-specific.
- LCD-4 Rev 4.0 contributor-tested; older revisions and SD unsupported.
- JC4880P443 (PR #46): portrait 480x800, contributor-tested.
- JC1060 V2 rotation pair 0/2 (b478, #108).
- P4 v3 images (301-399): WS 10.1, 4B (#174), 4.3 (#135), JC8012 V3 = V2 code (#44), JC4880 owner ok; WS 7B (#41), 5, 7, 8 (#140), CrowPanel HW pending; 4B probes ST7703/JD9365DA (#173).
- GS-T3E v2 owner ok (#93, S3, relays GPIO45/46/44); Waveshare 5-inch (#76, HX8394, own `dsi_driver`), CrowPanel V1.0 (#197, D0-D3 14-17, 1 bit) HW pending.
- S3 800x480, HW pending: Waveshare 7-inch (PR #191), Panda Touch; 14 MHz (never less), V 4/16/16, bounce 20 lines (30: no RAM), VSYNC on.
- Voice HW ok on V2, Tab5, 8-inch, 4B; per-board `kVolumeLimit` (Guition 0.6, Tab5 0.9); none on S3 and JC1060 V1.

## P4 network, issues #37/#38

- ESP-Hosted 2.13.1 has the old backports; ours: RX drain wait/empty windows (#181/#168), padding (b828), RPC NULL checks, PSRAM pool, RPC sync. V2/V3 ok (3.3.7), JC4880 open.
- #30 (v0.6.10): exact V1 keeps 1-bit/40 MHz, large RX split into 512-byte CMD53 reads.
- Flash-write blue flash: IDF 6.1 DSI/DMA cache-safe; CSI: `tools/esp-idf-4.0.0-p4-camera-cache-safe`.
- #38: reporter SKU10153001-V2 vs ours SKU10153002-V2; exact-V2 fixes `e1a9297`. SD (#55): reporter card init fails; any failed mount final until restart (`device.cpp`). Interrupt-WDT unproven.
- #37: packets up to 65,535 bytes with bounded queues/ACKs; reporter confirmation pending.
- lwIP TCP buffers in internal RAM (64 KB/socket): Web Admin pauses above 24 KB (`WebSendPacer`), 4 KB per write (b689 V2 ok; 512 B held the loop 1-6 s).

## Memory, flash, performance

- Speed (b8, V2/S3 HW ok): one object walk per frame, drawn by bands (`frame_list`, P4 2x40 KB); layouts visit changed objects (`layout_paths`); round shapes from kept corners; LVGL wrapped by the linker.
- Code in SRAM by cache misses: `tools/*-lvgl-iram` (S3 20, P4 10 KB); unused draw formats dropped.
- LVGL PSRAM S3 2 / P4 12 MiB; SRAM band <= 72 KiB = DMA free - reserve (S3 145, P4 150 KB; big tables in LVGL heap); page caches S3 4 / P4 10; bindings, popup history, Select options, slots, queues, grids in PSRAM.
- S3 mallocs > 32 B prefer PSRAM (b324): internal free 42 -> ~89 KB, text-heavy steps slower.
- Icon file: all 7447 MDI icons in LittleFS `/_mdi_icons_<px>.bin`, 448 built in, one PSRAM raw cache; icon + text fonts unpack each glyph once (`glyph_cache.c`, P4 512 KB, S3 256, b599); a missing file downloads once from its release.
- `-fno-exceptions` (-300 KiB), unused LVGL widgets off, LVGL 9.6.0 (caches `hometiles-idf6-*`).
- Nav preload (S3 max 3 grids), S3 PCLK 12 MHz; P4 DSI: `p4_dsi_ui_ppa` + band copy (Tab5, 4B own).
- Pending: artwork, sleep/wake, camera soak, memory minima, saver picture slots (b648).

## Camera

- Stream: one Bridge FFmpeg per camera/size/fps/quality for all panels (lingers 30 s), thinned to the panel's rate before scaling; tcp-ack-v1 with 32 KB chunks x2, 8 KB x1 after a transport error. P4 decodes JPEG in hardware, S3 with esp_new_jpeg (b850, 7-8 FPS).
- Full screen (#65): frames in the panel's framebuffer size and turn, HW JPEG straight into the framebuffer, black until the first frame; V2/Tab5 30 FPS HW ok; "(Vollbild)" View targets (`full_targets`).
- Camera tile with picture (#50, b377) HW pending.
- Local camera: `src/video/local_camera/`, drivers `sensors/*/`, boards `local_camera_board.*`, opt-in `local_cam_en`. Bridge quarter turn = upright strip, else whole image (b296); `lcam_rot` for all layouts, mirror never turns (b387). IDF 6.1: CSI input RGB565, created on loop core. V2/8-inch ok (#56). Open: TEST `kChunkWindow = 4`.

## UI decisions (do not reopen)

- One color rule (b378): color always from the icon; per tile only "Ausfuellen" (`tileFills`); own color only Clock/Text/Pixelanim; Light/Climate/Cover popups take the tile card and surface (b736/b789); light theme: filled tile kJewel, frame line per `frame_line`.
- Radius fixed (b378): `tile_radius::kDefault`, circle 25 %, card per theme (dark `#1A1A1A`). Colors from `tone_color.h` (OKLCH); presses without theme recolor.
- Half-grid: Sensor/Binary/Energy/Switch height 0.5, width >= 1 by 0.5; V7 size unchanged. Open: cross-grid import clamps whole tiles (HTTP 400), value fonts 32/40 clip in half tiles.
- Titles: left beside the icon (#156/#169, b798), two lines, 255 bytes in `/_tile_titles`.
- HW pending: radius reboot, screensaver child-click, Energy compact slots, Clock/Text border.
- Layouts (`grid_layout.h`): classic, head bar landscape, upright; NVS `layout`; places `/_tile_grids/layouts.json`; folder entries (`grid_slots.h`, max 64), full storage blocks Save (`layoutStorageFull`); backups hold all three, import takes those its grid holds, a start keeps the choice (b509).
- One look (b300): popup card margin 0, tiles one grid gap from the edge; popup header follows the head bar rule (`popup_layout.h`); card shadow width follows the radius (LVGL shadow cache, `shadow_width_for`, max 28 px).
- Upright (b294): P4 panels upright under a landscape profile draw it directly (`drawUpright`); JC1060/7B upright, JC4880 landscape (b368) compile only.
- Light theme: `ui_theme` roles + `SurfaceScope`; popups take the opener's surface. Screensaver Dark/Light: own screen (`tile_screen.h`), fills/popups like pages; b655 HW pending. Remembered LVGL objects clear on delete (9.6 `lv_obj_is_valid` reads freed ones).
- Settings: 4 pages, Display with a Sound group on speaker boards (#123); setup in the popup card.
- Lights (#130, b554): HA colors in both themes; Fill fills while on (white grey); Switch tiles off unfilled. HW pending.
- Popup swipe (b7, touch_drag.h): right closes, edges close first, head cards on top; popup close time (b8, Bridge b16); HW pending.
- Units (b551): a step smaller after the number, digit tops level (`value_unit.h`, `.tile-unit`, `unitTextHtml`): tiles, state lines, popups; two units in one line keep one size.

## Tiles and Bridge contracts

- Editable tiles 21 Number, 22 Select, 23 Date/Time reuse Sensor persistence/popups (`PackedTileV7` unchanged); drafts coalesce 600 ms, sliders publish on release. Open: S3 froze adding Number to an active screensaver.
- Lock/Alarm/Fan (24-26, `src/types/device/`): sealed commands need pairing + Web Admin password; HW ok.
- Calendar 27 (PR #127, `docs-dev/calendar.md`): Bridge `events` (`entity_search` 5); V2 HW pending.
- Sensor graph (#131): pictures (`area_graph.h`), circle-color area fading low, 1 px 8 % lines; tile 24 h; numeric popup 30D/7D/24H/6H/1H. HW ok b613.
- Energy: popup Year/Month/Week/Today; tile mode 2 = today's bars, every 5 min; week start: Localization.
- Sensor looks: modes 3-14 (`sensor_look.h`, `look_view.cpp`, `admin-look.js`), A8 masks rebuilt on value change; Switch-like menu; b570 HW pending.
- Rule icons (b574): stop/state colors may carry an MDI icon (`RRGGBB,<icon>`); `tile_rule_icon.h` swaps/restores the glyph (renderers: `set_glyph`), popup head too; Switch & co. own rules b575. HW pending.
- Switch layouts `sensor_decimals` 0-3, 4-6 upright bar (`bar_orientation.h`; Fan upright = 1; sim ok, HW pending); `command_pacer.h` pacing: reporter test pending (#11).
- Scene tile is "Button": picker searches scenes/scripts/buttons (`entity_search` 4), entity in `sensor_entity`.
- Direct link: TCP 8140, Bridge = broker, frames sealed with pairing keys (`docs-dev/bridge-link.md`). The panel declares its entities; without a password only released ones and Energy Dashboard categories reach it. Picker: Recent/Favorites/All (b369).
- Security: optional Web Admin password (PBKDF2 300k), sessions, CSRF; command channel pairing v2 (X25519, 6-digit code), `docs-dev/command-encryption.md`.
- Commands validate targets/availability/features and ignore retained commands; stable tile IDs in reserved PackedTileV7 bytes.
- Languages en/de/fr/pl/cs/es/it/sk/ru are data only; `test-i18n-panel-glyphs` checks all text sizes. Russian (PR #124): Cyrillic fallbacks (`generate-cyrillic-fonts.mjs`), JCUKEN keys. Fit cs/es/sk/ru pending.
