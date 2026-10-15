#include <vector>
#include "src/ui/screensaver/image_screensaver.h"
#include "src/ui/screensaver/screensaver_tile_shadow.h"
#include "src/ui/screensaver/screensaver_clock_fill.h"
#include "src/ui/popups/pin/pin_popup.h"
#include "src/ui/popups/popup_shell.h"
#include "src/ui/ui_manager.h"

#include <Arduino.h>
#include <FS.h>
#include <esp_heap_caps.h>
#include <lvgl.h>
#include <lvgl_private.h>
#include <libs/tjpgd/tjpgd.h>
#if defined(CONFIG_IDF_TARGET_ESP32P4)
#include <driver/jpeg_decode.h>
#include <soc/soc_caps.h>
#endif
#include <string.h>
#include <memory>

// lvgl.h no longer exports lv_image_cache_drop() in 9.5; its declaration
// is available only in the instance header (see tile_renderer.cpp).
#include <misc/cache/instance/lv_image_cache.h>

#include "src/core/display/dma2d_arbiter.h"
#include "src/core/display/frame_list.h"
#include "src/core/display/jpeg_padded_output.h"
#include "src/ui/screensaver/wallpaper_cover.h"
#include "src/ui/screensaver/composite_over_image.h"
#include "src/core/memory/psram_budget.h"
#include "src/core/config/config_manager.h"
#include "src/core/display/display_manager.h"
#include "src/core/power/power_manager.h"
#include "src/devices/device.h"
#include "src/devices/hidden_ui_frame.h"
#include "src/devices/s3_large_panel.h"
#include "src/devices/guition_esp32_4848s040/s3_diagnostics.h"
#include "src/network/bridge/bridge_images.h"
#include "src/network/bridge/ha_bridge_config.h"
#include "src/network/mqtt/mqtt_handlers.h"
#include "src/tiles/runtime/tile_renderer.h"
#include "src/tiles/runtime/tile_renderer_fonts.h"
#include "src/tiles/runtime/tile_renderer_shared.h"
#include "src/types/clock/clock_format.h"
#include "src/types/clock/renderer.h"
#include "src/types/energy/energy_data.h"
#include "src/types/tile_type_policy.h"
#include "src/tiles/icons/mdi_icons.h"
#include "src/ui/screensaver/screensaver_config.h"
#include "src/ui/screensaver/screensaver_places.h"
#include "src/ui/screensaver/screensaver_pixel_shift.h"
#include "src/ui/screensaver/screensaver_tile_look.h"
#include "src/ui/tabs/tiles/tab_tiles_unified.h"
#include "src/tiles/runtime/tile_icon_disc.h"
#include "src/tiles/runtime/tile_icon_source.h"
#include "src/tiles/runtime/tile_screen.h"
#include "src/ui/shared/ui_surface_style.h"
#include "src/core/config/tile_radius.h"
#include "src/ui/screensaver/frosted_backdrop.h"

namespace {

constexpr char kImageDir[] = "/images";
constexpr char kLegacyWallpaperDir[] = "/wallpapers";
constexpr size_t kMaxFileBytes = 8U * 1024U * 1024U;

// Limit the source pixel count accepted by software decoding. The S3
// writes MCU blocks directly into the 480x480 cover, so it does not need
// a source-sized RGB565 intermediate buffer.
constexpr uint32_t kMaxDecodePixels = 2048U * 2048U;

// Leave enough PSRAM after allocating decode buffers for the rest of the
// UI: the cover worker, popups and LVGL intermediate buffers. The P4 boards
// have 32 MB; on the S3 (8 MB) and S31 (16 MB) it is 2 MB. A quarter of the
// S31's 16 MB refused every picture, a tile's 55 KB too (discussion #193).
#if defined(CONFIG_IDF_TARGET_ESP32P4)
constexpr size_t kMaxPsramReserveBytes = 4U * 1024U * 1024U;
#else
constexpr size_t kMaxPsramReserveBytes = 2U * 1024U * 1024U;
#endif
constexpr size_t kPpaBufferAlignment = 64;
// The whole screen, its corners concentric with the tiles one grid gap
// inside (grid_layout::kEdgePad).
uint16_t image_radius() {
  return ui_surface_style::radius(tile_radius::kMinimum) + grid_layout::kEdgePad;
}
// After interaction, let visible tile/MQTT state settle first. Otherwise
// a decode/composite pass due at the same time can block the loop before
// LVGL has flushed the switch change to the panel.
constexpr uint32_t kInteractionSettleBeforeSlideMs = 1500;
// A touch pauses whatever composes a whole frame (the next slide, a new Home
// Assistant picture, the pixel shift) until the screen was left alone for
// one slide duration: a slide change 1.5 s after a touch blocked the next
// touches for about a second (user 2026-11-02, V2 b648).
uint32_t quiet_before_frame_ms() {
  const uint32_t duration =
      static_cast<uint32_t>(screensaverConfig.get().duration_seconds) * 1000U;
  return duration > kInteractionSettleBeforeSlideMs ? duration : kInteractionSettleBeforeSlideMs;
}
#if defined(DEVICE_ESP32_S3_RGB_480)
constexpr uint32_t kFailedWallpaperRetryMs = 60000;
// Per image of the list, grown on the first failure (up to
// kMaxScreensaverWallpapers images; PSRAM-first allocation on the S3).
std::vector<uint32_t> g_wallpaper_retry_after_ms;
#endif

struct ScreensaverState {
  lv_obj_t* overlay = nullptr;
  lv_obj_t* image = nullptr;
  lv_obj_t* clock_box = nullptr;
  lv_obj_t* slot_grid = nullptr;
  lv_timer_t* timer = nullptr;
  int active_wallpaper = -1;
  String active_wallpaper_name;
  uint32_t next_wallpaper_ms = 0;
  uint32_t next_slot_refresh_ms = 0;
  String slot_payloads[TILES_PER_GRID];
  // Track the unit separately: a retained state may deliver the value before
  // the first Bridge sync supplies HA metadata such as kWh. Comparing only
  // the payload would permanently miss the unit when it arrives later.
  String slot_units[TILES_PER_GRID];
  // Rendered slot cards, for icon-and-title tiles that follow their icon
  // colors' source entity. Cleared with every rebuild.
  lv_obj_t* slot_objs[TILES_PER_GRID] = {};
  // Last rule entity payload per slot (the rules reapply on changes only).
  String slot_rule_payloads[TILES_PER_GRID];
  // The grid the slot cards were built from, so an edit rebuilds only the
  // slots that differ (update_slot_grid).
  TileGridConfig* shown_grid = nullptr;
  // The global tile opacity the cards were built with.
  uint8_t built_opacity = 0;
  // When the clock and tiles last moved (screensaver_pixel_shift.h).
  uint32_t last_shift_ms = 0;
  ~ScreensaverState() { delete shown_grid; }
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  // Prepare a complete LVGL frame for smooth slide transitions: wallpaper,
  // clock, tiles and any open popup are rendered off-screen in PSRAM, then
  // presented together through the device's full-frame path (PPA rotation on
  // Tab5/8-inch, direct copy on B4). Its pixels lie in the spare picture slot
  // (ensure_composite_draw_buf).
  lv_draw_buf_t composite_draw_buf{};
#endif
};

ScreensaverState* g_state = nullptr;

// Pixel shift (screensaver_pixel_shift.h): the orbit position survives
// closing, so every opening continues where the last one stopped instead of
// starting from the same place.
uint32_t g_shift_step = 0;
screensaver_pixel_shift::Offset g_shift;
#if defined(HOMETILES_FROSTED_TILES)
// What the see-through tile cards draw under their fill; the cards hold its
// address, so it lives as long as the firmware.
frosted_backdrop::Backdrop g_backdrop;
// The cache's picture number g_frosted_generation blurred at a quarter of its
// size (frosted_backdrop.h). It outlives the overlay: the cache keeps its
// picture for the next opening, and blurring that one again took 180 ms of
// every opening (V2 b684, 320x200 of "Visible after 661 ms").
frosted_backdrop::Copy g_frosted;
uint32_t g_frosted_generation = 0;
#endif
// show_image_screensaver() is building the overlay (image_screensaver_covers_ui).
bool g_opening = false;
// Web Admin saves run in loopTask, but LVGL changes wait until the next
// LVGL timer tick. The HTTP handler therefore never changes object
// lifetimes directly, and the visible overlay state is never recreated.
bool g_live_config_refresh_requested = false;
bool g_live_grid_refresh_requested = false;
// image_screensaver_icons_changed(): tiles with the automatic icon rebuild.
bool g_live_icon_refresh_requested = false;
String g_live_preview_wallpaper;
// A new Home Assistant picture arrived for the open screensaver; its timer
// shows it in the LVGL context.
bool g_ha_picture_arrived = false;
// A tile's entity changed state (image_screensaver_entity_changed); its timer
// refreshes the tiles' values in the LVGL context.
bool g_slot_values_changed = false;
#if defined(HOMETILES_FROSTED_TILES)
// When the frosted cards' time was last logged (once a second at most).
uint32_t g_frosted_logged_ms = 0;
#endif
// The camera whose still is subscribed while the screensaver shows it, with
// its placement and interval (sync_live_picture).
String g_live_picture_entity;
uint8_t g_live_picture_fit = 0;
uint8_t g_live_picture_every = 0;
// A Home Assistant picture that could not be decoded (its PSRAM taken at
// that moment, e.g. by the panel's own camera) is tried again every few
// seconds for a minute (apply_ha_picture).
constexpr uint32_t kHaPictureRetryMs = 3000;
constexpr uint8_t kHaPictureRetries = 20;
String g_ha_retry_name;
uint8_t g_ha_retries_left = 0;
uint32_t g_ha_retry_at_ms = 0;

void apply_configured_screensaver_brightness() {
  powerManager.setDisplayBrightness(Device::backlightRawFromPercent(
      configManager.getConfig().screensaver_brightness_pct));
}

void restore_configured_display_brightness() {
  powerManager.setDisplayBrightness(
      configManager.getConfig().display_brightness);
}

// Single-slot cache: keep the decoded wallpaper in PSRAM (~2 MB) so later
// opens are immediate. Replace the slot only when another image or target
// size is needed. New content under the same filename is not detected
// until restart; the cache does not track file content changes.
String g_cache_name;
uint16_t g_cache_w = 0;
uint16_t g_cache_h = 0;
uint16_t g_cache_focus_x = 500;
uint16_t g_cache_focus_y = 500;
uint16_t g_cache_zoom = 1000;
uint16_t g_cache_radius = 0;
lv_image_dsc_t* g_cache_dsc = nullptr;
// Counts the pictures decoded into the cache: the frosted copy is made once
// per picture (update_frosted_backdrop).
uint32_t g_cache_generation = 0;

// The picture's two buffers in the screen's size (user 2026-11-02, V2 b647):
// the shown picture and the next one take turns in the same two blocks. A
// fresh 2 MB block per slide with the old one freed left 2 MB gaps in the
// PSRAM that smaller blocks (new media covers) settled in, until no 2 MB
// block was left: the slides stopped and screenshots failed (largest free
// block 1983 KB). Between two pictures the spare slot also takes the
// composite frame (P4); closed, only the shown picture's slot stays.
struct PictureSlot {
  uint8_t* data = nullptr;
  size_t capacity = 0;
};
PictureSlot g_slots[2];

// Preload the image a few seconds after tile construction so the first
// tap can open it without waiting for SD access or decoding.
ScreensaverWallpaperConfig g_preload_wallpaper;
bool g_preload_ha_picture = false;
lv_timer_t* g_preload_timer = nullptr;
scene_publish_cb_t g_scene_callback = nullptr;

void* alloc_prefer_psram(size_t bytes) {
  if (!bytes) return nullptr;
  void* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = heap_caps_malloc(bytes, MALLOC_CAP_8BIT);
  return p;
}

void* alloc_aligned_prefer_psram(size_t bytes) {
  if (!bytes) return nullptr;
  void* p = heap_caps_aligned_alloc(
      kPpaBufferAlignment, bytes,
      MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
  if (!p) {
    p = heap_caps_aligned_alloc(
        kPpaBufferAlignment, bytes,
        MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
  }
  // Preview is optional. If only its stricter alignment requirement fails,
  // the established LVGL path must still receive an image.
  if (!p) p = alloc_prefer_psram(bytes);
  return p;
}

bool psram_budget_ok(size_t needed) {
  const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
  const size_t free_total = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  const size_t reserve =
      psram_budget::fractionCapped(kMaxPsramReserveBytes);
  return largest >= needed && free_total >= needed + reserve;
}

bool in_picture_slot(const void* data) {
  return data && (data == g_slots[0].data || data == g_slots[1].data);
}

// A picture in the screen's size as the hardware decoder writes it: whole
// 16x16 blocks (hw_decode_jpeg).
size_t picture_slot_bytes(uint32_t w, uint32_t h) {
  return static_cast<size_t>(jpeg_padded_output::align_up(w, 16)) *
         jpeg_padded_output::align_up(h, 16) * sizeof(uint16_t);
}

uint8_t* alloc_picture_slot(size_t bytes, size_t& capacity) {
  capacity = 0;
#if defined(CONFIG_IDF_TARGET_ESP32P4) && SOC_JPEG_DECODE_SUPPORTED
  // The hardware decoder writes into it directly: its alignment and size.
  jpeg_decode_memory_alloc_cfg_t mem_cfg{};
  mem_cfg.buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER;
  size_t allocated = 0;
  void* p = jpeg_alloc_decoder_mem(bytes, &mem_cfg, &allocated);
  if (p && allocated < bytes) {
    free(p);
    p = nullptr;
  }
  if (p) capacity = allocated;
#else
  void* p = alloc_aligned_prefer_psram(bytes);
  if (p) capacity = bytes;
#endif
  return static_cast<uint8_t*>(p);
}

// The slot the next picture (or the composite frame) goes into: the one the
// shown picture does not use, fetched once and then kept.
PictureSlot* spare_slot(size_t bytes) {
  const void* shown = g_cache_dsc ? g_cache_dsc->data : nullptr;
  PictureSlot* slot = g_slots[0].data && g_slots[0].data == shown ? &g_slots[1] : &g_slots[0];
  if (slot->data && slot->capacity >= bytes) return slot;
  if (slot->data) {
    // Another screen size (a new layout): the old block goes first.
    free(slot->data);
    *slot = PictureSlot{};
  }
  if (!psram_budget_ok(bytes)) {
    Serial.printf("[Screensaver] PSRAM budget too small for %u bytes\n",
                  static_cast<unsigned>(bytes));
    return nullptr;
  }
  slot->data = alloc_picture_slot(bytes, slot->capacity);
  if (!slot->data) {
    Serial.printf("[Screensaver] Picture slot missing: %u bytes\n",
                  static_cast<unsigned>(bytes));
    return nullptr;
  }
  return slot;
}

// Closed, only the shown picture's slot stays: the next opening shows it at
// once, the spare is fetched again then.
void release_spare_slot() {
  const void* shown = g_cache_dsc ? g_cache_dsc->data : nullptr;
  for (PictureSlot& slot : g_slots) {
    if (slot.data && slot.data != shown) {
      free(slot.data);
      slot = PictureSlot{};
    }
  }
}

void free_screensaver_dsc(lv_image_dsc_t*& dsc) {
  if (!dsc) return;
  // LVGL caches decode results by pointer address. Without dropping the
  // entry, a later malloc at the same address can reuse the old image;
  // see the same media-cover issue in free_media_cover_dsc. A slot's pixels
  // stay for the next picture.
  lv_image_cache_drop(dsc);
  if (dsc->data && !in_picture_slot(dsc->data)) {
    free(const_cast<uint8_t*>(dsc->data));
  }
  free(dsc);
  dsc = nullptr;
}

void set_image_src_without_invalidation(lv_obj_t* image, const void* src) {
  if (!image) return;
  lv_display_t* display = lv_obj_get_display(image);
  if (display) lv_display_enable_invalidation(display, false);
  lv_image_set_src(image, src);
  if (display) lv_display_enable_invalidation(display, true);
}

#if defined(CONFIG_IDF_TARGET_ESP32P4)
// The frame goes into the spare picture slot: between two pictures it holds
// nothing (the next picture is decoded into it later), so the frame takes no
// 2 MB block of its own (PictureSlot). The device has copied the frame when
// present_composited_screensaver_frame returns.
bool ensure_composite_draw_buf(ScreensaverState* st) {
  if (!st) return false;
  const uint32_t width = grid_layout::screen_w();
  const uint32_t height = grid_layout::screen_h();
  const uint32_t stride = width * sizeof(uint16_t);
  const size_t needed = static_cast<size_t>(stride) * height;
  if (needed > UINT32_MAX) return false;
  PictureSlot* slot = spare_slot(picture_slot_bytes(width, height));
  if (!slot) {
    Serial.printf("[Screensaver] Composite buffer missing: %u bytes\n",
                  static_cast<unsigned>(needed));
    return false;
  }
  return lv_draw_buf_init(&st->composite_draw_buf, width, height,
                          LV_COLOR_FORMAT_RGB565, stride, slot->data,
                          static_cast<uint32_t>(needed)) == LV_RESULT_OK;
}

// The wallpaper copied into the frame, LVGL drawing only what lies above it
// (composite_over_image.h); false when LVGL would not draw it as a plain
// copy (the caller takes the snapshot), `refused` names the failed check.
bool composite_over_wallpaper(ScreensaverState* st, lv_display_t* display,
                              lv_obj_t* top_layer, const char** refused,
                              composite_over_image::Timing* timing) {
  return composite_over_image::render(display, top_layer, st->image, g_cache_dsc,
                                      &st->composite_draw_buf, refused, timing);
}

bool present_composited_screensaver_frame(ScreensaverState* st) {
  if (!st || !st->overlay || !ensure_composite_draw_buf(st)) return false;
  lv_display_t* display = lv_obj_get_display(st->overlay);
  lv_obj_t* top_layer = display ? lv_display_get_layer_top(display) : nullptr;
  if (!top_layer) return false;

  const uint32_t snapshot_started = millis();
  // Use the entire top layer intentionally so the clock and tiles remain
  // visible during slide transitions and are presented together.
  const char* refused = nullptr;
  composite_over_image::Timing timing;
  timing.now_ms = []() -> uint32_t { return millis(); };
  if (!composite_over_wallpaper(st, display, top_layer, &refused, &timing) &&
      lv_snapshot_take_to_draw_buf(top_layer, LV_COLOR_FORMAT_RGB565,
                                   &st->composite_draw_buf) != LV_RESULT_OK) {
    Serial.println("[Screensaver] Composite snapshot failed");
    return false;
  }
  const uint32_t snapshot_ms = millis() - snapshot_started;

  const bool preview_ok = Device::displayTryFullFramePreview(
      0, 0, grid_layout::screen_w(), grid_layout::screen_h(),
      grid_layout::screen_w(),
      reinterpret_cast<const uint16_t*>(st->composite_draw_buf.data),
      st->composite_draw_buf.data_size,
      false);  // The snapshot uses native RGB565, not RGB565_SWAPPED.
  // A slideshow frame needs one atomic swap only. Do not leave the persistent
  // camera mirroring state active while the normal UI resumes underneath it.
  Device::displayEndFullFramePreview();
  if (refused) {
    Serial.printf("[Screensaver] Composite-Preview %s in %u ms (snapshot %u, present %u); copy refused: %s\n",
                  preview_ok ? "OK" : "skipped",
                  static_cast<unsigned>(millis() - snapshot_started),
                  static_cast<unsigned>(snapshot_ms),
                  static_cast<unsigned>(millis() - snapshot_started - snapshot_ms),
                  refused);
  } else {
    Serial.printf("[Screensaver] Composite-Preview %s in %u ms (copy %u: picture %u, above %u; present %u)\n",
                  preview_ok ? "OK" : "skipped",
                  static_cast<unsigned>(millis() - snapshot_started),
                  static_cast<unsigned>(snapshot_ms),
                  static_cast<unsigned>(timing.copy_ms),
                  static_cast<unsigned>(timing.draw_ms),
                  static_cast<unsigned>(millis() - snapshot_started - snapshot_ms));
  }
  if (preview_ok) {
    // The presented frame is the whole top layer as it stands, in the
    // framebuffer LVGL draws its next areas into (every P4 driver's
    // full-frame path writes the active buffer). The areas invalidated while
    // the overlay was built are on screen already: drop them instead of
    // rendering the whole screen a second time in bands (about 600 ms on the
    // V2 after every opening, b303). Later changes invalidate as usual.
    lv_inv_area(display, nullptr);
  }
  return preview_ok;
}
#endif

bool is_jpeg(const uint8_t* data, size_t len) {
  return data && len >= 3 && data[0] == 0xFF && data[1] == 0xD8;
}

// Read an SD file into a PSRAM buffer in chunks.
uint8_t* read_wallpaper_file(const String& file_name, size_t& out_len) {
  out_len = 0;
  if (!Device::sdReadyCached()) {
    Serial.println("[Screensaver] microSD not ready");
    return nullptr;
  }
  String path = String(kImageDir) + "/" + file_name;
  // v0.5.0 uses /images. Existing cards/configurations from older releases
  // continue to work without moving files immediately.
  if (!Device::sdFS().exists(path)) {
    const String legacy_path = String(kLegacyWallpaperDir) + "/" + file_name;
    if (Device::sdFS().exists(legacy_path)) path = legacy_path;
  }
  fs::File f = Device::sdFS().open(path, FILE_READ);
  if (!f) {
    Serial.printf("[Screensaver] open fail: '%s'\n", path.c_str());
    return nullptr;
  }
  const size_t len = f.size();
  if (len < 32 || len > kMaxFileBytes) {
    Serial.printf("[Screensaver] Invalid file size: %u bytes\n",
                  static_cast<unsigned>(len));
    f.close();
    return nullptr;
  }
  uint8_t* buf = static_cast<uint8_t*>(alloc_prefer_psram(len));
  if (!buf) {
    Serial.println("[Screensaver] File buffer allocation failed");
    f.close();
    return nullptr;
  }
  size_t pos = 0;
  while (pos < len) {
    size_t chunk = len - pos;
    if (chunk > 64U * 1024U) chunk = 64U * 1024U;
    const size_t got = f.read(buf + pos, chunk);
    if (got == 0) break;
    pos += got;
  }
  f.close();
  if (pos != len) {
    Serial.printf("[Screensaver] Short read: %u/%u bytes\n",
                  static_cast<unsigned>(pos), static_cast<unsigned>(len));
    free(buf);
    return nullptr;
  }
  out_len = len;
  return buf;
}

#if defined(CONFIG_IDF_TARGET_ESP32P4) && SOC_JPEG_DECODE_SUPPORTED
// Hardware decoding like media covers (tile_renderer.cpp): RGB order =
// big-endian RGB565 = LV_COLOR_FORMAT_RGB565_SWAPPED. Any image size: the
// decoder writes whole MCUs and the padding is cut off afterwards
// (jpeg_padded_output.h); a 1280x854 wallpaper took 727 ms in TJpgDec when
// only multiples of 16 used the hardware (V2 b300). A size the driver turns
// away by its header (width times height not divisible by 8) is declared with
// its padding first. An output that does not match the expected MCU layout
// falls back to TJpgDec.
// A picture of exactly native_w x native_h (the screen, without zoom) comes
// out in native byte order instead (BGR order = little-endian RGB565), so the
// screensaver need not turn every pixel (finish_native_in_place); `native`
// says which order the buffer has.
// Returns a malloc buffer of out_w*out_h pixels; the caller must free it.
// With `into` (into_bytes, from jpeg_alloc_decoder_mem) holding the
// decoder's whole blocks, the picture is decoded there and `into` returned
// (the screensaver's picture slot); the caller keeps that buffer.
uint16_t* hw_decode_jpeg(const uint8_t* data, size_t len,
                         uint16_t& out_w, uint16_t& out_h, bool& native,
                         uint16_t native_w = 0, uint16_t native_h = 0,
                         uint16_t* into = nullptr, size_t into_bytes = 0) {
  native = false;
  if (len > UINT32_MAX) return nullptr;

  jpeg_decode_picture_info_t info{};
  esp_err_t err = jpeg_decoder_get_info(data, static_cast<uint32_t>(len), &info);
  if (err != ESP_OK || info.width == 0 || info.height == 0) return nullptr;
  const bool want_native = native_w && info.width == native_w && info.height == native_h;

  // MCU size of the luma component: 4:2:0 = 16x16, 4:2:2 = 16x8, 4:4:4 and
  // gray = 8x8.
  uint32_t mcu_w = 8, mcu_h = 8;
  if (info.sample_method == JPEG_DOWN_SAMPLING_YUV420) {
    mcu_w = 16;
    mcu_h = 16;
  } else if (info.sample_method == JPEG_DOWN_SAMPLING_YUV422) {
    mcu_w = 16;
  }
  const uint32_t stride = jpeg_padded_output::align_up(info.width, mcu_w);
  const uint32_t rows = jpeg_padded_output::align_up(info.height, mcu_h);
  const uint32_t pixels = stride * rows;
  if (pixels > kMaxDecodePixels) return nullptr;

  // The driver turns such a size away by its header alone
  // (jpeg_padded_output::driver_refuses): the hardware gets a copy whose
  // header names the padded size, the same whole MCUs it would have written.
  struct PaddedCopy {
    uint8_t* bytes = nullptr;
    ~PaddedCopy() { free(bytes); }
  } padded;
  if (jpeg_padded_output::driver_refuses(info.width, info.height)) {
    // The driver's own input buffer: aligned as its 2D-DMA wants it.
    jpeg_decode_memory_alloc_cfg_t input_cfg{};
    input_cfg.buffer_direction = JPEG_DEC_ALLOC_INPUT_BUFFER;
    size_t input_bytes = 0;
    padded.bytes = static_cast<uint8_t*>(jpeg_alloc_decoder_mem(len, &input_cfg, &input_bytes));
    if (!padded.bytes || input_bytes < len) return nullptr;
    memcpy(padded.bytes, data, len);
    if (!jpeg_padded_output::declare_padded_size(padded.bytes, len, info.width, info.height, stride, rows)) {
      return nullptr;
    }
    data = padded.bytes;
  }

  const size_t requested_bytes = static_cast<size_t>(pixels) * sizeof(uint16_t);
  const bool own = !into || requested_bytes > into_bytes;
  uint16_t* decoded = into;
  size_t allocated_bytes = into_bytes;
  // A buffer of its own goes on every way out; the caller's stays.
  auto drop = [&]() {
    if (own) free(decoded);
  };
  if (own) {
    if (!psram_budget_ok(requested_bytes)) {
      Serial.printf("[Screensaver] PSRAM budget too small for %u bytes\n",
                    static_cast<unsigned>(requested_bytes));
      return nullptr;
    }
    jpeg_decode_memory_alloc_cfg_t mem_cfg{};
    mem_cfg.buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER;
    allocated_bytes = 0;
    decoded = static_cast<uint16_t*>(
        jpeg_alloc_decoder_mem(requested_bytes, &mem_cfg, &allocated_bytes));
    if (!decoded || allocated_bytes < requested_bytes) {
      drop();
      Serial.printf("[Screensaver] HW JPEG PSRAM buffer missing: %u bytes\n",
                    static_cast<unsigned>(requested_bytes));
      return nullptr;
    }
  }

  // Keep the engine alive as for media covers. Creating/destroying it per
  // image acquires/releases the 2D DMA pool shared by JPEG and PPA.
  // This churn was suspected of losing transactions on Tab5
  // (the reported PPA stall).
  static jpeg_decoder_handle_t s_engine = nullptr;
  jpeg_decode_cfg_t decode_cfg{};
  decode_cfg.output_format = JPEG_DECODE_OUT_FORMAT_RGB565;
  decode_cfg.rgb_order =
      want_native ? JPEG_DEC_RGB_ELEMENT_ORDER_BGR : JPEG_DEC_RGB_ELEMENT_ORDER_RGB;
  decode_cfg.conv_std = JPEG_YUV_RGB_CONV_STD_BT601;
  uint32_t decoded_bytes = 0;
  {
    // Never decode concurrently with a PPA rotation; they share the 2D DMA
    // pool (see dma2d_arbiter.h).
    Dma2dArbiterGuard dma2d_guard(2000);
    if (!dma2d_guard.locked()) {
      drop();
      Serial.println("[Screensaver] 2D DMA arbiter timeout, using software fallback");
      return nullptr;
    }
    if (!s_engine) {
      jpeg_decode_engine_cfg_t engine_cfg{};
      engine_cfg.intr_priority = 0;
      // Full-screen images need more time than 240-pixel covers.
      engine_cfg.timeout_ms = 500;
      err = jpeg_new_decoder_engine(&engine_cfg, &s_engine);
      if (err != ESP_OK || !s_engine) {
        s_engine = nullptr;
        drop();
        Serial.printf("[Screensaver] HW JPEG engine unavailable: %s\n",
                      esp_err_to_name(err));
        return nullptr;
      }
    }
    err = jpeg_decoder_process(s_engine, &decode_cfg, data,
                               static_cast<uint32_t>(len),
                               reinterpret_cast<uint8_t*>(decoded),
                               static_cast<uint32_t>(allocated_bytes),
                               &decoded_bytes);
    if (err != ESP_OK || decoded_bytes < requested_bytes) {
      drop();
      Serial.printf("[Screensaver] HW JPEG decode failed: %s bytes=%u/%u\n",
                    esp_err_to_name(err),
                    static_cast<unsigned>(decoded_bytes),
                    static_cast<unsigned>(requested_bytes));
      // Destroy the engine under the same lock required by its shared-pool
      // lifecycle.
      jpeg_del_decoder_engine(s_engine);
      s_engine = nullptr;
      return nullptr;
    }
  }
  // The decoder reports the size it wrote; another MCU layout than the one
  // assumed above would shift every row.
  if (decoded_bytes != requested_bytes) {
    drop();
    Serial.printf("[Screensaver] HW JPEG layout %ux%u unexpected: bytes=%u/%u, using software fallback\n",
                  static_cast<unsigned>(stride), static_cast<unsigned>(rows),
                  static_cast<unsigned>(decoded_bytes),
                  static_cast<unsigned>(requested_bytes));
    return nullptr;
  }
  jpeg_padded_output::crop_in_place(decoded, stride, info.width, info.height);

  out_w = static_cast<uint16_t>(info.width);
  out_h = static_cast<uint16_t>(info.height);
  native = want_native;
  return decoded;
}
#endif

// TJpgDec fallback for targets without the JPEG hardware, very large images
// and decoder failures.
struct SwJpegCtx {
  const uint8_t* data = nullptr;
  size_t len = 0;
  size_t pos = 0;
  uint16_t* pixels = nullptr;
  uint16_t w = 0;
  uint16_t h = 0;
};

size_t sw_jpeg_input(JDEC* jd, uint8_t* buff, size_t ndata) {
  SwJpegCtx* ctx = static_cast<SwJpegCtx*>(jd->device);
  if (!ctx || !ctx->data || ctx->pos >= ctx->len) return 0;
  size_t remain = ctx->len - ctx->pos;
  size_t take = (ndata < remain) ? ndata : remain;
  if (buff && take) {
    memcpy(buff, ctx->data + ctx->pos, take);
  }
  ctx->pos += take;
  return take;
}

int sw_jpeg_output(JDEC* jd, void* bitmap, JRECT* rect) {
  SwJpegCtx* ctx = static_cast<SwJpegCtx*>(jd->device);
  if (!ctx || !ctx->pixels || !bitmap) return 0;

  // Use the same byte order as media covers:
  // LV_COLOR_FORMAT_RGB565_SWAPPED.
  const uint8_t* src = static_cast<const uint8_t*>(bitmap);
  const uint16_t rw = rect->right - rect->left + 1;
  for (uint16_t y = rect->top; y <= rect->bottom && y < ctx->h; ++y) {
    for (uint16_t x = rect->left; x <= rect->right && x < ctx->w; ++x) {
      const size_t si = ((y - rect->top) * rw + (x - rect->left)) * 3;
      const uint8_t b = src[si];
      const uint8_t g = src[si + 1];
      const uint8_t r = src[si + 2];
      const uint16_t c = static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
      ctx->pixels[static_cast<size_t>(y) * ctx->w + x] =
          static_cast<uint16_t>((c >> 8) | (c << 8));
    }
  }
  return 1;
}

uint16_t* sw_decode_jpeg(const uint8_t* data, size_t len,
                         uint16_t& out_w, uint16_t& out_h) {
  uint8_t* work = static_cast<uint8_t*>(heap_caps_malloc(4096, MALLOC_CAP_8BIT));
  if (!work) return nullptr;

  SwJpegCtx ctx{};
  ctx.data = data;
  ctx.len = len;

  JDEC jd;
  JRESULT rc = jd_prepare(&jd, sw_jpeg_input, work, 4096, &ctx);
  if (rc != JDR_OK || jd.width == 0 || jd.height == 0 ||
      jd.width > UINT16_MAX || jd.height > UINT16_MAX) {
    Serial.printf("[Screensaver] SW JPEG prepare failed: %d\n",
                  static_cast<int>(rc));
    free(work);
    return nullptr;
  }

  // TJpgDec can scale by 1/2, 1/4 or 1/8 during decoding, bringing even
  // large images within the pixel budget.
  uint8_t scale = 0;
  while (scale < 3 &&
         (static_cast<uint32_t>(jd.width >> scale) *
          static_cast<uint32_t>(jd.height >> scale)) > kMaxDecodePixels) {
    ++scale;
  }
  const uint16_t w = static_cast<uint16_t>(jd.width >> scale);
  const uint16_t h = static_cast<uint16_t>(jd.height >> scale);
  const uint32_t pixels = static_cast<uint32_t>(w) * h;
  if (w == 0 || h == 0 || pixels > kMaxDecodePixels) {
    Serial.printf("[Screensaver] JPEG too large: %ux%u\n",
                  static_cast<unsigned>(jd.width),
                  static_cast<unsigned>(jd.height));
    free(work);
    return nullptr;
  }

  const size_t bytes = static_cast<size_t>(pixels) * sizeof(uint16_t);
  if (!psram_budget_ok(bytes)) {
    Serial.printf("[Screensaver] PSRAM budget too small for %u bytes\n",
                  static_cast<unsigned>(bytes));
    free(work);
    return nullptr;
  }
  uint16_t* out = static_cast<uint16_t*>(alloc_prefer_psram(bytes));
  if (!out) {
    free(work);
    return nullptr;
  }
  memset(out, 0, bytes);

  ctx.pixels = out;
  ctx.w = w;
  ctx.h = h;
  rc = jd_decomp(&jd, sw_jpeg_output, scale);
  free(work);
  if (rc != JDR_OK) {
    Serial.printf("[Screensaver] SW JPEG decode failed: %d\n",
                  static_cast<int>(rc));
    free(out);
    return nullptr;
  }

  out_w = w;
  out_h = h;
  return out;
}

// The corner coverage and black blend live in wallpaper_cover.h (shared with
// make_cover_dsc and the host test); the S3 direct decoder uses them too.
using wallpaper_cover::blend_swapped_rgb565_with_black;
using wallpaper_cover::rounded_pixel_coverage;

#if defined(DEVICE_ESP32_S3_RGB_480)
struct S3DirectJpegCtx {
  const uint8_t* data = nullptr;
  size_t len = 0;
  size_t pos = 0;
  uint16_t* output = nullptr;
  uint16_t target_w = 0;
  uint16_t target_h = 0;
  uint16_t image_inset = 0;
  uint16_t image_w = 0;
  uint16_t image_h = 0;
  uint32_t crop_x = 0;
  uint32_t crop_y = 0;
  uint32_t crop_w = 0;
  uint32_t crop_h = 0;
  uint32_t written_pixels = 0;
  uint16_t corner_radius = 0;
};

size_t s3_direct_jpeg_input(JDEC* jd, uint8_t* buffer, size_t bytes) {
  S3DirectJpegCtx* ctx = static_cast<S3DirectJpegCtx*>(jd->device);
  if (!ctx || !ctx->data || ctx->pos >= ctx->len) return 0;
  const size_t remaining = ctx->len - ctx->pos;
  const size_t take = min(bytes, remaining);
  if (buffer && take) memcpy(buffer, ctx->data + ctx->pos, take);
  ctx->pos += take;
  return take;
}

uint16_t s3_first_mapped_destination(uint32_t source_offset,
                                     uint32_t source_span,
                                     uint16_t destination_span) {
  if (source_span == 0 || destination_span == 0) return destination_span;
  const uint64_t numerator =
      static_cast<uint64_t>(source_offset) * destination_span;
  const uint64_t result =
      (numerator + source_span - 1U) / source_span;
  return static_cast<uint16_t>(
      result < destination_span ? result : destination_span);
}

int s3_direct_jpeg_output(JDEC* jd, void* bitmap, JRECT* rect) {
  S3DirectJpegCtx* ctx = static_cast<S3DirectJpegCtx*>(jd->device);
  if (!ctx || !ctx->output || !bitmap || !rect) return 0;

  const uint32_t crop_right = ctx->crop_x + ctx->crop_w - 1U;
  const uint32_t crop_bottom = ctx->crop_y + ctx->crop_h - 1U;
  const uint32_t source_left =
      rect->left > ctx->crop_x ? rect->left : ctx->crop_x;
  const uint32_t source_right =
      rect->right < crop_right ? rect->right : crop_right;
  const uint32_t source_top =
      rect->top > ctx->crop_y ? rect->top : ctx->crop_y;
  const uint32_t source_bottom =
      rect->bottom < crop_bottom ? rect->bottom : crop_bottom;
  if (source_left > source_right || source_top > source_bottom) return 1;

  const uint16_t dx_begin = s3_first_mapped_destination(
      source_left - ctx->crop_x, ctx->crop_w, ctx->image_w);
  const uint16_t dx_end = s3_first_mapped_destination(
      source_right - ctx->crop_x + 1U, ctx->crop_w, ctx->image_w);
  const uint16_t dy_begin = s3_first_mapped_destination(
      source_top - ctx->crop_y, ctx->crop_h, ctx->image_h);
  const uint16_t dy_end = s3_first_mapped_destination(
      source_bottom - ctx->crop_y + 1U, ctx->crop_h, ctx->image_h);
  if (dx_begin >= dx_end || dy_begin >= dy_end) return 1;

  const uint8_t* source = static_cast<const uint8_t*>(bitmap);
  const uint32_t rect_w =
      static_cast<uint32_t>(rect->right) - rect->left + 1U;
  for (uint16_t dy = dy_begin; dy < dy_end; ++dy) {
    const uint32_t sy = ctx->crop_y +
        (static_cast<uint32_t>(dy) * ctx->crop_h) / ctx->image_h;
    uint16_t* destination = ctx->output +
        static_cast<size_t>(dy + ctx->image_inset) * ctx->target_w +
        ctx->image_inset;
    for (uint16_t dx = dx_begin; dx < dx_end; ++dx) {
      const uint32_t sx = ctx->crop_x +
          (static_cast<uint32_t>(dx) * ctx->crop_w) / ctx->image_w;
      const size_t source_index =
          (static_cast<size_t>(sy - rect->top) * rect_w +
           (sx - rect->left)) * 3U;
      const uint8_t blue = source[source_index];
      const uint8_t green = source[source_index + 1U];
      const uint8_t red = source[source_index + 2U];
      const uint16_t native = static_cast<uint16_t>(
          ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3));
      const uint16_t swapped =
          static_cast<uint16_t>((native >> 8) | (native << 8));
      destination[dx] = blend_swapped_rgb565_with_black(
          swapped, rounded_pixel_coverage(dx, dy, ctx->image_w,
                                           ctx->image_h, ctx->corner_radius));
      ++ctx->written_pixels;
    }
  }
  return 1;
}

// Writes the cover into `output` (the picture slot, target_w x target_h).
lv_image_dsc_t* s3_decode_jpeg_direct_cover(
    const uint8_t* data, size_t len, uint16_t target_w, uint16_t target_h,
    uint16_t focus_x, uint16_t focus_y, uint16_t zoom,
    uint16_t& source_w, uint16_t& source_h, uint16_t corner_radius,
    uint16_t* output) {
  source_w = 0;
  source_h = 0;
  uint8_t* work =
      static_cast<uint8_t*>(heap_caps_malloc(4096, MALLOC_CAP_8BIT));
  if (!work) return nullptr;

  S3DirectJpegCtx ctx{};
  ctx.corner_radius = corner_radius;
  ctx.data = data;
  ctx.len = len;
  JDEC decoder{};
  const JRESULT prepare_result =
      jd_prepare(&decoder, s3_direct_jpeg_input, work, 4096, &ctx);
  if (prepare_result != JDR_OK || decoder.width == 0 || decoder.height == 0 ||
      decoder.width > UINT16_MAX || decoder.height > UINT16_MAX) {
    Serial.printf("[Screensaver] S3 direct JPEG prepare failed: %d\n",
                  static_cast<int>(prepare_result));
    free(work);
    return nullptr;
  }

  source_w = static_cast<uint16_t>(decoder.width);
  source_h = static_cast<uint16_t>(decoder.height);
  const uint32_t source_pixels =
      static_cast<uint32_t>(source_w) * source_h;
  if (source_pixels > kMaxDecodePixels) {
    Serial.printf("[Screensaver] S3 direct JPEG too large: %ux%u\n",
                  static_cast<unsigned>(source_w),
                  static_cast<unsigned>(source_h));
    free(work);
    return nullptr;
  }

  ctx.image_inset = 0;  // The whole screen (image_radius()).
  if (target_w <= ctx.image_inset * 2 ||
      target_h <= ctx.image_inset * 2) {
    free(work);
    return nullptr;
  }
  ctx.target_w = target_w;
  ctx.target_h = target_h;
  ctx.image_w = target_w - ctx.image_inset * 2;
  ctx.image_h = target_h - ctx.image_inset * 2;

  ctx.crop_w = source_w;
  ctx.crop_h = static_cast<uint32_t>(
      (static_cast<uint64_t>(ctx.crop_w) * ctx.image_h) / ctx.image_w);
  if (ctx.crop_h > source_h || ctx.crop_h == 0) {
    ctx.crop_h = source_h;
    ctx.crop_w = static_cast<uint32_t>(
        (static_cast<uint64_t>(ctx.crop_h) * ctx.image_w) / ctx.image_h);
    if (ctx.crop_w > source_w) ctx.crop_w = source_w;
  }
  if (ctx.crop_w == 0 || ctx.crop_h == 0) {
    free(work);
    return nullptr;
  }
  if (zoom < 1000U) zoom = 1000U;
  if (zoom > 3000U) zoom = 3000U;
  ctx.crop_w = (ctx.crop_w * 1000U) / zoom;
  ctx.crop_h = (ctx.crop_h * 1000U) / zoom;
  if (ctx.crop_w < 1U) ctx.crop_w = 1U;
  if (ctx.crop_h < 1U) ctx.crop_h = 1U;
  if (ctx.crop_w > source_w) ctx.crop_w = source_w;
  if (ctx.crop_h > source_h) ctx.crop_h = source_h;
  if (focus_x > 1000U) focus_x = 1000U;
  if (focus_y > 1000U) focus_y = 1000U;
  ctx.crop_x = ((source_w - ctx.crop_w) * focus_x) / 1000U;
  ctx.crop_y = ((source_h - ctx.crop_h) * focus_y) / 1000U;

  const size_t output_bytes =
      static_cast<size_t>(target_w) * target_h * sizeof(uint16_t);
  if (!output) {
    free(work);
    return nullptr;
  }
  ctx.output = output;
  memset(ctx.output, 0, output_bytes);

  const JRESULT decode_result =
      jd_decomp(&decoder, s3_direct_jpeg_output, 0);
  free(work);
  const uint32_t expected_pixels =
      static_cast<uint32_t>(ctx.image_w) * ctx.image_h;
  if (decode_result != JDR_OK || ctx.written_pixels != expected_pixels) {
    Serial.printf(
        "[Screensaver] S3 direct JPEG decode failed: result=%d "
        "pixels=%lu/%lu\n",
        static_cast<int>(decode_result),
        static_cast<unsigned long>(ctx.written_pixels),
        static_cast<unsigned long>(expected_pixels));
    return nullptr;
  }

  lv_image_dsc_t* descriptor =
      static_cast<lv_image_dsc_t*>(malloc(sizeof(lv_image_dsc_t)));
  if (!descriptor) return nullptr;
  memset(descriptor, 0, sizeof(*descriptor));
  descriptor->header.magic = LV_IMAGE_HEADER_MAGIC;
  descriptor->header.cf = LV_COLOR_FORMAT_RGB565_SWAPPED;
  descriptor->header.w = target_w;
  descriptor->header.h = target_h;
  descriptor->header.stride = target_w * sizeof(uint16_t);
  descriptor->data_size = output_bytes;
  descriptor->data = reinterpret_cast<const uint8_t*>(ctx.output);
  return descriptor;
}
#endif

// Build the final screen image over the whole screen, its corners the
// configured tile radius plus the tiles' distance to the edge (concentric,
// image_radius()). PPA and LVGL share this full-frame buffer,
// so opening needs neither additional clipping nor rendering in bands.
// Written into `out` (the picture slot: 64-byte aligned, so the 8-inch
// device's PPA can read it directly).
lv_image_dsc_t* make_cover_dsc(const uint16_t* src, uint16_t src_w,
                               uint16_t src_h, uint16_t target_w,
                               uint16_t target_h, uint16_t focus_x,
                               uint16_t focus_y, uint16_t zoom, uint16_t corner_radius,
                               uint16_t* out) {
  if (!src || !out || src_w == 0 || src_h == 0 || target_w == 0 || target_h == 0) {
    return nullptr;
  }
  const uint16_t image_inset = 0;
  if (target_w <= image_inset * 2 || target_h <= image_inset * 2) {
    return nullptr;
  }
  const uint16_t image_w = target_w - image_inset * 2;
  const uint16_t image_h = target_h - image_inset * 2;

  wallpaper_cover::Crop crop;
  if (!wallpaper_cover::crop_for(src_w, src_h, image_w, image_h, focus_x, focus_y,
                                 zoom, crop)) {
    return nullptr;
  }

  const size_t bytes = static_cast<size_t>(target_w) * target_h * sizeof(uint16_t);
  // Every image pixel is written below; only an inset leaves a black frame.
  if (image_inset) memset(out, 0, bytes);

  // The source column per target column, computed once (internal RAM; the
  // per-pixel division is the fallback without it).
  uint16_t* column_map = static_cast<uint16_t*>(
      heap_caps_malloc(static_cast<size_t>(image_w) * sizeof(uint16_t),
                       MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  // Native RGB565 (to_native), the composite frame's own format: the frame
  // takes the picture with one copy (composite_over_wallpaper).
  wallpaper_cover::cover_pixels(
      src, src_w, crop, out + static_cast<size_t>(image_inset) * target_w + image_inset,
      target_w, image_w, image_h, corner_radius, column_map, true);
  heap_caps_free(column_map);

  lv_image_dsc_t* dsc = static_cast<lv_image_dsc_t*>(malloc(sizeof(lv_image_dsc_t)));
  if (!dsc) return nullptr;
  memset(dsc, 0, sizeof(*dsc));
  dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
  dsc->header.cf = LV_COLOR_FORMAT_RGB565;
  dsc->header.w = target_w;
  dsc->header.h = target_h;
  dsc->header.stride = target_w * 2;
  dsc->data_size = bytes;
  dsc->data = reinterpret_cast<const uint8_t*>(out);
  return dsc;
}

// A decoded picture already in the screen's size without zoom (always the
// Bridge's, which fits it to the screen) becomes the cover where the decoder
// wrote it: corners and byte order in place, no second 2 MB buffer and no
// copy (V2: 85 of 131 ms). Only a buffer aligned for the composite (the HW
// decoder's); nullptr otherwise, then make_cover_dsc copies.
lv_image_dsc_t* finish_cover_in_place(uint16_t* pixels, uint16_t w, uint16_t h,
                                      uint16_t target_w, uint16_t target_h,
                                      uint16_t focus_x, uint16_t focus_y,
                                      uint16_t zoom, uint16_t corner_radius,
                                      bool native) {
  wallpaper_cover::Crop crop;
  if (!pixels || reinterpret_cast<uintptr_t>(pixels) % kPpaBufferAlignment != 0 ||
      !wallpaper_cover::crop_for(w, h, target_w, target_h, focus_x, focus_y, zoom, crop) ||
      !wallpaper_cover::is_whole_source(crop, w, h, target_w, target_h)) {
    return nullptr;
  }
  lv_image_dsc_t* dsc = static_cast<lv_image_dsc_t*>(malloc(sizeof(lv_image_dsc_t)));
  if (!dsc) return nullptr;
  if (native) {
    wallpaper_cover::finish_native_in_place(pixels, w, h, corner_radius);
  } else {
    wallpaper_cover::finish_in_place(pixels, w, h, corner_radius, true);
  }
  memset(dsc, 0, sizeof(*dsc));
  dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
  dsc->header.cf = LV_COLOR_FORMAT_RGB565;
  dsc->header.w = target_w;
  dsc->header.h = target_h;
  dsc->header.stride = target_w * 2;
  dsc->data_size = static_cast<uint32_t>(target_w) * target_h * sizeof(uint16_t);
  dsc->data = reinterpret_cast<const uint8_t*>(pixels);
  return dsc;
}

// A decoded picture in its slot that fills the screen stretched from its top
// (a 16:9 picture on the 16:10 V2) becomes the cover where it lies, rows
// from the bottom up (wallpaper_cover::cover_in_place), instead of a second
// buffer. Only the decoders' byte-swapped order; nullptr when the crop does
// not allow it.
lv_image_dsc_t* stretch_cover_in_place(uint16_t* pixels, uint16_t w, uint16_t h,
                                       uint16_t target_w, uint16_t target_h,
                                       uint16_t focus_x, uint16_t focus_y,
                                       uint16_t zoom, uint16_t corner_radius,
                                       bool native) {
  wallpaper_cover::Crop crop;
  if (native || !wallpaper_cover::crop_for(w, h, target_w, target_h, focus_x, focus_y, zoom, crop) ||
      !wallpaper_cover::cover_in_place_ok(crop, w, target_w, target_h)) {
    return nullptr;
  }
  uint16_t* row = static_cast<uint16_t*>(
      heap_caps_malloc(static_cast<size_t>(w) * sizeof(uint16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  lv_image_dsc_t* dsc = static_cast<lv_image_dsc_t*>(malloc(sizeof(lv_image_dsc_t)));
  if (!row || !dsc) {
    heap_caps_free(row);
    free(dsc);
    return nullptr;
  }
  uint16_t* column_map = static_cast<uint16_t*>(
      heap_caps_malloc(static_cast<size_t>(target_w) * sizeof(uint16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  wallpaper_cover::cover_in_place(pixels, w, crop, target_w, target_h, corner_radius, column_map, row, true);
  heap_caps_free(column_map);
  heap_caps_free(row);
  memset(dsc, 0, sizeof(*dsc));
  dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
  dsc->header.cf = LV_COLOR_FORMAT_RGB565;
  dsc->header.w = target_w;
  dsc->header.h = target_h;
  dsc->header.stride = target_w * 2;
  dsc->data_size = static_cast<uint32_t>(target_w) * target_h * sizeof(uint16_t);
  dsc->data = reinterpret_cast<const uint8_t*>(pixels);
  return dsc;
}

// Decodes a JPEG in memory into the screen-sized cover in `slot`. `owned`
// data (an SD file) is freed right after decoding, before the cover is cut,
// keeping the PSRAM peak as before; otherwise the caller keeps it.
lv_image_dsc_t* decode_jpeg_to_size(const char* name, const uint8_t* data,
                                    size_t len, bool owned,
                                    uint16_t target_w, uint16_t target_h,
                                    uint16_t focus_x, uint16_t focus_y,
                                    uint16_t zoom, uint16_t corner_radius,
                                    uint32_t pipeline_started_ms,
                                    uint32_t read_ms, PictureSlot& slot) {
  auto release = [&]() {
    if (owned) free(const_cast<uint8_t*>(data));
    owned = false;
  };
  if (!is_jpeg(data, len)) {
    Serial.println("[Screensaver] File is not a JPEG");
    GuitionS3Diagnostics::logSlideshowDecode(
        name, len, 0, 0, target_w, target_h,
        static_cast<uint32_t>(target_w) * sizeof(uint16_t), "none", false,
        read_ms, 0, 0);
    release();
    return nullptr;
  }

  const uint32_t decode_started_ms = millis();
  uint16_t w = 0;
  uint16_t h = 0;
#if defined(DEVICE_ESP32_S3_RGB_480)
  lv_image_dsc_t* dsc = s3_decode_jpeg_direct_cover(
      data, len, target_w, target_h, focus_x, focus_y, zoom, w, h, corner_radius,
      reinterpret_cast<uint16_t*>(slot.data));
  const uint32_t decode_ms = millis() - decode_started_ms;
  release();
  GuitionS3Diagnostics::logSlideshowDecode(
      name, len, w, h, target_w, target_h,
      static_cast<uint32_t>(target_w) * sizeof(uint16_t),
      "SW-direct", dsc != nullptr, read_ms, decode_ms, 0);
  if (dsc) {
    Serial.printf(
        "[Screensaver] SW-direct Decode %ux%u -> %ux%u in %u ms\n",
        static_cast<unsigned>(w), static_cast<unsigned>(h),
        static_cast<unsigned>(target_w), static_cast<unsigned>(target_h),
        static_cast<unsigned>(millis() - pipeline_started_ms));
  }
  return dsc;
#else
  uint16_t* pixels = nullptr;
  bool hw = false;
  bool native = false;
  const char* decoder = "SW";
  uint16_t* const slot_pixels = reinterpret_cast<uint16_t*>(slot.data);
#if defined(CONFIG_IDF_TARGET_ESP32P4) && SOC_JPEG_DECODE_SUPPORTED
  // A picture of the screen's size without zoom comes out in native order;
  // one that fits the slot is decoded straight into it.
  pixels = hw_decode_jpeg(data, len, w, h, native, zoom <= 1000 ? target_w : 0,
                          zoom <= 1000 ? target_h : 0, slot_pixels, slot.capacity);
  hw = pixels != nullptr;
  if (hw) decoder = "HW";
#endif
  if (!pixels) {
    native = false;
    pixels = sw_decode_jpeg(data, len, w, h);
  }
  const uint32_t decode_ms = millis() - decode_started_ms;
  release();
  if (!pixels) {
    GuitionS3Diagnostics::logSlideshowDecode(
        name, len, w, h, target_w, target_h,
        static_cast<uint32_t>(target_w) * sizeof(uint16_t),
        decoder, false, read_ms, decode_ms, 0);
    return nullptr;
  }

  const uint32_t cover_started_ms = millis();
  lv_image_dsc_t* dsc = nullptr;
  const char* cover_way = "copy";
  if (pixels == slot_pixels) {
    dsc = finish_cover_in_place(pixels, w, h, target_w, target_h,
                                focus_x, focus_y, zoom, corner_radius, native);
    cover_way = native ? "native" : "in place";
    if (!dsc) {
      dsc = stretch_cover_in_place(pixels, w, h, target_w, target_h,
                                   focus_x, focus_y, zoom, corner_radius, native);
      cover_way = "stretched in place";
    }
    if (!dsc) {
      // Any other crop (a zoom) reads the picture from a copy of its own.
      const size_t bytes = static_cast<size_t>(w) * h * sizeof(uint16_t);
      pixels = static_cast<uint16_t*>(alloc_prefer_psram(bytes));
      if (pixels) memcpy(pixels, slot_pixels, bytes);
      cover_way = "copy";
    }
  }
  if (!dsc && pixels) {
    // The copy expects the decoders' usual byte-swapped order.
    if (native) wallpaper_cover::swap_row(pixels, static_cast<uint32_t>(w) * h);
    dsc = make_cover_dsc(pixels, w, h, target_w, target_h, focus_x, focus_y, zoom, corner_radius,
                         slot_pixels);
  }
  const uint32_t cover_ms = millis() - cover_started_ms;
  // A buffer of its own goes; the slot stays.
  if (pixels != slot_pixels) free(pixels);
  GuitionS3Diagnostics::logSlideshowDecode(
      name, len, w, h, target_w, target_h,
      static_cast<uint32_t>(target_w) * sizeof(uint16_t),
      decoder, dsc != nullptr, read_ms, decode_ms, cover_ms);
  if (dsc) {
    Serial.printf("[Screensaver] %s-Decode %ux%u -> %ux%u in %u ms (read %u, decode %u, cover %u %s)\n",
                  decoder,
                  static_cast<unsigned>(w), static_cast<unsigned>(h),
                  static_cast<unsigned>(target_w), static_cast<unsigned>(target_h),
                  static_cast<unsigned>(millis() - pipeline_started_ms),
                  static_cast<unsigned>(read_ms), static_cast<unsigned>(decode_ms),
                  static_cast<unsigned>(cover_ms), cover_way);
  }
  return dsc;
#endif
}

lv_image_dsc_t* decode_wallpaper_to_size(const String& file_name,
                                         uint16_t target_w, uint16_t target_h,
                                         uint16_t focus_x, uint16_t focus_y,
                                         uint16_t zoom, uint16_t corner_radius,
                                         PictureSlot& slot) {
  const uint32_t pipeline_started_ms = millis();
  size_t len = 0;
  uint8_t* file = read_wallpaper_file(file_name, len);
  if (!file) {
    GuitionS3Diagnostics::logSlideshowDecode(
        file_name.c_str(), 0, 0, 0, target_w, target_h,
        static_cast<uint32_t>(target_w) * sizeof(uint16_t), "none", false,
        millis() - pipeline_started_ms, 0, 0);
    return nullptr;
  }
  return decode_jpeg_to_size(file_name.c_str(), file, len, true, target_w,
                             target_h, focus_x, focus_y, zoom, corner_radius,
                             pipeline_started_ms, millis() - pipeline_started_ms, slot);
}

// The cache holds this picture in the screen's size and corners.
bool cache_holds(const ScreensaverWallpaperConfig& wallpaper) {
  return g_cache_dsc && g_cache_name == wallpaper.file_name &&
         g_cache_w == grid_layout::screen_w() &&
         g_cache_h == grid_layout::screen_h() &&
         g_cache_focus_x == wallpaper.focus_x &&
         g_cache_focus_y == wallpaper.focus_y &&
         g_cache_zoom == wallpaper.zoom && g_cache_radius == image_radius();
}

// The slide's file, or the Bridge's `picture` named by wallpaper.file_name
// (ha_picture_source), decoded into the spare picture slot; it becomes the
// single cached picture.
lv_image_dsc_t* get_or_decode_cached(const ScreensaverWallpaperConfig& wallpaper,
                                     uint16_t w, uint16_t h,
                                     lv_obj_t* visible_image = nullptr,
                                     const bridge_images::Picture* picture = nullptr) {
  const String& name = wallpaper.file_name;
  if (g_cache_dsc && g_cache_name == name && g_cache_w == w && g_cache_h == h &&
      g_cache_focus_x == wallpaper.focus_x &&
      g_cache_focus_y == wallpaper.focus_y && g_cache_zoom == wallpaper.zoom && g_cache_radius == image_radius()) {
    return g_cache_dsc;
  }
  const uint16_t corner_radius = image_radius();
  // The shown picture stays in its slot while the next one is decoded.
  PictureSlot* slot = spare_slot(picture_slot_bytes(w, h));
  if (!slot) return nullptr;
  lv_image_dsc_t* dsc =
      picture ? decode_jpeg_to_size(name.c_str(), picture->jpeg, picture->length, false, w, h,
                                    wallpaper.focus_x, wallpaper.focus_y, wallpaper.zoom,
                                    corner_radius, millis(), 0, *slot)
              : decode_wallpaper_to_size(name, w, h, wallpaper.focus_x, wallpaper.focus_y,
                                         wallpaper.zoom, corner_radius, *slot);
  if (!dsc) return nullptr;
  // Detach the old source from the visible LVGL object only now, immediately
  // before swapping caches. The previous slide stays visible during decoding
  // but never references already freed memory.
  if (visible_image && g_cache_dsc) {
    set_image_src_without_invalidation(visible_image, nullptr);
  }
  // Replace the old slot only after successful decoding. Callers ensure
  // that no overlay still displays the old buffer.
  free_screensaver_dsc(g_cache_dsc);
  g_cache_dsc = dsc;
  ++g_cache_generation;
  g_cache_name = name;
  g_cache_w = w;
  g_cache_h = h;
  g_cache_focus_x = wallpaper.focus_x;
  g_cache_focus_y = wallpaper.focus_y;
  g_cache_zoom = wallpaper.zoom;
  g_cache_radius = corner_radius;
  // Decoded ahead while closed: the old picture's slot is not kept.
  if (!g_state) release_spare_slot();
  return dsc;
}

// The screensaver's picture from Home Assistant (screensaver_uses_ha_picture):
// the Bridge's picture of the entity in the screen's size and placement
// (a Camera tile's picture of the same entity has its own size), centered and
// unzoomed since the Bridge already placed it on the screen. Its name carries
// the picture's key and placement, so a new picture decodes and the same one
// is reused. Without a picture in bridge_images (`picture` null) a decoded one
// of the same entity stays; false without either.
bool ha_picture_source(ScreensaverWallpaperConfig& out,
                       const bridge_images::Picture*& picture) {
  const ScreensaverConfigData& config = screensaverConfig.get();
  out = ScreensaverWallpaperConfig{};
  const String prefix = String("ha:") + config.picture_entity + "#";
  picture = bridge_images::find(config.picture_entity.c_str(),
                                static_cast<uint16_t>(grid_layout::screen_w()),
                                static_cast<uint16_t>(grid_layout::screen_h()), config.picture_fit);
  if (picture) {
    out.file_name = prefix + picture->key + "/" + String(picture->fit);
    return true;
  }
  if (g_cache_dsc && g_cache_name.startsWith(prefix)) {
    out.file_name = g_cache_name;
    return true;
  }
  return false;
}

bool is_wallpaper_file(const String& file_name) {
  if (!file_name.length() || file_name.indexOf('/') >= 0 ||
      file_name.indexOf('\\') >= 0 || file_name.indexOf("..") >= 0) {
    return false;
  }
  String lower = file_name;
  lower.toLowerCase();
  return lower.endsWith(".jpg") || lower.endsWith(".jpeg");
}

// is_wallpaper_file checks the filename pattern, not existence on SD.
// Without this check, an image deleted since being configured would leave
// from_config true, so apply_wallpaper() would skip the fallback search
// and fail even if other valid images remained on the card.
bool sd_wallpaper_file_exists(const String& file_name) {
  if (!is_wallpaper_file(file_name) || !Device::sdReadyCached()) return false;
  return Device::sdFS().exists(String(kImageDir) + "/" + file_name) ||
         Device::sdFS().exists(String(kLegacyWallpaperDir) + "/" + file_name);
}

// A slide is shown only when it is checked and its file is still on the card.
// Entries of deleted files stay in the stored list until the next Web Admin
// save; they must neither be shown nor stall the slideshow.
bool wallpaper_usable(const ScreensaverWallpaperConfig& wallpaper) {
  return wallpaper.enabled && sd_wallpaper_file_exists(wallpaper.file_name);
}

bool any_configured_wallpaper_on_card() {
  for (const auto& wallpaper : screensaverConfig.get().wallpapers) {
    if (sd_wallpaper_file_exists(wallpaper.file_name)) return true;
  }
  return false;
}

// The first-image fallback is only for a card whose images were never
// configured or were all deleted since. Unchecked images stay hidden.
bool find_first_sd_wallpaper(ScreensaverWallpaperConfig& out) {
  if (!Device::sdReadyCached() || any_configured_wallpaper_on_card()) {
    return false;
  }
  const char* directories[] = {kImageDir, kLegacyWallpaperDir};
  for (const char* directory : directories) {
    fs::File dir = Device::sdFS().open(directory, FILE_READ);
    // Waveshare SDMMC can report isDirectory() false for a successfully
    // opened directory. As in the file manager, openNextFile() is the
    // reliable check here.
    if (!dir) continue;
    fs::File entry = dir.openNextFile();
    while (entry) {
      String name = entry.name();
      const int slash = max(name.lastIndexOf('/'), name.lastIndexOf('\\'));
      if (slash >= 0) name = name.substring(slash + 1);
      const bool usable = !entry.isDirectory() && is_wallpaper_file(name);
      entry.close();
      if (usable) {
        out = ScreensaverWallpaperConfig{};
        out.file_name = name;
        dir.close();
        return true;
      }
      entry = dir.openNextFile();
    }
    dir.close();
  }
  return false;
}

int first_enabled_wallpaper() {
  const auto& wallpapers = screensaverConfig.get().wallpapers;
  for (size_t i = 0; i < wallpapers.size(); ++i) {
    if (wallpaper_usable(wallpapers[i])) return static_cast<int>(i);
  }
  return -1;
}

int next_enabled_wallpaper(int current) {
  const auto& config = screensaverConfig.get();
  const size_t count = config.wallpapers.size();
  if (count == 0) return -1;
  if (config.shuffle && count > 1) {
    // A random image other than the current one; only the picked image is
    // checked on the card (a list of hundreds would cost one card lookup
    // each per slide). After a few misses the next image in order follows.
    for (int attempt = 0; attempt < 8; ++attempt) {
      const size_t i = static_cast<size_t>(random(static_cast<long>(count)));
      if (static_cast<int>(i) == current) continue;
      if (wallpaper_usable(config.wallpapers[i])) return static_cast<int>(i);
    }
  }
  for (size_t step = 1; step <= count; ++step) {
    const size_t i = (static_cast<size_t>(current < 0 ? 0 : current) + step) % count;
    if (wallpaper_usable(config.wallpapers[i])) return static_cast<int>(i);
  }
  return first_enabled_wallpaper();
}

void position_global_clock(ScreensaverState* st) {
  if (!st || !st->clock_box) return;
  const ScreensaverConfigData& config = screensaverConfig.get();
  const int x = (static_cast<int>(config.clock_x) * grid_layout::screen_w()) / 1000;
  const int y = (static_cast<int>(config.clock_y) * grid_layout::screen_h()) / 1000;
  lv_obj_set_pos(st->clock_box, x - lv_obj_get_width(st->clock_box) / 2 + g_shift.dx,
                 y - lv_obj_get_height(st->clock_box) / 2 + g_shift.dy);
}

// Moves the clock and tiles to the next orbit position. Only positions
// change: LVGL redraws the old and new areas, or the caller presents the
// next composited frame with them.
void advance_pixel_shift(ScreensaverState* st) {
  if (!st) return;
  const int16_t radius = screensaver_pixel_shift::radius_for_gap(GRID_GAP);
  g_shift_step = (g_shift_step + 1U) % screensaver_pixel_shift::steps_per_orbit(radius);
  g_shift = screensaver_pixel_shift::offset_at(g_shift_step, radius);
  st->last_shift_ms = millis();
  if (st->slot_grid) lv_obj_set_pos(st->slot_grid, g_shift.dx, g_shift.dy);
  position_global_clock(st);
}

bool pixel_shift_due(const ScreensaverState* st, uint32_t interval_ms) {
  return st && static_cast<uint32_t>(millis() - st->last_shift_ms) >= interval_ms;
}

void on_global_clock_size_changed(lv_event_t* e) {
  ScreensaverState* st =
      static_cast<ScreensaverState*>(lv_event_get_user_data(e));
  if (!st || lv_event_get_target(e) != st->clock_box) return;
  // When opened very early, system time may still be unknown and the clock
  // initially has almost no width. Once NTP supplies time and its labels
  // grow, reapply the stored center so the text does not extend rightward
  // past the display edge.
  position_global_clock(st);
}

void rebuild_global_clock(ScreensaverState* st) {
  if (!st || !st->overlay) return;

  // The clock is an independent child tree. Synchronous deletion inside
  // this LVGL timer is safe and leaves the global overlay and its
  // click/popup lifecycle intact.
  if (st->clock_box) {
    lv_obj_delete(st->clock_box);
    st->clock_box = nullptr;
  }

  const ScreensaverConfigData& config = screensaverConfig.get();
  if (!config.show_time && !config.show_date && !config.show_weekday) return;

  ClockWidgetConfig widget_config;
  widget_config.show_time = config.show_time;
  widget_config.show_date = config.show_date;
  widget_config.show_weekday = config.show_weekday;
  widget_config.weekday_language = configManager.getConfig().language;
  widget_config.fill_parent = false;
  widget_config.text_shadow = config.clock_shadow;
  widget_config.time_font_size = config.time_font_size;
  widget_config.date_font_size = config.date_font_size;
  widget_config.time_alignment = config.time_alignment;
  widget_config.date_alignment = config.date_alignment;
  widget_config.time_format = clock_tile::resolve_time_format(
      config.time_format, configManager.getConfig().global_time_format,
      configManager.getConfig().language);
  widget_config.date_format = clock_tile::resolve_date_format(
      config.date_format, configManager.getConfig().global_date_format,
      configManager.getConfig().language);
  st->clock_box = create_clock_widget(st->overlay, widget_config);
  if (!st->clock_box) return;
  if (config.clock_fill) {
    // A card behind the lines keeps the clock readable on bright or busy
    // images; it grows the box, which stays centered on its position.
    lv_obj_set_style_bg_color(st->clock_box, lv_color_hex(config.clock_fill_color), 0);
    lv_obj_set_style_bg_opa(st->clock_box, config.clock_fill_opacity, 0);
    lv_obj_set_style_radius(st->clock_box, screensaver_clock_fill::radius(), 0);
    lv_obj_set_style_pad_hor(st->clock_box, screensaver_clock_fill::pad_x(), 0);
    lv_obj_set_style_pad_ver(st->clock_box, screensaver_clock_fill::pad_y(), 0);
  }
  lv_obj_add_event_cb(st->clock_box, on_global_clock_size_changed,
                      LV_EVENT_SIZE_CHANGED, st);
  lv_obj_update_layout(st->clock_box);
  position_global_clock(st);
}

// Shows a decoded picture in the overlay at once.
#if defined(HOMETILES_FROSTED_TILES)
// The slide blurred once at a quarter of its size for the see-through tiles;
// the copy is reused while the size stays, and kept for the same picture
// shown again (a slideshow of one picture, a slide whose successor failed,
// the cache's picture at the next opening). The preload makes it for the
// first opening. False: this picture has no copy.
bool blur_picture(const lv_image_dsc_t* picture) {
  const bool swapped = picture && picture->header.cf == LV_COLOR_FORMAT_RGB565_SWAPPED;
  if (!picture || !picture->data || (picture->header.cf != LV_COLOR_FORMAT_RGB565 && !swapped)) return false;
  const int w = picture->header.w;
  const int h = picture->header.h;
  const int sw = frosted_backdrop::shrunk(w);
  const int sh = frosted_backdrop::shrunk(h);
  const size_t bytes = frosted_backdrop::copy_bytes(sw, sh);
  // From LVGL's own pool, not the system PSRAM: the copy kept between the
  // slides' large pictures split the free PSRAM until a screenshot's 2 MB
  // no longer fitted (V2 b646: largest block 6015 -> 1983 KB).
  if (g_frosted.rgb && (g_frosted.w != sw || g_frosted.h != sh)) {
    lv_free(g_frosted.rgb);
    g_frosted = frosted_backdrop::Copy{};
  }
  if (!g_frosted.rgb) g_frosted.rgb = static_cast<uint8_t*>(lv_malloc(bytes));
  uint8_t* scratch = static_cast<uint8_t*>(lv_malloc(bytes));
  uint32_t* sums = static_cast<uint32_t*>(lv_malloc(static_cast<size_t>(sw) * 3 * sizeof(uint32_t)));
  if (!g_frosted.rgb || !scratch || !sums) {
    if (scratch) lv_free(scratch);
    if (sums) lv_free(sums);
    return false;
  }
  const uint32_t started = millis();
  frosted_backdrop::shrink_and_blur(reinterpret_cast<const uint16_t*>(picture->data), w, h,
                                    static_cast<int>(picture->header.stride / sizeof(uint16_t)), swapped,
                                    g_frosted, scratch, sums);
  lv_free(scratch);
  lv_free(sums);
  g_frosted_generation = g_cache_generation;
  ++g_backdrop.generation;  // the cards' kept values are stale
  Serial.printf("[Screensaver] Frosted backdrop %dx%d in %u ms\n", sw, sh,
                static_cast<unsigned>(millis() - started));
  return true;
}

bool blurred_already(const lv_image_dsc_t* picture) {
  return g_frosted.rgb && picture && picture == g_cache_dsc && g_frosted_generation == g_cache_generation;
}

void update_frosted_backdrop(ScreensaverState* st, const lv_image_dsc_t* picture) {
  g_backdrop.picture = st->image;
  // Opaque tiles show nothing of it (refresh_live_background_and_clock makes
  // it when that changes).
  if (screensaverConfig.get().tile_opacity >= LV_OPA_COVER) {
    g_backdrop.copy = frosted_backdrop::Copy{};
    return;
  }
  if (blurred_already(picture)) {
    // An opening that found its copy: the last overlay cleared the backdrop.
    if (g_backdrop.copy.rgb != g_frosted.rgb) {
      Serial.printf("[Screensaver] Frosted backdrop %dx%d kept\n", g_frosted.w, g_frosted.h);
    }
    g_backdrop.copy = g_frosted;
    return;
  }
  g_backdrop.copy = blur_picture(picture) ? g_frosted : frosted_backdrop::Copy{};
}

// The overlay goes and its cards with it. The blurred copy stays for the
// next opening (g_frosted); a screensaver opened meanwhile already shows its
// own picture and keeps the backdrop.
void detach_frosted_backdrop(const ScreensaverState* st) {
  if (g_backdrop.picture == st->image) g_backdrop = frosted_backdrop::Backdrop{};
}
#endif

#if defined(DEVICE_ESP32_S3_RGB_480)
// Every pixel of the hidden framebuffer, which still holds an older picture. The
// page is hidden under the screensaver and LVGL drops its invalidation
// (hidden_ui_frame.h): what the pixel shift leaves free then kept a line of the
// old picture at the edge (PR #206).
void redraw_whole_frame() {
#if defined(DEVICE_S3_LARGE_PANEL)
  hidden_ui_frame_redraw_all();
#else
  lv_obj_invalidate(lv_screen_active());
#endif
}
#endif

void present_picture(ScreensaverState* st, lv_image_dsc_t* dsc, const String& name,
                     bool cache_hit) {
  // Change the source internally without triggering a full-screen LVGL
  // redraw yet. On rotated P4 devices, LVGL first renders the complete
  // frame off-screen; only that frame is then passed to PPA.
  set_image_src_without_invalidation(st->image, dsc);
  lv_obj_remove_flag(st->image, LV_OBJ_FLAG_HIDDEN);
#if defined(HOMETILES_FROSTED_TILES)
  update_frosted_backdrop(st, dsc);
#endif
  // A new picture redraws the whole screen anyway: the clock and tiles take
  // their next pixel shift step in the same frame.
  if (pixel_shift_due(st, screensaver_pixel_shift::kMinIntervalMs)) {
    advance_pixel_shift(st);
  }

  // On rotated P4 devices, PPA must not initially write just the wallpaper
  // to the visible buffer: the clock and tiles would disappear until their
  // LVGL redraw, causing visible blinking. Instead, composite the entire
  // top layer off-screen and present the completed frame. On B4, write it
  // directly into the native DSI framebuffer without rotation.
  const uint32_t started = millis();
  bool preview_ok = false;
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  preview_ok = present_composited_screensaver_frame(st);
#endif
  Serial.printf("[Screensaver] Hardware-Preview %s (%s) in %u ms\n",
                preview_ok ? "OK" : "skipped",
                cache_hit ? "cache" : "decode",
                static_cast<unsigned>(millis() - started));
  if (!preview_ok) {
    // If the device-specific full-frame path is unavailable, LVGL continues
    // to draw the new image safely through its established path.
#if defined(DEVICE_ESP32_S3_RGB_480)
    const bool atomic_redraw =
        DeviceImpl::displayBeginAtomicFrame("screensaver");
#endif
    GuitionS3Diagnostics::beginSlideshowPresentation(
        name.c_str(), cache_hit, grid_layout::screen_w(),
        grid_layout::screen_h(), dsc->header.stride);
#if defined(DEVICE_ESP32_S3_RGB_480)
    // The inactive framebuffer deliberately isn't copied first: that large
    // PSRAM read/write burst can starve RGB EDMA. Invalidate the whole screen
    // so LVGL fully replaces it before the atomic swap instead.
    if (atomic_redraw) {
      redraw_whole_frame();
    } else {
      lv_obj_invalidate(st->image);
    }
#else
    lv_obj_invalidate(st->image);
#endif
  }
}

bool apply_wallpaper(ScreensaverState* st, int index, bool allow_fallback,
                     bool allow_disabled = false) {
  if (!st || !st->image) return false;
  ScreensaverWallpaperConfig wallpaper;
  bool from_config = false;
  const auto& config = screensaverConfig.get();
  if (config.use_wallpapers && index >= 0 &&
      static_cast<size_t>(index) < config.wallpapers.size()) {
    wallpaper = config.wallpapers[static_cast<size_t>(index)];
    from_config = (wallpaper.enabled || allow_disabled) &&
                  sd_wallpaper_file_exists(wallpaper.file_name);
  }
  if (!from_config && allow_fallback && config.use_wallpapers) {
    if (!find_first_sd_wallpaper(wallpaper)) return false;
    index = -1;
  } else if (!from_config) {
    return false;
  }

#if defined(DEVICE_ESP32_S3_RGB_480)
  const uint32_t retry_now_ms = millis();
  if (!allow_disabled && index >= 0 &&
      static_cast<size_t>(index) < g_wallpaper_retry_after_ms.size() &&
      g_wallpaper_retry_after_ms[index] != 0 &&
      static_cast<int32_t>(retry_now_ms -
                           g_wallpaper_retry_after_ms[index]) < 0) {
    Serial.printf(
        "[S3Diag/Slide] decode=skipped reason=cooldown file=%s retry_in_ms=%lu\n",
        wallpaper.file_name.c_str(),
        static_cast<unsigned long>(g_wallpaper_retry_after_ms[index] -
                                   retry_now_ms));
    return false;
  }
#endif

  const bool cache_hit = cache_holds(wallpaper);
  lv_image_dsc_t* dsc = get_or_decode_cached(
      wallpaper, grid_layout::screen_w(), grid_layout::screen_h(), st->image);
  if (!dsc) {
#if defined(DEVICE_ESP32_S3_RGB_480)
    if (index >= 0 && static_cast<size_t>(index) < kMaxScreensaverWallpapers) {
      if (g_wallpaper_retry_after_ms.size() <= static_cast<size_t>(index)) {
        g_wallpaper_retry_after_ms.resize(static_cast<size_t>(index) + 1, 0);
      }
      g_wallpaper_retry_after_ms[index] = millis() + kFailedWallpaperRetryMs;
    }
#endif
    return false;
  }
#if defined(DEVICE_ESP32_S3_RGB_480)
  if (index >= 0 && static_cast<size_t>(index) < g_wallpaper_retry_after_ms.size()) {
    g_wallpaper_retry_after_ms[index] = 0;
  }
#endif
  st->active_wallpaper = index;
  st->active_wallpaper_name = wallpaper.file_name;
  st->next_wallpaper_ms = millis() +
      static_cast<uint32_t>(screensaverConfig.get().duration_seconds) * 1000U;
  present_picture(st, dsc, wallpaper.file_name, cache_hit);
  return true;
}

// The Bridge's picture of the configured image or camera entity instead of
// the slideshow (ha_picture_source); false until one arrived, the overlay
// then stays black.
bool apply_ha_picture(ScreensaverState* st) {
  if (!st || !st->image) return false;
  // No slideshow: the timer never advances a slide.
  st->active_wallpaper = -1;
  ScreensaverWallpaperConfig source;
  const bridge_images::Picture* picture = nullptr;
  if (!ha_picture_source(source, picture)) {
    st->active_wallpaper_name = String();
    return false;
  }
  if (st->active_wallpaper_name == source.file_name && cache_holds(source) &&
      !lv_obj_has_flag(st->image, LV_OBJ_FLAG_HIDDEN)) {
    return true;  // Already shown.
  }
  const bool cache_hit = cache_holds(source);
  lv_image_dsc_t* dsc = get_or_decode_cached(
      source, grid_layout::screen_w(), grid_layout::screen_h(), st->image, picture);
  if (!dsc) {
    // Not decoded, mostly for want of PSRAM at this moment: again in a few
    // seconds, a bounded number of times per picture.
    if (picture) {
      if (g_ha_retry_name != source.file_name) {
        g_ha_retry_name = source.file_name;
        g_ha_retries_left = kHaPictureRetries;
      }
      if (g_ha_retries_left) {
        --g_ha_retries_left;
        g_ha_retry_at_ms = millis() + kHaPictureRetryMs;
        if (!g_ha_retry_at_ms) g_ha_retry_at_ms = 1;
        Serial.printf("[Screensaver] Picture not decoded; retry in %u s (%u left)\n",
                      static_cast<unsigned>(kHaPictureRetryMs / 1000U),
                      static_cast<unsigned>(g_ha_retries_left));
      }
    }
    return false;
  }
  g_ha_retry_at_ms = 0;
  st->active_wallpaper_name = source.file_name;
  present_picture(st, dsc, source.file_name, cache_hit);
  return true;
}

void reapply_slot_looks(ScreensaverState* st);

void refresh_slot_values(ScreensaverState* st) {
  if (!st) return;
  const TileGridConfig& grid = screensaverConfig.tileGrid();
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& tile = grid.tiles[i];
    // Rules follow their entity (own or other) like the tile states below.
    if (tile.icon_colors.length() && st->slot_objs[i]) {
      const String rule_entity = tile_icon_source::rule_entity(tile);
      if (rule_entity.length()) {
        String rule_payload;
        tile_icon_source::cached_payload(rule_entity, rule_payload);
        if (rule_payload != st->slot_rule_payloads[i]) {
          st->slot_rule_payloads[i] = rule_payload;
          tile_icon_source::refresh_card(st->slot_objs[i], tile);
        }
      }
    }
    if (tileTypeHasFixedIconColorOnly(tile.type)) continue;
    if (!tile.sensor_entity.length()) continue;
    String payload;
    if (!tiles_get_cached_entity_payload(tile.sensor_entity.c_str(), payload)) {
      payload = haBridgeConfig.findSensorInitialValue(tile.sensor_entity);
    }
    if (!payload.length()) continue;
    if (tile.type == TILE_SENSOR || tile.type == TILE_ENERGY) {
      String unit = tile.sensor_unit;
      if (!unit.length()) unit = haBridgeConfig.findSensorUnit(tile.sensor_entity);
      if (!unit.length() && tile.type == TILE_ENERGY) {
        unit = energy_find_cached_unit(tile.sensor_entity);
      }
      if (payload == st->slot_payloads[i] && unit == st->slot_units[i]) continue;
      st->slot_payloads[i] = payload;
      st->slot_units[i] = unit;
      queue_sensor_tile_update(GridType::SCREENSAVER, static_cast<uint8_t>(i),
                               payload.c_str(), unit.length() ? unit.c_str() : nullptr);
    } else if (tile.type == TILE_SWITCH) {
      if (payload == st->slot_payloads[i]) continue;
      st->slot_payloads[i] = payload;
      queue_switch_tile_update(GridType::SCREENSAVER, static_cast<uint8_t>(i),
                               payload.c_str());
    } else if (tile.type == TILE_MEDIA) {
      if (payload == st->slot_payloads[i]) continue;
      st->slot_payloads[i] = payload;
      queue_media_tile_update(GridType::SCREENSAVER, static_cast<uint8_t>(i),
                               payload.c_str());
    } else if (tile.type == TILE_COVER) {
      if (payload == st->slot_payloads[i]) continue;
      st->slot_payloads[i] = payload;
      queue_cover_tile_update(GridType::SCREENSAVER, static_cast<uint8_t>(i),
                              payload.c_str());
    } else if (tile.type == TILE_BINARY_SENSOR) {
      if (payload == st->slot_payloads[i]) continue;
      st->slot_payloads[i] = payload;
      queue_binary_sensor_tile_update(
          GridType::SCREENSAVER, static_cast<uint8_t>(i), payload.c_str());
    }
  }
  process_sensor_update_queue();
  process_switch_update_queue();
  process_cover_update_queue();
  process_binary_sensor_update_queue();
  process_media_update_queue();
  reapply_slot_looks(st);
}

// Per-tile look (screensaver_tile_look.h). The own text color lives in a
// state selector the tile types never write: their state updates keep
// setting the default color, and this one still wins on the marked labels.
constexpr lv_style_selector_t kLookTextColor = LV_PART_MAIN | LV_STATE_USER_4;

// MDI glyphs are 4-byte UTF-8 (U+F0000 and up, lead byte 0xF3): such a label
// is an icon, even where a type drew it without a disc.
bool is_icon_label(lv_obj_t* label) {
  if (tile_icon_disc::disc_of(label)) return true;
  const char* text = lv_label_get_text(label);
  return text && static_cast<uint8_t>(text[0]) == 0xF3;
}

void set_opa_if_changed(lv_obj_t* obj, lv_style_prop_t prop, lv_opa_t opa,
                        lv_style_selector_t selector) {
  lv_style_value_t current;
  if (lv_obj_get_local_style_prop(obj, prop, &current, selector) == LV_STYLE_RES_FOUND &&
      current.num == opa) {
    return;
  }
  lv_style_value_t value;
  value.num = opa;
  lv_obj_set_local_style_prop(obj, prop, value, selector);
}

// Walks the card once: hidden icons (and their discs) draw nothing, other
// labels take the own text color. Controls keep their glyph colors, which
// sit on their own fill. Only changes touch the styles, so the per-second
// pass after state updates redraws nothing.
void apply_look_to_children(lv_obj_t* obj, const Tile& tile, int depth) {
  if (!obj || depth > 6) return;
  const bool text_color = screensaver_tile_look::has_text_color(tile);
  const lv_color_t color = lv_color_hex(screensaver_tile_look::text_rgb(tile));
  const uint32_t count = lv_obj_get_child_count(obj);
  for (uint32_t i = 0; i < count; ++i) {
    lv_obj_t* child = lv_obj_get_child(obj, static_cast<int32_t>(i));
    if (!child || tile_icon_disc::is_control(child)) continue;
    if (tile_icon_disc::is_disc(child)) {
      if (!tile.ss_show_icon) set_opa_if_changed(child, LV_STYLE_OPA, LV_OPA_TRANSP, 0);
      continue;
    }
    if (lv_obj_check_type(child, &lv_label_class)) {
      if (is_icon_label(child)) {
        if (!tile.ss_show_icon) set_opa_if_changed(child, LV_STYLE_TEXT_OPA, LV_OPA_TRANSP, 0);
      } else if (text_color) {
        lv_style_value_t current;
        if (lv_obj_get_local_style_prop(child, LV_STYLE_TEXT_COLOR, &current, kLookTextColor) !=
                LV_STYLE_RES_FOUND ||
            !lv_color_eq(current.color, color)) {
          lv_obj_set_style_text_color(child, color, kLookTextColor);
        }
        if (!lv_obj_has_state(child, LV_STATE_USER_4)) lv_obj_add_state(child, LV_STATE_USER_4);
      }
    }
    apply_look_to_children(child, tile, depth + 1);
  }
}

// The fill, card color, icon and text color; the fill opacity is set by
// build_slot_tile. The caller refreshes circles and controls of a see-through
// card.
void apply_slot_look(lv_obj_t* card, const Tile& tile) {
  if (!card) return;
  if (screensaver_tile_look::has_card_color(tile)) {
    const uint32_t rgb = screensaver_tile_look::card_rgb(tile);
    lv_obj_set_style_bg_color(card, lv_color_hex(rgb), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(card, lv_color_hex(tone_color::pressed_card(rgb)),
                              LV_PART_MAIN | LV_STATE_PRESSED);
  }
  if (!tile.ss_fill) {
    lv_obj_set_style_bg_opa(card, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(card, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_PRESSED);
  }
  apply_look_to_children(card, tile, 0);
}

// Hidden icons and the own text color again after state updates: a type may
// create a label or show an icon label anew.
void reapply_slot_looks(ScreensaverState* st) {
  if (!st) return;
  const TileGridConfig& grid = screensaverConfig.tileGrid();
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& tile = grid.tiles[i];
    if (!st->slot_objs[i] || tile.type == TILE_EMPTY) continue;
    if (tile.ss_show_icon && !screensaver_tile_look::has_text_color(tile)) continue;
    apply_look_to_children(st->slot_objs[i], tile, 0);
  }
}

// Apply the global shadow option to existing screensaver tiles so a
// live save needs no grid rebuild. Fully transparent tiles retain no
// shadow, which would otherwise frame an invisible surface.
void apply_slot_card_shadow(lv_obj_t* card, bool enabled) {
  if (!card) return;
  const bool visible_bg =
      lv_obj_get_style_bg_opa(card, LV_PART_MAIN) != LV_OPA_TRANSP;
  if (enabled && visible_bg) {
    lv_obj_set_style_shadow_width(card, screensaver_tile_shadow::kWidth, 0);
    lv_obj_set_style_shadow_color(card, lv_color_hex(0x000000), 0);
    lv_obj_set_style_shadow_opa(card, screensaver_tile_shadow::kOpa, 0);
    lv_obj_set_style_shadow_spread(card, screensaver_tile_shadow::kSpread, 0);
  } else {
    lv_obj_set_style_shadow_width(card, 0, 0);
    lv_obj_set_style_shadow_opa(card, LV_OPA_TRANSP, 0);
  }
}

void apply_slot_tile_shadows(ScreensaverState* st) {
  if (!st || !st->slot_grid) return;
  const bool enabled = screensaverConfig.get().tile_shadow;
  const uint32_t count = lv_obj_get_child_count(st->slot_grid);
  for (uint32_t i = 0; i < count; ++i) {
    apply_slot_card_shadow(lv_obj_get_child(st->slot_grid, i), enabled);
  }
}

void apply_slot_tile_borders(ScreensaverState* st) {
  if (!st || !st->slot_grid) return;
  const bool enabled = screensaverConfig.get().tile_border;
  const TileGridConfig& grid = screensaverConfig.tileGrid();
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    lv_obj_t* card = st->slot_objs[i];
    if (!card) continue;
    // A tile without fill draws only its content: no outline either.
    ui_surface_style::apply_tile_border(card, enabled && grid.tiles[i].ss_fill);
  }
}

// One slot card as the screensaver shows it: see-through background, veiled
// circles and controls; the caller adds the global shadow and border.
lv_obj_t* build_slot_tile(ScreensaverState* st, size_t i, const Tile& tile) {
  lv_obj_t* tile_obj = render_tile(st->slot_grid, tile.col, tile.row, tile,
                                   static_cast<uint8_t>(i),
                                   GridType::SCREENSAVER, g_scene_callback);
  if (!tile_obj) return nullptr;
  st->slot_objs[i] = tile_obj;
  // The global fill opacity (ScreensaverConfigData), scaled by the tile's own
  // Opacity; text and icon stay fully visible, like on the clock card.
  const lv_opa_t opacity =
      screensaver_tile_look::fill_opacity(screensaverConfig.get().tile_opacity, tile);
  lv_obj_set_style_bg_opa(tile_obj, opacity,
                          LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_bg_opa(tile_obj, opacity,
                          LV_PART_MAIN | LV_STATE_PRESSED);
  // The tile's own look: fill, card color, icon and text color.
  apply_slot_look(tile_obj, tile);
  // Circles and controls of a see-through tile stay a veil over the
  // wallpaper (tone_color.h), those of an own card color follow it; the tile
  // was built opaque in the theme's card. A frosted card is marked glass
  // first: its circles and controls keep the opaque colors, also the ones
  // styled here (an off Switch's slider stayed a veil until the first press
  // restyled it, user 2026-11-02 b647).
  if (opacity < LV_OPA_COVER) {
#if defined(HOMETILES_FROSTED_TILES)
    // A tile without fill (Background None) draws no card, so no glass: the
    // glass paints every see-through card, also a fully transparent one.
    if (tile.ss_fill) frosted_backdrop::attach(tile_obj, &g_backdrop);
#endif
    tile_icon_disc::refresh_fills(tile_obj);
    tile_icon_source::refresh_controls(tile_obj);
  } else if (!tile.ss_fill || screensaver_tile_look::has_card_color(tile)) {
    tile_icon_disc::refresh_fills(tile_obj);
    tile_icon_source::refresh_controls(tile_obj);
  }
  lv_obj_remove_flag(tile_obj, LV_OBJ_FLAG_EVENT_BUBBLE);
  return tile_obj;
}

void remember_shown_grid(ScreensaverState* st) {
  if (!st->shown_grid) st->shown_grid = new (std::nothrow) TileGridConfig();
  if (!st->shown_grid) return;
  // As the active layout shows them (screensaver_places.h).
  *st->shown_grid = screensaverConfig.tileGrid();
  screensaver_places::overlay(*st->shown_grid);
  st->built_opacity = screensaverConfig.get().tile_opacity;
}

void rebuild_slot_grid(ScreensaverState* st) {
  if (!st || !st->overlay) return;

  reset_sensor_widgets(GridType::SCREENSAVER);
  reset_switch_widgets(GridType::SCREENSAVER);
  reset_cover_widgets(GridType::SCREENSAVER);
  reset_binary_sensor_widgets(GridType::SCREENSAVER);
  reset_media_widgets(GridType::SCREENSAVER);
  if (st->slot_grid) {
    // Keep the transparent full-screen container. Deleting it would invalidate
    // the entire underlying image and could redraw the wallpaper through the
    // slow LVGL path. Cleaning it marks only the old tile regions dirty.
    lv_obj_clean(st->slot_grid);
  }
  for (String& payload : st->slot_payloads) payload = String();
  for (lv_obj_t*& obj : st->slot_objs) obj = nullptr;
  for (String& payload : st->slot_rule_payloads) payload = String();

  // Use exactly the normal tile system's tracks, gaps and outer padding.
  // The prepared full-frame image fills the screen, its corners concentric
  // with the tiles one grid gap inside.
  // The shown grid (grid_layout.h): with the head bar its larger cells, an
  // upright layout's half row as a last track half a cell high.
  static lv_coord_t col_dsc[GRID_SPACE_COLS + 1];
  static lv_coord_t row_dsc[GRID_SPACE_ROWS + 1];
  static bool grid_dsc_ready = false;
  if (!grid_dsc_ready) {
    for (uint8_t i = 0; i < GRID_SHOWN_COLS; ++i) col_dsc[i] = GRID_CELL_W;
    col_dsc[GRID_SHOWN_COLS] = LV_GRID_TEMPLATE_LAST;
    for (uint8_t i = 0; i < GRID_SHOWN_ROWS; ++i) row_dsc[i] = GRID_CELL_H;
    uint8_t rows = GRID_SHOWN_ROWS;
    if (grid_layout::shown().half_row) {
      row_dsc[rows++] = tile_geometry::extent(GRID_SHOWN_ROWS, 0.5f, GRID_CELL_H, GRID_GAP);
    }
    row_dsc[rows] = LV_GRID_TEMPLATE_LAST;
    grid_dsc_ready = true;
  }

  if (!st->slot_grid) {
    st->slot_grid = lv_obj_create(st->overlay);
    lv_obj_set_size(st->slot_grid, grid_layout::screen_w(), grid_layout::screen_h());
    lv_obj_set_pos(st->slot_grid, g_shift.dx, g_shift.dy);
    lv_obj_set_style_bg_opa(st->slot_grid, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(st->slot_grid, 0, 0);
    // Same margins as the tile grid, so screensaver tiles sit where tiles do.
    lv_obj_set_style_pad_left(st->slot_grid, GRID_PAD_LEFT, 0);
    lv_obj_set_style_pad_right(st->slot_grid, GRID_PAD_RIGHT, 0);
    lv_obj_set_style_pad_top(st->slot_grid, GRID_PAD_TOP, 0);
    lv_obj_set_style_pad_bottom(st->slot_grid, GRID_PAD_BOTTOM, 0);
    lv_obj_set_style_pad_column(st->slot_grid, GRID_GAP, 0);
    lv_obj_set_style_pad_row(st->slot_grid, GRID_GAP, 0);
    lv_obj_set_layout(st->slot_grid, LV_LAYOUT_GRID);
    lv_obj_set_grid_dsc_array(st->slot_grid, col_dsc, row_dsc);
    lv_obj_remove_flag(st->slot_grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(st->slot_grid, LV_OBJ_FLAG_CLICKABLE);
    // Shifted by the pixel shift, the grid's edge lies a few pixels inside
    // the screen: card shadows reach past it and are clipped by the overlay
    // (the screen edge) as before, not by the grid.
    lv_obj_add_flag(st->slot_grid, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
  }
  // Its tiles and the popups they open draw on the screensaver's own design
  // (user 2026-10-11: Dark or Light; Automatic the panel's theme) with the
  // pages' rules of that design (tile_screen.h, user 2026-11-02).
  const uint8_t design = screensaverConfig.get().theme;
  tile_screen::set(st->slot_grid, design <= 1 ? static_cast<int8_t>(design) : -1);

  // The active layout's places (screensaver_places.h): a bar layout's own,
  // two rows at the bottom of its grid (three upright); a tile without one
  // is left out.
  remember_shown_grid(st);
  if (st->shown_grid) {
    const TileGridConfig& shown = *st->shown_grid;
    for (size_t i = 0; i < TILES_PER_GRID; ++i) {
      const Tile& tile = shown.tiles[i];
      if (tile.type == TILE_EMPTY || tile.layout_hidden) continue;
      build_slot_tile(st, i, tile);
    }
  }

  apply_slot_tile_shadows(st);
  apply_slot_tile_borders(st);

  // Match the Web preview: tiles at z=2, freely positioned clock at z=3.
  if (st->clock_box) lv_obj_move_foreground(st->clock_box);
}

// A Web Admin edit changes one or a few tiles: only changed, moved, new or
// removed slots are built again. Rebuilding every card and redrawing all of
// them with their shadows over the wallpaper made each screensaver edit slow
// (user 2026-10-02), as on the Home grid before b187. False, with nothing
// changed, when the shown grid is unknown; the caller then rebuilds.
// A tile showing Home Assistant's icon for its entity (no icon of its own).
bool follows_entity_icon(const Tile& tile) {
  return tileTypeRefreshesEntityIcon(static_cast<TileType>(tile.type)) && !isMdiIconDisabled(tile.icon_name) &&
         !normalizeMdiIconName(tile.icon_name).length();
}

// Rebuilds the changed slots; with icons_changed also every tile with the
// automatic icon, like the pages do (tiles_refresh_icons_for_grid): a
// screensaver opened before Home Assistant's icons arrived (right after a
// start) showed those tiles without icon and circle (user 2026-10-31).
bool update_slot_grid(ScreensaverState* st, bool icons_changed = false) {
  if (!st || !st->slot_grid || !st->shown_grid) return false;
  uint32_t cards = 0;
  for (lv_obj_t* obj : st->slot_objs) {
    if (obj) ++cards;
  }
  // Only the slot cards live in the grid.
  if (cards != lv_obj_get_child_count(st->slot_grid)) return false;

  const uint32_t started_ms = millis();
  // Both as the active layout shows them (screensaver_places.h).
  std::unique_ptr<TileGridConfig> next_storage(new (std::nothrow) TileGridConfig(screensaverConfig.tileGrid()));
  if (!next_storage) return false;
  screensaver_places::overlay(*next_storage);
  const TileGridConfig& next = *next_storage;
  const TileGridConfig& shown = *st->shown_grid;
  auto visible = [](const Tile& tile) { return tile.type != TILE_EMPTY && !tile.layout_hidden; };
  const bool shadows = screensaverConfig.get().tile_shadow;
  const bool borders = screensaverConfig.get().tile_border;
  unsigned rebuilt = 0;
  uint32_t position = 0;
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& before = shown.tiles[i];
    const Tile& after = next.tiles[i];
    if (!visible(before) && !visible(after)) continue;
    if (visible(after) && st->slot_objs[i] &&
        tileContentEquals(before, after) && before.col == after.col &&
        before.row == after.row && !(icons_changed && follows_entity_icon(after))) {
      ++position;
      continue;
    }
    // Deleting a card marks its old area, shadow included, for the redraw.
    if (st->slot_objs[i]) lv_obj_delete(st->slot_objs[i]);
    st->slot_objs[i] = nullptr;
    const uint8_t slot = static_cast<uint8_t>(i);
    reset_sensor_widget(GridType::SCREENSAVER, slot);
    reset_switch_widget(GridType::SCREENSAVER, slot);
    reset_cover_widget(GridType::SCREENSAVER, slot);
    reset_binary_sensor_widget(GridType::SCREENSAVER, slot);
    reset_media_widget(GridType::SCREENSAVER, slot);
    st->slot_payloads[i] = String();
    st->slot_units[i] = String();
    st->slot_rule_payloads[i] = String();
    ++rebuilt;
    if (!visible(after)) continue;
    lv_obj_t* card = build_slot_tile(st, i, after);
    if (!card) continue;
    apply_slot_card_shadow(card, shadows);
    ui_surface_style::apply_tile_border(card, borders && after.ss_fill);
    // Slot order, as after a full rebuild: a later card's shadow lies over
    // its neighbours. lv_obj_move_to_index invalidates the parent, here the
    // full-screen grid: one edit redrew the whole screen with the wallpaper,
    // clock and every shadow (b196 log: 1.08 M pixels, 730 ms). Only the card
    // is drawn again.
    lv_display_t* display = lv_obj_get_display(card);
    const bool invalidation = display && lv_display_is_invalidation_enabled(display);
    if (invalidation) lv_display_enable_invalidation(display, false);
    lv_obj_move_to_index(card, static_cast<int32_t>(position++));
    if (invalidation) {
      lv_display_enable_invalidation(display, true);
      lv_obj_invalidate(card);
    }
  }
  remember_shown_grid(st);
  if (rebuilt) refresh_slot_values(st);
  Serial.printf("[Screensaver] Tiles updated: %u rebuilt in %lu ms\n", rebuilt,
                static_cast<unsigned long>(millis() - started_ms));
  return true;
}

int find_config_wallpaper(const String& name, bool enabled_only) {
  if (!name.length()) return -1;
  const auto& wallpapers = screensaverConfig.get().wallpapers;
  for (size_t i = 0; i < wallpapers.size(); ++i) {
    if (wallpapers[i].file_name == name &&
        (!enabled_only || wallpapers[i].enabled)) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

void clear_live_wallpaper(ScreensaverState* st) {
  if (!st || !st->image) return;
  lv_image_set_src(st->image, nullptr);
  lv_obj_add_flag(st->image, LV_OBJ_FLAG_HIDDEN);
  st->active_wallpaper = -1;
  st->active_wallpaper_name = String();
  st->next_wallpaper_ms = 0;
  // The previous PPA frame resides directly in the panel buffer. Invalidate
  // the entire overlay so LVGL immediately covers it in black and redraws
  // the clock/tiles in the same frame.
  lv_obj_invalidate(st->overlay);
}

void refresh_live_background_and_clock(ScreensaverState* st,
                                       const String& preview_wallpaper) {
  if (!st) return;
  rebuild_global_clock(st);
  // A new tile opacity rebuilds the cards: their circles and controls are a
  // veil only on see-through cards (build_slot_tile).
  if (st->built_opacity != screensaverConfig.get().tile_opacity) {
#if defined(HOMETILES_FROSTED_TILES)
    if (!lv_obj_has_flag(st->image, LV_OBJ_FLAG_HIDDEN)) update_frosted_backdrop(st, g_cache_dsc);
#endif
    rebuild_slot_grid(st);
    refresh_slot_values(st);
  }
  apply_slot_tile_shadows(st);
  apply_slot_tile_borders(st);

  const ScreensaverConfigData& config = screensaverConfig.get();
  if (!config.use_wallpapers) {
    clear_live_wallpaper(st);
    return;
  }
  if (screensaver_uses_ha_picture(config)) {
    if (!apply_ha_picture(st)) clear_live_wallpaper(st);
    if (st->clock_box) lv_obj_move_foreground(st->clock_box);
    return;
  }

  bool allow_disabled = false;
  int desired = -1;
  if (preview_wallpaper.length()) {
    desired = find_config_wallpaper(preview_wallpaper, false);
    allow_disabled = desired >= 0;
  }
  if (desired < 0) {
    desired = find_config_wallpaper(st->active_wallpaper_name, true);
  }
  if (desired < 0) desired = first_enabled_wallpaper();

  if (desired >= 0 && static_cast<size_t>(desired) < config.wallpapers.size()) {
    const ScreensaverWallpaperConfig& wallpaper =
        config.wallpapers[static_cast<size_t>(desired)];
    const bool same_pixels = st->active_wallpaper_name == wallpaper.file_name &&
                             g_cache_dsc && g_cache_name == wallpaper.file_name &&
                             g_cache_w == grid_layout::screen_w() &&
                             g_cache_h == grid_layout::screen_h() &&
                             g_cache_focus_x == wallpaper.focus_x &&
                             g_cache_focus_y == wallpaper.focus_y &&
                             g_cache_zoom == wallpaper.zoom && g_cache_radius == image_radius() &&
                             !lv_obj_has_flag(st->image, LV_OBJ_FLAG_HIDDEN);
    if (same_pixels) {
      // Clock settings and slide duration may change live without rewriting
      // the unchanged image across the entire screen through PPA.
      st->active_wallpaper = desired;
      st->next_wallpaper_ms = millis() +
          static_cast<uint32_t>(config.duration_seconds) * 1000U;
    } else {
      apply_wallpaper(st, desired, false, allow_disabled);
    }
  } else {
    apply_wallpaper(st, -1, true);
  }

  if (st->clock_box) lv_obj_move_foreground(st->clock_box);
}

void global_screensaver_timer_cb(lv_timer_t* timer) {
  ScreensaverState* st = static_cast<ScreensaverState*>(lv_timer_get_user_data(timer));
  if (!st || st != g_state) return;
#if defined(HOMETILES_FROSTED_TILES)
  // The frosted cards' own time since the last log, only when they drew; the
  // timer also runs early for a tile's new state.
  frosted_backdrop::Stats& frosted = frosted_backdrop::g_stats;
  if (frosted.draws && static_cast<uint32_t>(millis() - g_frosted_logged_ms) >= 1000U) {
    g_frosted_logged_ms = millis();
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
    // The measurement only in test builds; a release keeps its log quiet.
    Serial.printf("[Frosted] %u card draws: band wait %u.%u ms, drawn %u.%u ms (%u computed in %u.%u ms)\n",
                  static_cast<unsigned>(frosted.draws), static_cast<unsigned>(frosted.wait_us / 1000),
                  static_cast<unsigned>(frosted.wait_us / 100 % 10), static_cast<unsigned>(frosted.draw_us / 1000),
                  static_cast<unsigned>(frosted.draw_us / 100 % 10), static_cast<unsigned>(frosted.fills),
                  static_cast<unsigned>(frosted.fill_us / 1000), static_cast<unsigned>(frosted.fill_us / 100 % 10));
#endif
    frosted = frosted_backdrop::Stats{};
  }
#endif
  if (g_live_config_refresh_requested) {
    g_live_config_refresh_requested = false;
    String preview = g_live_preview_wallpaper;
    g_live_preview_wallpaper = String();
    refresh_live_background_and_clock(st, preview);
    Serial.println("[Screensaver] Image/clock updated live");
  }
  if (g_live_grid_refresh_requested) {
    g_live_grid_refresh_requested = false;
    rebuild_slot_grid(st);
    refresh_slot_values(st);
    Serial.println("[Screensaver] Tiles updated live");
  }
  if (g_live_icon_refresh_requested) {
    g_live_icon_refresh_requested = false;
    if (!update_slot_grid(st, true)) {
      rebuild_slot_grid(st);
      refresh_slot_values(st);
    }
  }
  const uint32_t now = millis();
  if (g_slot_values_changed || static_cast<int32_t>(now - st->next_slot_refresh_ms) >= 0) {
    g_slot_values_changed = false;
    refresh_slot_values(st);
    st->next_slot_refresh_ms = now + 1000U;
  }
  // A popup opened from a screensaver tile pauses the slides, the pixel
  // shift and new Home Assistant pictures (user 2026-10-31): no full-screen
  // frame is composed under it. Its values above keep updating; after it
  // closes they stay paused as after any touch (quiet_before_frame_ms).
  if (popup_shell_over_screensaver()) return;
  const auto& config = screensaverConfig.get();
  const uint32_t since_activity =
      static_cast<uint32_t>(now - displayManager.getLastActivityTime());
  const uint32_t quiet_ms = quiet_before_frame_ms();
  if (g_ha_retry_at_ms && static_cast<int32_t>(now - g_ha_retry_at_ms) >= 0) {
    g_ha_retry_at_ms = 0;
    g_ha_picture_arrived = true;
  }
  if (g_ha_picture_arrived) {
    // Like a slide change: paused while the screen is being used.
    if (since_activity >= quiet_ms) {
      g_ha_picture_arrived = false;
      if (config.use_wallpapers && screensaver_uses_ha_picture(config)) {
        apply_ha_picture(st);
      }
    }
  }
  // Without a new picture for a while (black background, a long slide
  // duration, a picture that does not change) the clock and tiles still move
  // on, once the screen is left alone.
  // A slide due in this tick takes the step itself (present_picture).
  const bool slide_due = config.use_wallpapers && st->active_wallpaper >= 0 &&
                         static_cast<int32_t>(now - st->next_wallpaper_ms) >= 0;
  if (!slide_due && pixel_shift_due(st, screensaver_pixel_shift::kMaxIntervalMs) &&
      since_activity >= quiet_ms) {
    // Moving the full-screen tile grid invalidates the whole screen: present
    // it as one frame like a slide change, never as visible bands.
#if defined(DEVICE_ESP32_S3_RGB_480)
    const bool atomic_redraw = DeviceImpl::displayBeginAtomicFrame("screensaver-shift");
#endif
    advance_pixel_shift(st);
#if defined(CONFIG_IDF_TARGET_ESP32P4)
    present_composited_screensaver_frame(st);
#elif defined(DEVICE_ESP32_S3_RGB_480)
    if (atomic_redraw) redraw_whole_frame();
#endif
  }
  if (config.use_wallpapers && st->active_wallpaper >= 0 &&
      static_cast<int32_t>(now - st->next_wallpaper_ms) >= 0) {
    if (since_activity < quiet_ms) {
      st->next_wallpaper_ms = now + (quiet_ms - since_activity);
      return;
    }
    const int next = next_enabled_wallpaper(st->active_wallpaper);
    if (next >= 0 && next != st->active_wallpaper) {
      if (!apply_wallpaper(st, next, false)) {
        // For a deleted or corrupt file, advance the slideshow pointer anyway
        // and retry the following image at a limited rate. Keep the current
        // image visible in the meantime.
        st->active_wallpaper = next;
        st->next_wallpaper_ms = now + 3000U;
      }
    } else {
      st->next_wallpaper_ms = now + 1000U;
    }
  }
}

// The page under the screensaver, hidden while the screensaver covers it.
// LVGL draws the active screen under every area it refreshes on the top
// layer (lv_refr.c refr_area_part: the screen from its top object, then the
// whole top layer), so each value change, press and popup on the
// screensaver also drew the page's tiles under it: 214 ms under a popup
// against 36 ms on a page (user log b637, PopupDraw under=).
lv_obj_t* g_hidden_page = nullptr;

void hidden_page_deleted(lv_event_t*) { g_hidden_page = nullptr; }

// Without redrawing: the screensaver covers the page either way, and
// closing it draws the whole screen.
void hide_page_under_screensaver(bool hide) {
  lv_obj_t* page = hide ? lv_screen_active() : g_hidden_page;
  if (!page || (hide && g_hidden_page)) return;
  lv_display_t* display = lv_obj_get_display(page);
  const bool invalidation = display && lv_display_is_invalidation_enabled(display);
  if (invalidation) lv_display_enable_invalidation(display, false);
  if (hide) {
    lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(page, hidden_page_deleted, LV_EVENT_DELETE, nullptr);
    g_hidden_page = page;
  } else {
    lv_obj_remove_event_cb(page, hidden_page_deleted);
    lv_obj_remove_flag(page, LV_OBJ_FLAG_HIDDEN);
    g_hidden_page = nullptr;
  }
  if (invalidation) lv_display_enable_invalidation(display, true);
}

// A popup over the screensaver lies on LVGL's top layer, which LVGL draws
// from its root in every band (lv_refr.c refr_area_part), not from the
// topmost object covering the band as on a screen. Every band under the
// opaque card drew the black ground, the wallpaper and the tiles first (user
// log b638: under=127-136 ms per opening against 36 ms on a page, up to
// 65 ms per frame for a pressed 84x84 button). Where the popup covers the
// band, the overlay draws nothing: an empty clip leaves its background
// without pixels and lv_obj_redraw skips its children; LVGL restores the
// clip after the overlay.
void skip_under_popup(lv_event_t* e) {
  lv_layer_t* layer = lv_event_get_layer(e);
  if (!layer || !popup_shell_covers_over_screensaver(layer->_clip_area)) return;
  layer->_clip_area.x2 = layer->_clip_area.x1 - 1;
}

void on_global_screensaver_clicked(lv_event_t* e) {
  if (g_state && lv_event_get_target(e) == g_state->overlay) {
    hide_image_screensaver();
  }
}

void on_global_overlay_delete(lv_event_t* e) {
  ScreensaverState* st = static_cast<ScreensaverState*>(lv_event_get_user_data(e));
  if (!st) return;
  // The overlay is deleted with lv_obj_delete_async(), so its state must
  // survive until the actual LV_EVENT_DELETE. Deleting it earlier makes
  // the later event access freed memory (0xbaad5678). If LVGL removed the
  // overlay itself, also clear global state and widget references here.
  if (g_state == st) {
    reset_sensor_widgets(GridType::SCREENSAVER);
    reset_switch_widgets(GridType::SCREENSAVER);
    reset_cover_widgets(GridType::SCREENSAVER);
    reset_binary_sensor_widgets(GridType::SCREENSAVER);
    reset_media_widgets(GridType::SCREENSAVER);
    g_state = nullptr;
    popup_shell_screensaver_open(false);
    hide_page_under_screensaver(false);
    restore_configured_display_brightness();
  }
  if (st->timer) lv_timer_delete(st->timer);
  // The spare picture slot (and with it the composite frame) goes; a
  // screensaver opened meanwhile keeps its own.
  if (!g_state) release_spare_slot();
#if defined(HOMETILES_FROSTED_TILES)
  detach_frosted_backdrop(st);
#endif
  delete st;
}

// The preloaded picture's blurred copy for the first opening: made on the tap
// it took a third of the time until the screensaver was there (V2 b41: 183 of
// 606 ms). A turn of its own, so the loop does not stand still for both.
void preload_blur_timer_cb(lv_timer_t*) {
#if defined(HOMETILES_FROSTED_TILES)
  if (!g_state && screensaverConfig.get().tile_opacity < LV_OPA_COVER && !blurred_already(g_cache_dsc)) {
    blur_picture(g_cache_dsc);
  }
#endif
}

void blur_after_preload() {
  lv_timer_t* timer = lv_timer_create(preload_blur_timer_cb, 500, nullptr);
  if (timer) lv_timer_set_repeat_count(timer, 1);
}

void global_preload_timer_cb(lv_timer_t*) {
  g_preload_timer = nullptr;
  if (g_state) return;
  if (g_preload_ha_picture) {
    g_preload_ha_picture = false;
    ScreensaverWallpaperConfig source;
    const bridge_images::Picture* picture = nullptr;
    if (screensaver_uses_ha_picture(screensaverConfig.get()) &&
        ha_picture_source(source, picture) && picture) {
      get_or_decode_cached(source, grid_layout::screen_w(), grid_layout::screen_h(),
                           nullptr, picture);
      blur_after_preload();
    }
    return;
  }
  if (!g_preload_wallpaper.file_name.length()) return;
  get_or_decode_cached(g_preload_wallpaper,
                       grid_layout::screen_w(), grid_layout::screen_h());
  blur_after_preload();
}

void schedule_preload(uint32_t delay_ms) {
  if (g_preload_timer) lv_timer_delete(g_preload_timer);
  g_preload_timer = lv_timer_create(global_preload_timer_cb, delay_ms, nullptr);
  if (g_preload_timer) lv_timer_set_repeat_count(g_preload_timer, 1);
}

// A camera's still is subscribed only while the screensaver shows it on an
// awake display: the Bridge loads a new one every 10 s for a subscribed
// camera. Runs every loop pass, awake or asleep.
void sync_live_picture() {
  const ScreensaverConfigData& config = screensaverConfig.get();
  const bool live = g_state && !powerManager.isInSleep() && config.use_wallpapers &&
                    screensaver_uses_ha_picture(config) &&
                    config.picture_entity.startsWith("camera.");
  const char* entity = live ? config.picture_entity.c_str() : "";
  const uint8_t fit = live ? config.picture_fit : 0;
  const uint8_t every = live ? config.picture_every : 0;
  if (g_live_picture_entity == entity && g_live_picture_fit == fit &&
      g_live_picture_every == every) {
    return;
  }
  g_live_picture_entity = entity;
  g_live_picture_fit = fit;
  g_live_picture_every = every;
  mqttSetLivePicture(entity, fit, every);
}

}  // namespace

uint16_t* image_screensaver_decode_software(const uint8_t* data, size_t len, bool native,
                                            uint16_t& out_w, uint16_t& out_h) {
  if (!data || len < 2) return nullptr;
  uint16_t* pixels = sw_decode_jpeg(data, len, out_w, out_h);
  for (uint32_t y = 0; pixels && native && y < out_h; ++y) {
    wallpaper_cover::swap_row(pixels + static_cast<size_t>(y) * out_w, out_w);
  }
  return pixels;
}

uint16_t* image_screensaver_decode_picture(const uint8_t* data, size_t len, uint16_t want_w,
                                           uint16_t want_h, uint16_t& out_w, uint16_t& out_h) {
  if (!data || len < 2) return nullptr;
  // Decoded beside the display when it came (bridge_images.h).
  if (uint16_t* ready = bridge_images::takePixels(data, true, out_w, out_h)) return ready;
  uint16_t* pixels = nullptr;
  bool native = false;
#if defined(CONFIG_IDF_TARGET_ESP32P4) && SOC_JPEG_DECODE_SUPPORTED
  // Asked for the picture's own size, the hardware writes native order.
  pixels = hw_decode_jpeg(data, len, out_w, out_h, native, want_w, want_h);
  if (pixels && !native) {
    for (uint32_t y = 0; y < out_h; ++y) {
      wallpaper_cover::swap_row(pixels + static_cast<size_t>(y) * out_w, out_w);
    }
  }
#endif
  return pixels ? pixels : image_screensaver_decode_software(data, len, true, out_w, out_h);
}

void preload_image_screensaver() {
  if (!screensaverConfig.get().use_wallpapers) return;
  if (screensaver_uses_ha_picture(screensaverConfig.get())) {
    g_preload_ha_picture = true;
    g_preload_wallpaper = ScreensaverWallpaperConfig{};
    schedule_preload(4000);
    return;
  }
  g_preload_ha_picture = false;
  ScreensaverWallpaperConfig wallpaper;
  const int index = first_enabled_wallpaper();
  if (index >= 0) wallpaper = screensaverConfig.get().wallpapers[index];
  else if (!find_first_sd_wallpaper(wallpaper)) return;
  g_preload_wallpaper = wallpaper;
  schedule_preload(4000);
}

void show_image_screensaver() {
  // Do not build another screensaver while one is already visible. The old
  // overlay is deleted asynchronously; creating a second state during its
  // teardown is unnecessary and obscures widget/cache lifetimes.
  if (g_state || powerManager.isInSleep()) return;
  // Its frosted cards and clock paint straight into the band under them.
  frame_list::set_blocked(is_image_screensaver_visible);
  uiManager.lockProtectedAccess();
  const uint32_t started_ms = millis();
  Serial.printf("[Screensaver] Setup starting | idle=%u ms | dim=%u%%\n",
                static_cast<unsigned>(
                    started_ms - displayManager.getLastActivityTime()),
                static_cast<unsigned>(
                    configManager.getConfig().screensaver_brightness_pct));
  ScreensaverState* st = new ScreensaverState();
  if (!st) return;
  // Covers the UI from the overlay's creation on, before g_state is set after
  // the ~0.5 s setup: the camera pill leaves as soon as the overlay appears.
  g_opening = true;
  // A popup opened from one of its tiles lies above its overlay.
  popup_shell_screensaver_open(true);

#if defined(DEVICE_ESP32_S3_RGB_480)
  // Everything created below becomes visible in one completed RGB frame.
  // Arming this before building the overlay also covers the no-wallpaper and
  // decode-failure paths, which otherwise expose LVGL's partial render bands.
  const bool atomic_show =
      DeviceImpl::displayBeginAtomicFrame("screensaver-show");
#endif

  st->overlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(st->overlay, grid_layout::screen_w(), grid_layout::screen_h());
  lv_obj_set_pos(st->overlay, 0, 0);
  lv_obj_set_style_bg_color(st->overlay, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(st->overlay, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(st->overlay, 0, 0);
  lv_obj_set_style_pad_all(st->overlay, 0, 0);
  // Square corners: the default theme's card radius left the overlay not
  // covering the screen, so LVGL drew every frame from the screen below and
  // the composite could not take the wallpaper by one copy (V2 b306).
  lv_obj_set_style_radius(st->overlay, 0, 0);
  lv_obj_remove_flag(st->overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(st->overlay, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(st->overlay, on_global_screensaver_clicked,
                      LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(st->overlay, on_global_overlay_delete,
                      LV_EVENT_DELETE, st);
  lv_obj_add_event_cb(st->overlay, skip_under_popup, LV_EVENT_DRAW_MAIN_BEGIN, nullptr);

  st->image = lv_image_create(st->overlay);
  lv_obj_set_pos(st->image, 0, 0);
  // Every opening starts one orbit step further (before the clock and tiles
  // are built, so nothing is drawn twice).
  advance_pixel_shift(st);
  lv_obj_remove_flag(st->image, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(st->image, LV_OBJ_FLAG_HIDDEN);

  rebuild_global_clock(st);
  rebuild_slot_grid(st);

  g_state = st;
  g_opening = false;
  g_live_config_refresh_requested = false;
  g_live_grid_refresh_requested = false;
  g_live_icon_refresh_requested = false;
  g_live_preview_wallpaper = String();
  g_ha_picture_arrived = false;
  // Apply known entity values to newly created widgets before the first
  // complete PPA frame. Otherwise that first visible frame contains "--"
  // and is corrected only later.
  refresh_slot_values(st);
  const ScreensaverConfigData& config = screensaverConfig.get();
  bool wallpaper_visible = false;
  if (config.use_wallpapers && screensaver_uses_ha_picture(config)) {
    wallpaper_visible = apply_ha_picture(st);
  } else {
    wallpaper_visible = apply_wallpaper(st, first_enabled_wallpaper(), true);
  }
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  // The wallpaper path already presents the complete overlay through the
  // fast full-frame path. Do the same for the black fallback so a missing SD
  // card never leaves the first clock/tile frame to a slower banded redraw.
  if (!wallpaper_visible) present_composited_screensaver_frame(st);
#endif
  st->next_slot_refresh_ms = millis() + 1000U;
  st->timer = lv_timer_create(global_screensaver_timer_cb, 1000, st);
  apply_configured_screensaver_brightness();
#if defined(DEVICE_ESP32_S3_RGB_480)
  if (atomic_show) lv_obj_invalidate(lv_screen_active());
#endif
  hide_page_under_screensaver(true);
  Serial.printf("[Screensaver] Visible after %u ms\n",
                static_cast<unsigned>(millis() - started_ms));
}

void hide_image_screensaver() {
  ScreensaverState* st = g_state;
  if (!st) return;
#if defined(DEVICE_ESP32_S3_RGB_480)
  DeviceImpl::displayBeginAtomicFrame("screensaver-exit");
#endif
  g_state = nullptr;
  g_live_config_refresh_requested = false;
  g_live_grid_refresh_requested = false;
  g_live_icon_refresh_requested = false;
  g_live_preview_wallpaper = String();
  g_ha_picture_arrived = false;
  g_ha_retry_at_ms = 0;
  popup_shell_screensaver_open(false);
  reset_sensor_widgets(GridType::SCREENSAVER);
  reset_switch_widgets(GridType::SCREENSAVER);
  reset_cover_widgets(GridType::SCREENSAVER);
  reset_binary_sensor_widgets(GridType::SCREENSAVER);
  reset_media_widgets(GridType::SCREENSAVER);
  if (st->timer) {
    lv_timer_delete(st->timer);
    st->timer = nullptr;
  }
  if (st->image) lv_image_set_src(st->image, nullptr);
  // Closed, only the shown picture's slot stays (PictureSlot).
  release_spare_slot();
  hide_page_under_screensaver(false);
  if (st->overlay) {
    lv_obj_add_flag(st->overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_delete_async(st->overlay);
    // Draw the normal UI completely while the backlight is still at the
    // screensaver level. On the S3 this also completes the armed atomic swap.
    // Only then raise the backlight, so the last screensaver frame never
    // flashes at normal brightness during the transition.
    lv_obj_invalidate(lv_screen_active());
    if (lv_display_t* display = lv_display_get_default()) {
      lv_refr_now(display);
    }
  } else {
    delete st;
  }
  restore_configured_display_brightness();
}

bool is_image_screensaver_visible() {
  return g_state != nullptr;
}

lv_obj_t* image_screensaver_overlay() {
  return g_state ? g_state->overlay : nullptr;
}

bool image_screensaver_covers_ui() {
  return g_opening || g_state != nullptr;
}

void image_screensaver_brightness_changed() {
  if (!g_state) return;
  apply_configured_screensaver_brightness();
}

void service_image_screensaver_auto(uint32_t last_activity_ms) {
  sync_live_picture();
  if (g_state || powerManager.isInSleep()) return;
  const auto& config = configManager.getConfig();
  if (!config.auto_screensaver_enabled || config.auto_screensaver_seconds == 0) return;
  if (static_cast<uint32_t>(millis() - last_activity_ms) >=
      static_cast<uint32_t>(config.auto_screensaver_seconds) * 1000U) {
    show_image_screensaver();
  }
}

void image_screensaver_config_changed(const String& preview_wallpaper) {
  // The HTTP handler only sets flags. The LVGL timer updates the existing
  // overlay synchronously in the LVGL context, avoiding both an overlay
  // replacement and the former async-delete/use-after-free path.
#if defined(DEVICE_ESP32_S3_RGB_480)
  g_wallpaper_retry_after_ms.clear();
#endif
  if (g_state) {
    g_live_preview_wallpaper = preview_wallpaper;
    g_live_config_refresh_requested = true;
    if (g_state->timer) lv_timer_ready(g_state->timer);
    return;
  }
  // Do not discard the image cache unconditionally: clock position, formats
  // and slide duration do not change the decoded image. get_or_decode_cached()
  // checks filename/focus/zoom and replaces it only when needed.
  preload_image_screensaver();
}

void image_screensaver_picture_arrived(const char* entity_id) {
  const ScreensaverConfigData& config = screensaverConfig.get();
  if (!entity_id || !config.use_wallpapers || !screensaver_uses_ha_picture(config) ||
      !config.picture_entity.equalsIgnoreCase(entity_id)) {
    return;
  }
  if (g_state) {
    g_ha_picture_arrived = true;
    if (g_state->timer) lv_timer_ready(g_state->timer);
    return;
  }
  // Decoded ahead, so the screensaver opens with it at once.
  g_preload_ha_picture = true;
  schedule_preload(1000);
}

void image_screensaver_entity_changed(const char* entity_id) {
  ScreensaverState* st = g_state;
  if (!st || !st->timer || !entity_id || !entity_id[0]) return;
  const TileGridConfig& grid = screensaverConfig.tileGrid();
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& tile = grid.tiles[i];
    if (!st->slot_objs[i]) continue;
    if (tile.sensor_entity.equalsIgnoreCase(entity_id) ||
        (tile.icon_colors.length() && tile_icon_source::rule_entity(tile).equalsIgnoreCase(entity_id))) {
      g_slot_values_changed = true;
      lv_timer_ready(st->timer);
      return;
    }
  }
}

void image_screensaver_tiles_changed() {
  if (!g_state) return;
  g_live_grid_refresh_requested = true;
  if (g_state->timer) lv_timer_ready(g_state->timer);
}

void image_screensaver_icons_changed() { g_live_icon_refresh_requested = true; }

const TileGridConfig* image_screensaver_tile_grid() {
  return g_state && g_state->slot_grid ? g_state->shown_grid : nullptr;
}

bool image_screensaver_show_tiles_now() {
  ScreensaverState* st = g_state;
  if (!st || g_opening || !st->slot_grid) return false;
  const uint32_t started_ms = millis();
  if (!update_slot_grid(st)) {
    rebuild_slot_grid(st);
    refresh_slot_values(st);
  }
  if (st->clock_box) lv_obj_move_foreground(st->clock_box);
  if (lv_display_t* display = lv_obj_get_display(st->slot_grid)) {
    // One line per edit: what the frame redraws and how long it takes
    // (user 2026-10-02: show=780 ms for one rebuilt tile in 11 ms).
    uint32_t pixels = 0;
    for (uint32_t i = 0; i < display->inv_p; ++i) {
      if (!display->inv_area_joined[i]) pixels += lv_area_get_size(&display->inv_areas[i]);
    }
    const uint16_t areas = display->inv_p;
    const uint32_t draw_started_ms = millis();
    lv_refr_now(display);
    Serial.printf("[Screensaver] Shown: build=%lu ms draw=%lu ms areas=%u pixels=%lu\n",
                  static_cast<unsigned long>(draw_started_ms - started_ms),
                  static_cast<unsigned long>(millis() - draw_started_ms),
                  static_cast<unsigned>(areas), static_cast<unsigned long>(pixels));
  }
  return true;
}

void image_screensaver_set_scene_callback(void (*callback)(const char*)) {
  g_scene_callback = callback;
}

const Tile* image_screensaver_get_slot_tile(uint8_t index) {
  return screensaverConfig.tile(index);
}
