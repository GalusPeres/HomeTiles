# HomeTiles shared project context

Last reviewed: 2026-12-31

## Sources of truth

- Version: `version.txt`; code: `git status`; finished work: git, `docs-dev/project-history.md`
- Device support: `docs/index.md`; core patches: `tools/esp-*-4.0.0-*/README.md`
- Release: `RELEASING.md`. Bug status: newest GitHub comments; recheck before changing it.
- Bridge publishing: ask. Docs: `docs/`, `website/`, `overrides/` (gh-pages).

## Releases and builds

- FW + Bridge v0.9.13: 2026-12-26; with demo + Windows ZIP (`pc/`; build `board=pc` first).
- Pairing by IP, no mDNS (#114): `GET /api/link`. NTP blocked: Bridge (#211, `bridge_clock.h`).
- arduino-esp32 4.0.0 (IDF 6.1.1) on main: TFLM/GFX/HWCDC in `tools/`; Tab5 M5GFX 0.2.27/M5Unified 0.2.20 (0.3 rotates).
- Test builds: `v0.9.14b46`.
- Local builds: `-FastOnly`.
- Factory images carry the icon file (`release-helper/factory-icon-file.js`); test builds need icons on HomeTiles-staging (tag FW_VERSION).

## Active work

- Setup from HA/Claude (`docs-dev/dashboard-remote.md`): branch `feature/dashboard-remote`, both repos; S3 ok.
- v0.9.13, HW pending where not named: Camera tile video (V2/S3/4B ok), night mode #75 (`night_mode.h`; JC8012 V3 ok), import fits smaller displays (`import-fit.js`). Page with finger (`display_slide.h`): Display switch, on, all; engine always; P4 v3.x (#193): `p4_work_pages.h`, WS 5, JC8012 V3 ok. Lists (`list_glide.h`, V2/S3 b13 ok): the panel moves them, always; bounce S3 pending. Sliders `drag_frames`, untorn cursor: all. Direct touch: Guition S3, other 480x480 GT911 S3 after 3 matches. I/O: buttons/encoders, DHT, LED strips (`local_devices`). #204: S3 relays 40/2/1.
- Vacuum tile 29 (#50), Bridge level 6; V2 HW ok.
- #166 JC1060F570C (ESP32-S31): `build.flash_size=16MB`; chip 32; ROM names beat ours (`test-rom-names`); camera/slide ok. #201 JC1060 V3: 48 MHz, standby = light, pending; other clocks: `5c48ffcd`, out.
- Camera tile (v0.9.8, `camera_entries.h`): one source, entries in `flow_entities`, 7th field popup button (#178), large views as stills, own interval (#215); Bridge makes `camera.ht_*`. Head: circle + card-color pill.
- Power flow tile 28: nodes in `flow_entities` (lines 6/7 second sensor, 8-12 consumers, icon after a tab), options in key_code; HW ok.
- Media: layout `sensor_display_mode` 0 left/1 centre; controls by HA feature; menu row on/off, stop, lists (#179); volume `volume_curve.h`; tile extras in `key_code`.
- #119 (Guition V1): Helix (`src/audio/helix_mp3`), TLS in PSRAM. Bridge speaker audio (`docs-dev/audio-stream.md`): mono PCM over the camera tcp-ack listener (`HTAUD/1`), HW ok; lip-synced camera sound b507 ok, b508 pending.
- Audio page: 4 switches/speaker, limit #182, timer sound + boost 100-200 %. Wake sounds `timer_chime` 5-7 (mic shut 0.57 s). Card text needs Bridge >= b7; V2 card ok. HA 2025.10+ beeps for same-area devices.
- Voice: mic/wake word off on a new panel (b500), on = listens (b852). Mic button: mockup first.

## Do not retry (rejected with evidence)

- Guition S3 XIP/`-O2` (`5279456`): no gain, 5.4 MB PSRAM.
- LVGL 2 draw threads: glyph artifacts.
- Slow: LVGL drawing in PSRAM (b576), page pictures by CPU copy (b579), S3 wipe (b13), page turn in columns (b587).
- V2 band 100 KB: PPA hung. S3 bands by GDMA (b9, b11): the picture slips. P4 saver in bands. P4 DMA lists in PSRAM (b14), 16-bit reads (b19), popup/menu effects (b20-b23 slower, b29).
- S3 GT911 config writes (version 250).
- P4 OTA: throttling, PSRAM staging, TLS-to-flash streaming, Hosted restart, permanent SDIO buffers.
- #30: a8204 markers, 20 MHz, 1-bit alone, 2.9.3. Never flash `JC-C6-slave_v2.3.2.bin` alone (packet mode).
- Camera: `-skip_loop_filter` (drift), key-frame-only fallback (1 FPS), H.264 on the panel (no HW decoder), `-flags low_delay` (one thread).
- Picker lists from the Bridge (b232-235 loop); b126 cover fade, b128/b582/b14 frame swap (lag); Wi-Fi power saving (P4 Hosted TX asserts, S3 link drops).
- Tab5 second DPI framebuffer by re-creating M5GFX's panel after `M5.begin()` (b795/b796): picture shifted; needs `num_fbs = 2` at the first init.

## Hardware validation

- Maintainer hardware: Tab5, Waveshare 4B/8-inch, Guition S3 and V2 (SKU10153002-V2).
- LCD-4 Rev 4.0 contributor-tested; older revisions and SD unsupported.
- P4 v3 images (301-399): WS 10.1, 4B (#174), 4.3 (#135), JC8012 V3 = V2 code (#44), JC4880 owner ok; WS 7B (#41), 5, 7, 8 (#140), CrowPanel, AVATTO HA-XS01 (PR #212; audio, relays) HW pending; 4B probes ST7703/JD9365DA (#173).
- GS-T3E v2 owner ok (#93, S3, relays GPIO45/46/44); Waveshare 5-inch (#76, HX8394, own `dsi_driver`), CrowPanel V1.0 (#197, D0-D3 14-17, 1 bit) HW pending.
- S3 800x480, HW pending: Waveshare 7-inch (PR #191), Panda Touch; 14 MHz (never less), V 4/16/16, bounce 20 lines (30: no RAM), VSYNC on. 7B 1024x600, 21 MHz (PR #198, HW ok); 5B 1024x600, 16 MHz (PR #206, owner ok, `s3_large_panel.h`).
- Voice ok on V2, Tab5, 8-inch, 4B; per-board `kVolumeLimit` (Guition 0.6, Tab5 0.9); none on S3 and JC1060 V1.

## P4 network, issues #37/#38

- ESP-Hosted 2.13.1 has the old backports; ours: RX drain wait/empty windows (#181/#168), padding (b828), RPC NULL checks, PSRAM pool, RPC sync. V2/V3 ok (3.3.7), JC4880 open.
- #30 (v0.6.10): exact V1 keeps 1-bit/40 MHz, large RX split into 512-byte CMD53 reads.
- Start (b59, HW pending): a Wi-Fi join that leaves by itself (V2) retries after 1 s; the link asks for graphs at once; folder files in PSRAM (`grid_file_cache`).
- Flash writes: IDF 6.1 DSI cache-safe; CSI: `tools/esp-idf-4.0.0-p4-camera-cache-safe`.
- #38: reporter SKU10153001-V2 vs ours SKU10153002-V2. SD (#55): reporter card init fails; any failed mount final until restart (`device.cpp`). Interrupt-WDT unproven.
- #37: packets up to 65,535 bytes; reporter pending.
- lwIP send buffers in internal RAM (64 KB/socket): Web Admin answers leave by a task, 24 KB in flight (`web_background_send.h`), packed (`web_gzip.h`, off: `?nogzip=1`), touch first (`web_touch_first.h`); HW pending.

## Memory, flash, performance

- Speed (b8, HW ok): one object walk per frame, by bands (`frame_list`, P4 2x40 KB); layouts visit changed objects (`layout_paths`); round shapes from kept corners.
- Branch `feature/s3-v2-speed` (b46, HW pending): S3 core 0 copies bands (`rgb_band_copy`), changed pixels only; camera popup behind the read-out; pages keep their tables.
- b60, HW pending: `slider_strip.h`, `p4_dsi_writeback.h`, Settings stays built, `picture_decoder` (S3/S31), hidden graphs.
- Code in SRAM by cache misses: `tools/*-lvgl-iram`; unused draw formats dropped.
- LVGL PSRAM S3 2 / S31 4 / P4 12 MiB; SRAM band <= 72 KiB = DMA free - reserve (S3 145, P4 150 KB; big tables in LVGL heap); page caches S3 4 / P4 10; other tables in PSRAM.
- S3 flash writes: pixel clock stopped (`rgb_pause.*`; b66 ok); rest dark; stopped or shifted pictures restart (`rgb_stream_check.h`, `rgb_place.h`, HW pending).
- S3 mallocs > 32 B: PSRAM.
- Icon file: all 7447 MDI icons in LittleFS `/_mdi_icons_<px>.bin`, 448 built in, one PSRAM raw cache; glyphs unpacked once (`glyph_cache.c`); a missing file downloads once from its release.
- `-fno-exceptions` (-300 KiB), unused LVGL widgets off, LVGL 9.6.0.
- Nav preload (S3 max 3 grids), S3 PCLK 12 MHz; P4 DSI: `p4_dsi_ui_ppa` + band copy (Tab5, 4B own).

## Camera

- Stream: one Bridge FFmpeg per camera/fps/quality (lingers 30 s), thinned first; Bridge b2: starts at the request, other view (`also`) from the same one; tcp-ack-v1, 32 KB chunks: P4 x4, others x2, a failure one step slower, last 8 KB x1 (b61 ok). P4 decodes in hardware, S3 esp_new_jpeg (`picture_beside.h`, 14.5 FPS).
- Core 0 tasks (b64): one above idle, each calls `idle_gives_way::rest()`; without = watchdog (b62).
- Full screen (#65): frames in the framebuffer's size and turn, decoded straight into it; the view that ends stays till then (b68 ok); cards above stop it (`upper_layers.h`); S3 on core 1 25 FPS (`rgb_full_frames.h`); V2/Tab5 30 FPS HW ok; "(Vollbild)" View targets (`full_targets`).
- Local camera: `src/video/local_camera/`, drivers `sensors/*/`, boards `local_camera_board.*`, `local_cam_en`. Bridge quarter turn = upright strip, else whole image (b296); `lcam_rot` for all layouts, mirror never turns (b387). IDF 6.1: CSI input RGB565, created on loop core. V2/8-inch ok (#56).

## UI decisions (do not reopen)

- One color rule (b378): color always from the icon; per tile only "Ausfuellen" (`tileFills`); own color only Clock/Text/Pixelanim; Light/Climate/Cover popups take the tile card and surface (b736/b789); light theme: filled tile kJewel, frame line per `frame_line`.
- Radius fixed: `tile_radius::kDefault`, circle 25 %. Colors from `tone_color.h` (OKLCH); presses without theme recolor.
- Half-grid: Sensor/Binary/Energy/Switch height 0.5, width >= 1 by 0.5. Open: value fonts 32/40 clip in half tiles.
- Titles: beside the icon, two lines, 255 bytes (`page_texts.h`).
- Layouts (`grid_layout.h`): classic, head bar landscape, upright; NVS `layout`; places `/_tile_grids/layouts.json`; folder entries (`grid_slots.h`, max 64), full storage blocks Save (`layoutStorageFull`); backups hold all three, import takes those its grid holds.
- One look (b300): popup card margin 0, tiles one grid gap from the edge; popup header follows the head bar rule (`popup_layout.h`); card shadow width follows the radius (LVGL shadow cache, `shadow_width_for`, max 28 px).
- Upright: P4 panels upright under a landscape profile draw it directly (`drawUpright`); JC1060/7B upright, JC4880 landscape compile only.
- Light theme: `ui_theme` roles + `SurfaceScope`; popups take the opener's surface. Screensaver Dark/Light: own screen (`tile_screen.h`), fills/popups like pages; b655 HW pending. LVGL objects clear on delete.
- Settings: 4 pages, Display with a Sound group on speaker boards; setup in the popup card.
- Lights (#130): HA colors in both themes; Fill fills while on (white grey); Switch tiles off unfilled.
- Popup swipe (b7, touch_drag.h): right closes, edges close first, head cards on top; close time; swipes fixed, up = one level; one switch turns all off (Global, `swipes`).
- Units (b551): a step smaller after the number, digit tops level (`value_unit.h`, `.tile-unit`, `unitTextHtml`): tiles, state lines, popups; two units in one line keep one size.

## Tiles and Bridge contracts

- Editable tiles 21 Number, 22 Select, 23 Date/Time reuse Sensor persistence/popups (`PackedTileV7` unchanged); drafts wait 600 ms, sliders publish on release.
- Lock/Alarm/Fan (24-26, `src/types/device/`): sealed commands need pairing + Web Admin password; HW ok.
- Calendar 27 (PR #127, `docs-dev/calendar.md`): Bridge `events` (`entity_search` 5); V2 HW pending.
- Sensor graph (#131): pictures (`area_graph.h`), circle-color area fading low, 1 px 8 % lines; tile 24 h; numeric popup 30D/7D/24H/6H/1H.
- Energy: popup Year/Month/Week/Today; tile mode 2 = today's bars, every 5 min.
- Sensor looks: modes 3-14 (`sensor_look.h`, `look_view.cpp`, `admin-look.js`), A8 masks rebuilt on value change; Switch-like menu.
- Weather (#210): days or hours (`hourly.h`), rows (`forecast_rows.h`), below two the state in the head; days by `date_local` (#214); Media from 1.5.
- Rule icons (b574): stop/state colors may carry an MDI icon (`RRGGBB,<icon>`); `tile_rule_icon.h` swaps/restores the glyph (renderers: `set_glyph`), popup head too; Switch & co. own rules b575. HW pending.
- Switch layouts `sensor_decimals` 0-3, 4-6 upright bar (`bar_orientation.h`; Fan upright = 1; sim ok, HW pending); `command_pacer.h` pacing: reporter test pending (#11).
- Scene tile is "Button": picker searches scenes/scripts/buttons (`entity_search` 4), entity in `sensor_entity`.
- Direct link: TCP 8140, Bridge = broker, frames sealed with pairing keys (`docs-dev/bridge-link.md`). The panel declares its entities; without a password only released ones and Energy Dashboard categories reach it. Picker: Recent/Favorites/All (b369).
- Security: optional Web Admin password (PBKDF2 300k), sessions, CSRF; command channel pairing v2 (X25519, 6-digit code), `docs-dev/command-encryption.md`.
- Stable tile IDs in reserved PackedTileV7 bytes.
- Languages en/de/fr/pl/cs/es/it/sk/ru are data; `test-i18n-panel-glyphs` checks sizes. Russian (PR #124): Cyrillic fallbacks (`generate-cyrillic-fonts.mjs`), JCUKEN keys.
