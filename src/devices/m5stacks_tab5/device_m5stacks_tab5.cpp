#include "src/devices/m5stacks_tab5/device_m5stacks_tab5.h"

#include "src/devices/device_select.h"

#if defined(DEVICE_M5STACKS_TAB5)

#include <cstring>
#include <driver/ppa.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_lcd_mipi_dsi.h>
#include <soc/ppa_reg.h>

#include "src/core/display/display_flush_gate.h"
#include "src/core/display/dma2d_arbiter.h"
#include "src/devices/common/full_frame_paint.h"
#include "src/devices/common/p4_dsi_camera_presenter.h"
#include "src/devices/common/p4_dsi_cpu_rotate.h"
#include "src/devices/common/p4_dsi_readout.h"
#include "src/devices/common/p4_dsi_slide_engine.h"
#include "src/devices/common/p4_dsi_writeback.h"
#include "src/devices/page_slide_select.h"
#include <LittleFS.h>
#include <M5Unified.h>
#include <SD.h>
#include <SPI.h>
#include <Wire.h>
#include <lgfx/v1/platforms/esp32p4/Panel_DSI.hpp>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace {

constexpr int32_t kLogicalWidth = DeviceM5StacksTab5::kProfile.screen_width;
constexpr int32_t kLogicalHeight = DeviceM5StacksTab5::kProfile.screen_height;
constexpr int32_t kPanelWidth = 720;
constexpr int32_t kPanelHeight = 1280;
constexpr size_t kPanelFrameBytes =
    static_cast<size_t>(kPanelWidth) * static_cast<size_t>(kPanelHeight) * sizeof(uint16_t);
constexpr size_t kCacheLineSize = 64;
// Use PPA only for wide repaints, such as swipes and fullscreen updates.
// CPU rotation of small rectangles costs less than transaction overhead;
// fewer transactions also reduce the risk of wedging the pool. The 600-pixel
// threshold has been empirically stable on the 8-inch device since v0.4.11.
constexpr int32_t kPpaMinRotateWidth = 600;
constexpr int32_t kPpaMinRotateHeight = 8;   // Thin strips may wedge 2D-DMA; the driver has no minimum-height check.
constexpr uint32_t kPpaRotateTimeoutMs = 80;
constexpr uint32_t kPpaWedgeGraceMs = 400;   // Grace period to distinguish bus load from a wedged engine.
constexpr uint32_t kPpaFaultCooldownMs = 500;
constexpr uint32_t kPpaReinitRetryMs = 3000;

constexpr int kSdClkPin = 43;
constexpr int kSdMisoPin = 39;
constexpr int kSdMosiPin = 44;
constexpr int kSdCsPin = 42;
constexpr uint32_t kSdClockHz = 25000000;

bool g_display_ready = false;
bool g_sd_init_attempted = false;
bool g_sd_available = false;
uint32_t g_sd_retry_tick_ms = 0;
bool g_littlefs_ready = false;
uint8_t g_brightness = 150;
uint8_t g_rotation = DeviceM5StacksTab5::kProfile.rotation_default;
// The upright layout (grid_layout.h): the UI is drawn into the panel in its
// own orientation, 720 x 1280, without the quarter turn. M5GFX keeps its
// landscape rotation, so its touch stays landscape (DisplayManager turns it).
bool g_upright = false;

// The Tab5 backlight driver keeps running when the level is lowered to 1%, but
// it does not start from off at such a low duty: waking at 1% left the display
// dark. Switching on from off therefore starts at a safe level for a moment
// and then settles on the requested value.
constexpr uint8_t kBacklightStartLevel = 64;
constexpr uint32_t kBacklightStartHoldMs = 20;
uint8_t g_backlight_applied = 0;

void apply_backlight(uint8_t value) {
  if (g_backlight_applied == 0 && value > 0 && value < kBacklightStartLevel) {
    M5.Display.setBrightness(kBacklightStartLevel);
    delay(kBacklightStartHoldMs);
  }
  M5.Display.setBrightness(value);
  g_backlight_applied = value;
}
ppa_client_handle_t g_ppa_handle = nullptr;
SemaphoreHandle_t g_ppa_done = nullptr;
bool g_ppa_async_ready = false;
bool g_ppa_ready = false;
uint16_t* g_panel_fb = nullptr;
// Hidden UI frame (hidden_ui_frame.h): M5GFX's DSI panel has a single
// framebuffer, so a frame drawn out of sight goes into this one and is copied
// whole into the panel's right after a refresh (show_hidden_frame).
uint16_t* g_hidden_fb = nullptr;
bool g_hidden_active = false;
// Set by the first UI flush into the hidden frame. One begun but not drawn yet
// (a cover waits for the next LVGL refresh) is never shown: its buffer still
// holds an older frame, or nothing at all on its first use.
bool g_hidden_drawn = false;
// A page follows the finger (display_slide.h): the UI draws the new one into
// the hidden framebuffer while the panel shows parts of both.
bool g_sliding = false;
// Where the UI writes: the panel's framebuffer, or the hidden one.
uint16_t* ui_fb() { return g_hidden_active ? g_hidden_fb : g_panel_fb; }
uint8_t g_ppa_consecutive_faults = 0;
uint32_t g_ppa_cooldown_until_ms = 0;
uint32_t g_ppa_fallback_log_count = 0;
uint32_t g_ppa_fallback_log_window_ms = 0;
uint32_t g_ppa_reinit_at_ms = 0;  // 0 = no reinitialization needed.
// Known IDF gap (TODO in ppa_core.c): an SRM transaction can block 2D-DMA,
// making unregister fail with "client still has unprocessed trans". Previously,
// PPA then stayed disabled until reboot. Under bus load from hardware JPEG
// covers, PixelAnim and DSI scanout, transactions often finish well after the
// 480-ms deadline. Report the wedge, continue CPU drawing and listen for the
// late completion before safely recreating the client.
bool g_ppa_wedged = false;
uint32_t g_ppa_wedged_since_ms = 0;
uint32_t g_ppa_wedge_retry_at_ms = 0;
uint32_t g_ppa_wedge_retry_delay_ms = 0;
uint8_t g_ppa_wedge_reset_attempts = 0;
constexpr uint32_t kPpaWedgeResetRetryMs = 5000;      // First retry delay; doubles thereafter.
constexpr uint32_t kPpaWedgeResetRetryMaxMs = 60000;  // Maximum backoff.
constexpr uint8_t kPpaWedgeResetMaxAttempts = 8;      // Afterwards, only listen silently.

// A rotation the engine is still working on (display_flush_gate.h): the band's
// copy runs on while LVGL walks the next band, as on the other P4 panels
// (p4_dsi_ui_ppa.cpp). The DMA2D lease stays held until ppa_rotate_finish().
struct PendingRotate {
  bool active = false;
  int32_t x = 0, y = 0, w = 0, h = 0, stride = 0;
  int32_t dst_x = 0, dst_y = 0, dst_w = 0, dst_h = 0;
};
PendingRotate g_ppa_pending;

uint8_t to_panel_rotation(uint8_t logical_rotation) {
  logical_rotation &= 0x03;
  return (logical_rotation & 0x02) ? 3 : 1;
}

bool IRAM_ATTR on_ppa_trans_done(ppa_client_handle_t, ppa_event_data_t*, void* user_ctx) {
  SemaphoreHandle_t sem = static_cast<SemaphoreHandle_t>(user_ctx);
  if (!sem) {
    return false;
  }

  BaseType_t high_task_woken = pdFALSE;
  xSemaphoreGiveFromISR(sem, &high_task_woken);
  return high_task_woken == pdTRUE;
}

void flush_cache_for_dma(const void* ptr, size_t size) {
  if (!ptr || size == 0) {
    return;
  }

  const uintptr_t start = reinterpret_cast<uintptr_t>(ptr);
  const uintptr_t aligned_start = start & ~(kCacheLineSize - 1);
  const uintptr_t end = start + size;
  const uintptr_t aligned_end = (end + kCacheLineSize - 1) & ~(kCacheLineSize - 1);
  if (aligned_end <= aligned_start) {
    return;
  }

  esp_cache_msync(reinterpret_cast<void*>(aligned_start),
                  aligned_end - aligned_start,
                  ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
}

// After a PPA write: drops the cached panel framebuffer lines of the area, so
// a later CPU write next to it (p4_dsi_cpu_rotate.h) cannot write stale
// pixels back over the PPA's result through a shared cache line (the V2's
// and 8-inch's ppa_writer sync). One call over the whole span, like the V2's
// syncFramebufferSpan: one call per row took 1280 calls for every 28-line
// landscape band, about 300 ms per folder switch (b322). The other lines in
// the span are clean too: CPU writes are written back at once.
void invalidate_panel_rect(int32_t x, int32_t y, int32_t w, int32_t h) {
  uint16_t* const fb = ui_fb();
  if (!fb || w <= 0 || h <= 0) return;
  const uintptr_t start =
      reinterpret_cast<uintptr_t>(fb + static_cast<size_t>(y) * kPanelWidth + x);
  const uintptr_t end = reinterpret_cast<uintptr_t>(
      fb + static_cast<size_t>(y + h - 1) * kPanelWidth + x + w);
  const uintptr_t aligned_start = start & ~(kCacheLineSize - 1);
  const uintptr_t aligned_end = (end + kCacheLineSize - 1) & ~(kCacheLineSize - 1);
  esp_cache_msync(reinterpret_cast<void*>(aligned_start), aligned_end - aligned_start,
                  ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_INVALIDATE |
                      ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
}

bool ppa_cooldown_active() {
  if (!g_ppa_cooldown_until_ms) {
    return false;
  }
  const uint32_t now = millis();
  if (static_cast<int32_t>(g_ppa_cooldown_until_ms - now) > 0) {
    return true;
  }
  g_ppa_cooldown_until_ms = 0;
  return false;
}

void pause_ppa_for(uint32_t duration_ms) {
  g_ppa_cooldown_until_ms = millis() + duration_ms;
}

// true means a fresh client is ready. If unregister fails because the sole
// pending slot still holds a transaction, retain the old handle and retry
// later. Discarding it would leak the client slot and heap, as with the
// 8-inch device's recovery pattern since v0.4.11.
bool reset_ppa_client() {
  g_ppa_ready = false;
  g_ppa_async_ready = false;

  if (g_ppa_handle) {
    const esp_err_t unreg_err = ppa_unregister_client(g_ppa_handle);
    if (unreg_err != ESP_OK) {
      Serial.printf("[Device/M5StacksTab5] PPA unregister rejected err=%d (transaction open), retry follows\n",
                    static_cast<int>(unreg_err));
      return false;
    }
    g_ppa_handle = nullptr;
  }

  ppa_client_config_t ppa_cfg = {};
  ppa_cfg.oper_type = PPA_OPERATION_SRM;
  ppa_client_handle_t fresh = nullptr;
  const esp_err_t reg_err = ppa_register_client(&ppa_cfg, &fresh);
  if (reg_err != ESP_OK || !fresh) {
    // Retry automatically later so the device does not remain in the slower
    // M5GFX fallback until reboot.
    g_ppa_reinit_at_ms = millis() + kPpaReinitRetryMs;
    if (!g_ppa_reinit_at_ms) g_ppa_reinit_at_ms = 1;
    Serial.printf("[Device/M5StacksTab5] PPA reset failed err=%d (int free=%u KB, largest=%u KB), retry in %lu ms\n",
                  static_cast<int>(reg_err),
                  static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                  static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
                  static_cast<unsigned long>(kPpaReinitRetryMs));
    return false;
  }

  if (!g_ppa_done) g_ppa_done = xSemaphoreCreateBinary();
  esp_err_t callback_err = ESP_ERR_NO_MEM;
  if (g_ppa_done) {
    ppa_event_callbacks_t ppa_cbs = {};
    ppa_cbs.on_trans_done = on_ppa_trans_done;
    callback_err = ppa_client_register_event_callbacks(fresh, &ppa_cbs);
    g_ppa_async_ready = callback_err == ESP_OK;
  }
  if (!g_ppa_async_ready) {
    const esp_err_t unreg_err = ppa_unregister_client(fresh);
    if (unreg_err != ESP_OK) g_ppa_handle = fresh;
    g_ppa_reinit_at_ms = millis() + kPpaReinitRetryMs;
    if (!g_ppa_reinit_at_ms) g_ppa_reinit_at_ms = 1;
    Serial.printf(
        "[Device/M5StacksTab5] PPA async setup failed err=%d; using "
        "M5GFX fallback\n",
        static_cast<int>(callback_err));
    return false;
  }

  g_ppa_handle = fresh;
  g_ppa_ready = (g_panel_fb != nullptr);
  g_ppa_reinit_at_ms = 0;
  Serial.println("[Device/M5StacksTab5] PPA client reset");
  return g_ppa_ready;
}

void note_ppa_fault() {
  // Do not reset the client here: ppa_unregister_client cannot succeed with
  // a pending, wedged transaction. The rotation path detects g_ppa_wedged and
  // recovers when the late completion arrives.
  Serial.printf("[Device/M5StacksTab5] PPA fault #%u (int free=%u KB, largest=%u KB)\n",
                static_cast<unsigned>(g_ppa_consecutive_faults + 1),
                static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
  ++g_ppa_consecutive_faults;
  pause_ppa_for(kPpaFaultCooldownMs);
}

void log_ppa_fallback(const char* reason, int err = 0) {
  // Renew the log budget every 30 seconds so later failures, such as those
  // first triggered in the Wi-Fi menu, remain visible.
  const uint32_t now = millis();
  if (now - g_ppa_fallback_log_window_ms > 30000) {
    g_ppa_fallback_log_window_ms = now;
    g_ppa_fallback_log_count = 0;
  }
  if (g_ppa_fallback_log_count >= 6) {
    return;
  }
  ++g_ppa_fallback_log_count;
  if (err) {
    Serial.printf("[Device/M5StacksTab5] PPA fallback: %s err=%d\n", reason, err);
  } else {
    Serial.printf("[Device/M5StacksTab5] PPA fallback: %s\n", reason);
  }
}

bool init_tab5_ppa() {
  if (g_ppa_ready) {
    return true;
  }
  if (M5.getBoard() != m5::board_t::board_M5Tab5) {
    Serial.println("[Device/M5StacksTab5] PPA skipped: detected board is not Tab5");
    return false;
  }

  auto* panel = static_cast<lgfx::Panel_DSI*>(M5.Display.getPanel());
  if (!panel) {
    Serial.println("[Device/M5StacksTab5] PPA skipped: no DSI panel");
    return false;
  }

  g_panel_fb = static_cast<uint16_t*>(panel->config_detail().buffer);
  if (!g_panel_fb) {
    Serial.println("[Device/M5StacksTab5] PPA skipped: no panel framebuffer");
    return false;
  }

  ppa_client_config_t ppa_cfg = {};
  ppa_cfg.oper_type = PPA_OPERATION_SRM;
  const esp_err_t ppa_err = ppa_register_client(&ppa_cfg, &g_ppa_handle);
  if (ppa_err != ESP_OK || !g_ppa_handle) {
    Serial.printf("[Device/M5StacksTab5] PPA client register failed err=%d, using M5GFX fallback\n",
                  static_cast<int>(ppa_err));
    g_ppa_handle = nullptr;
    g_ppa_reinit_at_ms = millis() + kPpaReinitRetryMs;
    if (!g_ppa_reinit_at_ms) g_ppa_reinit_at_ms = 1;
    return false;
  }

  if (!g_ppa_done) g_ppa_done = xSemaphoreCreateBinary();
  if (g_ppa_done) {
    ppa_event_callbacks_t ppa_cbs = {};
    ppa_cbs.on_trans_done = on_ppa_trans_done;
    if (ppa_client_register_event_callbacks(g_ppa_handle, &ppa_cbs) == ESP_OK) {
      g_ppa_async_ready = true;
    }
  }

  if (!g_ppa_async_ready) {
    const esp_err_t unreg_err = ppa_unregister_client(g_ppa_handle);
    if (unreg_err == ESP_OK) g_ppa_handle = nullptr;
    g_ppa_reinit_at_ms = millis() + kPpaReinitRetryMs;
    if (!g_ppa_reinit_at_ms) g_ppa_reinit_at_ms = 1;
    Serial.println(
        "[Device/M5StacksTab5] PPA async callback unavailable; using "
        "M5GFX fallback");
    return false;
  }

  g_ppa_ready = true;
  Serial.printf("[Device/M5StacksTab5] PPA ready: fb=%p panel=%ldx%ld async=%u\n",
                g_panel_fb, static_cast<long>(kPanelWidth), static_cast<long>(kPanelHeight),
                static_cast<unsigned>(g_ppa_async_ready ? 1 : 0));
  return true;
}

// Defined with the camera full screen below; registered at start for the
// read-out waits too.
void ensure_full_refresh_signal();
void init_slides();
// The background band copy (below ppa_rotate_begin()).
bool band_begin(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data);
bool ppa_rotate_done();
void ppa_rotate_finish();

bool init_display() {
  if (g_display_ready) {
    return true;
  }

  Serial.println("[Device/M5StacksTab5] Display: M5.begin()...");
  Serial.flush();

  auto cfg = M5.config();
  // M5Unified remembers the current M5GFX brightness before init and restores
  // it at the end of begin(). Force that saved value to 0 to avoid a short
  // pre-splash backlight blink on Tab5.
  M5.Display.setBrightness(0);
  M5.begin(cfg);
  M5.Display.setBrightness(0);
  Wire.setClock(400000);

  if (M5.getBoard() == m5::board_t::board_unknown) {
    Serial.println("[Device/M5StacksTab5] M5.begin() failed to detect board");
    Serial.flush();
    return false;
  }

  M5.Display.setRotation(to_panel_rotation(g_rotation));
  M5.Display.setBrightness(0);
  M5.Display.fillScreen(0x0000);
  M5.Display.waitDMA();

  g_display_ready = true;
  init_tab5_ppa();
  // The waits before narrow writes need every refresh from the start
  // (p4_dsi_readout.h): the signal's users take a passed refresh first.
  p4_dsi_readout::setPanelRows(kPanelHeight);
  ensure_full_refresh_signal();
  // The display manager puts the gate into LVGL's draw dispatch.
  display_flush_gate::set_backend({band_begin, ppa_rotate_done, ppa_rotate_finish});
  init_slides();

  Serial.printf("[Device/M5StacksTab5] Display ready: %dx%d rot=%u\n",
                M5.Display.width(), M5.Display.height(),
                static_cast<unsigned>(to_panel_rotation(g_rotation)));
  Serial.flush();
  return true;
}

bool rect_inside_logical_bounds(int32_t x, int32_t y, int32_t w, int32_t h) {
  return x >= 0 && y >= 0 && w > 0 && h > 0 &&
         (x + w) <= (g_upright ? kPanelWidth : kLogicalWidth) &&
         (y + h) <= (g_upright ? kPanelHeight : kLogicalHeight);
}

// Submits one rotation; true when the engine took it. ppa_rotate_finish()
// then waits for it and completes it.
bool ppa_rotate_begin(int32_t x, int32_t y, int32_t w, int32_t h,
                      int32_t source_stride, const uint16_t* data,
                      bool byte_swap) {
  // One rotation at a time: a started one is completed first.
  ppa_rotate_finish();
  if (g_ppa_wedged) {
    // A late completion means the engine is free and the client can be
    // recreated safely. Keep listening indefinitely at no additional cost.
    if (g_ppa_done && xSemaphoreTake(g_ppa_done, 0) == pdTRUE) {
      Serial.printf("[Device/M5StacksTab5] PPA wedge cleared (transaction completed after %lu ms), client reset\n",
                    static_cast<unsigned long>(millis() - g_ppa_wedged_since_ms));
      g_ppa_wedged = false;
      g_ppa_consecutive_faults = 0;
      reset_ppa_client();
      pause_ppa_for(kPpaFaultCooldownMs);
    } else if (g_ppa_wedge_reset_attempts < kPpaWedgeResetMaxAttempts &&
               static_cast<int32_t>(millis() - g_ppa_wedge_retry_at_ms) >= 0) {
      // Without a completion notification, reset succeeds only if the
      // transaction finished silently. Each attempt produces an IDF error,
      // so back off from 5s to 10s up to 60s and stop after
      // kPpaWedgeResetMaxAttempts. The silent semaphore check above continues
      // to allow recovery.
      ++g_ppa_wedge_reset_attempts;
      g_ppa_wedge_retry_delay_ms *= 2;
      if (g_ppa_wedge_retry_delay_ms > kPpaWedgeResetRetryMaxMs) {
        g_ppa_wedge_retry_delay_ms = kPpaWedgeResetRetryMaxMs;
      }
      g_ppa_wedge_retry_at_ms = millis() + g_ppa_wedge_retry_delay_ms;
      if (reset_ppa_client()) {
        Serial.println("[Device/M5StacksTab5] PPA wedge cleared (client reset successful)");
        g_ppa_wedged = false;
        g_ppa_consecutive_faults = 0;
        pause_ppa_for(kPpaFaultCooldownMs);
      } else if (g_ppa_wedge_reset_attempts >= kPpaWedgeResetMaxAttempts) {
        Serial.printf("[Device/M5StacksTab5] PPA reset attempts exhausted — CPU mode until late completion or restart (int_raw=0x%08lx err_st=0x%08lx)\n",
                      static_cast<unsigned long>(REG_READ(PPA_INT_RAW_REG)),
                      static_cast<unsigned long>(REG_READ(PPA_SR_PARAM_ERR_ST_REG)));
      }
    }
    return false;
  }
  if (!g_ppa_ready || !g_ppa_handle) {
    // After a failed reset, schedule a retry instead of staying permanently
    // in the slower fallback.
    if (g_ppa_reinit_at_ms && g_panel_fb &&
        static_cast<int32_t>(millis() - g_ppa_reinit_at_ms) >= 0) {
      g_ppa_reinit_at_ms = 0;
      reset_ppa_client();
    }
    if (!g_ppa_ready || !g_ppa_handle) {
      return false;
    }
  }
  if (!g_panel_fb || source_stride < w || ppa_cooldown_active() ||
      w < kPpaMinRotateWidth ||
      h < kPpaMinRotateHeight) {
    return false;
  }

  int32_t dst_x = 0;
  int32_t dst_y = 0;
  // Upright: the area keeps its shape, straight or turned by 180 into the
  // mirrored place.
  const int32_t dst_w = g_upright ? w : h;
  const int32_t dst_h = g_upright ? h : w;
  if (g_upright) {
    dst_x = (g_rotation & 0x02) ? kPanelWidth - x - w : x;
    dst_y = (g_rotation & 0x02) ? kPanelHeight - y - h : y;
  } else if (g_rotation & 0x02) {
    dst_x = y;
    dst_y = kLogicalWidth - x - w;
  } else {
    dst_x = kLogicalHeight - y - h;
    dst_y = x;
  }

  if (dst_x < 0 || dst_y < 0 || (dst_x + dst_w) > kPanelWidth ||
      (dst_y + dst_h) > kPanelHeight) {
    log_ppa_fallback("mapped rect outside panel");
    return false;
  }

  // Never overlap hardware JPEG decoding: it shares the 2D-DMA pool
  // (see dma2d_arbiter.h), and overlapping use is the main suspect for lost
  // transactions. If the lock is not available in time, CPU-render this rectangle.
  Dma2dArbiterGuard dma2d_guard(250);
  if (!dma2d_guard.locked()) {
    log_ppa_fallback("2D DMA arbiter busy");
    return false;
  }

  const size_t source_bytes =
      ((static_cast<size_t>(h - 1) * static_cast<size_t>(source_stride)) +
       static_cast<size_t>(w)) * sizeof(uint16_t);
  flush_cache_for_dma(data, source_bytes);

  ppa_srm_oper_config_t oper = {};
  oper.in.buffer = data;
  oper.in.pic_w = source_stride;
  oper.in.pic_h = h;
  oper.in.block_w = w;
  oper.in.block_h = h;
  oper.in.block_offset_x = 0;
  oper.in.block_offset_y = 0;
  oper.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;

  oper.out.buffer = ui_fb();
  oper.out.buffer_size = kPanelFrameBytes;
  oper.out.pic_w = kPanelWidth;
  oper.out.pic_h = kPanelHeight;
  oper.out.block_offset_x = dst_x;
  oper.out.block_offset_y = dst_y;
  oper.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;

  oper.rotation_angle = g_upright ? ((g_rotation & 0x02) ? PPA_SRM_ROTATION_ANGLE_180
                                                         : PPA_SRM_ROTATION_ANGLE_0)
                       : (g_rotation & 0x02) ? PPA_SRM_ROTATION_ANGLE_90
                                             : PPA_SRM_ROTATION_ANGLE_270;
  oper.scale_x = 1.0f;
  oper.scale_y = 1.0f;
  oper.rgb_swap = false;
  oper.byte_swap = byte_swap;

  if (!g_ppa_async_ready || !g_ppa_done) return false;
  oper.mode = PPA_TRANS_MODE_NON_BLOCKING;
  oper.user_data = g_ppa_done;
  xSemaphoreTake(g_ppa_done, 0);
  const esp_err_t err = ppa_do_scale_rotate_mirror(g_ppa_handle, &oper);
  if (err != ESP_OK) {
    log_ppa_fallback("submit failed", static_cast<int>(err));
    Serial.printf("[Device/M5StacksTab5] PPA submit-geo: %ldx%ld src=(%ld,%ld) dst=(%ld,%ld)\n",
                  static_cast<long>(w), static_cast<long>(h),
                  static_cast<long>(x), static_cast<long>(y),
                  static_cast<long>(dst_x), static_cast<long>(dst_y));
    note_ppa_fault();
    return false;
  }
  // The lease goes to the pending rotation: no JPEG decode may share the
  // 2D-DMA channels while the engine writes.
  dma2d_guard.detach();
  g_ppa_pending.active = true;
  g_ppa_pending.x = x;
  g_ppa_pending.y = y;
  g_ppa_pending.w = w;
  g_ppa_pending.h = h;
  g_ppa_pending.stride = source_stride;
  g_ppa_pending.dst_x = dst_x;
  g_ppa_pending.dst_y = dst_y;
  g_ppa_pending.dst_w = dst_w;
  g_ppa_pending.dst_h = dst_h;
  return true;
}

// The started rotation finished in hardware (does not wait).
bool ppa_rotate_done() {
  return !g_ppa_pending.active || (g_ppa_done && uxSemaphoreGetCount(g_ppa_done) > 0);
}

// Waits for the started rotation and completes it.
void ppa_rotate_finish() {
  if (!g_ppa_pending.active) return;
  const PendingRotate p = g_ppa_pending;
  g_ppa_pending.active = false;
  bool lease_held = true;
  if (xSemaphoreTake(g_ppa_done, pdMS_TO_TICKS(kPpaRotateTimeoutMs)) != pdTRUE) {
    // Allow a bounded grace period under heavy PSRAM, DSI and Wi-Fi load.
    if (xSemaphoreTake(g_ppa_done, pdMS_TO_TICKS(kPpaWedgeGraceMs)) == pdTRUE) {
      Serial.printf("[Device/M5StacksTab5] PPA slow (>%lu ms): %ldx%ld dst=(%ld,%ld)\n",
                    static_cast<unsigned long>(kPpaRotateTimeoutMs),
                    static_cast<long>(p.w), static_cast<long>(p.h),
                    static_cast<long>(p.dst_x), static_cast<long>(p.dst_y));
    } else {
      // IDF cannot cancel a submitted SRM transaction. Returning here would
      // let M5GFX and JPEG reuse buffers while PPA may still own them: the
      // lease stays held through the restart.
      lease_held = false;
      p4_dsi_camera_presenter::restartAfterPpaTimeout(
          "M5StacksTab5", "M5GFX/LVGL PPA rotation", p.x, p.y, p.w, p.h,
          p.stride, g_rotation,
          kPpaRotateTimeoutMs + kPpaWedgeGraceMs);
    }
  }
  g_ppa_consecutive_faults = 0;
  invalidate_panel_rect(p.dst_x, p.dst_y, p.dst_w, p.dst_h);
  if (lease_held) dma2d_arbiter::unlock();
}

bool ppa_rotate_to_panel(int32_t x, int32_t y, int32_t w, int32_t h,
                         int32_t source_stride, const uint16_t* data,
                         bool byte_swap) {
  if (!ppa_rotate_begin(x, y, w, h, source_stride, data, byte_swap)) return false;
  ppa_rotate_finish();
  return true;
}

// Background band copy for the display manager's flush. The CPU's work on
// small areas and everything the engine declines stays synchronous in
// push_pixels_with_ppa_fallback().
bool band_begin(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
  if (!g_display_ready || !data || !rect_inside_logical_bounds(x, y, w, h)) return false;
  // Tab5 LVGL uses RGB565_SWAPPED; the panel framebuffer uses RGB565.
  if (!ppa_rotate_begin(x, y, w, h, w, data, true)) return false;
  if (g_hidden_active) g_hidden_drawn = true;
  return true;
}

void push_pixels_with_ppa_fallback(int32_t x, int32_t y, int32_t w, int32_t h,
                                   const uint16_t* data, bool dma) {
  if (g_hidden_active) g_hidden_drawn = true;
  // Tab5 LVGL uses RGB565_SWAPPED; the panel framebuffer uses RGB565.
  if (ppa_rotate_to_panel(x, y, w, h, w, data, true)) {
    return;
  }

  // Upright: straight (or 180) into the panel framebuffer, bytes swapped
  // like the PPA does; M5GFX would turn it for its landscape rotation.
  if (g_upright) {
    uint16_t* const fb = ui_fb();
    if (!fb) return;
    const bool flipped = (g_rotation & 0x02) != 0;
    const int32_t dst_x = flipped ? kPanelWidth - x - w : x;
    const int32_t dst_y = flipped ? kPanelHeight - y - h : y;
    // A small area waits until the panel's read-out is clear of its rows
    // (p4_dsi_readout.h); a frame drawn out of sight is not read.
    if (!g_hidden_active) p4_dsi_readout::beforeWrite(dst_y, h);
    const uint32_t copy_start_us = micros();
    p4_dsi_cpu_rotate::copy_into(fb, kPanelWidth, kPanelWidth, kPanelHeight, x, y, w, h, data, flipped, true);
    p4_dsi_writeback::rect(fb, kPanelWidth, dst_x, dst_y, w, h, flush_cache_for_dma);
    p4_dsi_readout::afterWrite(h, micros() - copy_start_us);
    return;
  }

  // Landscape areas below the PPA's width: turned by the CPU straight into
  // the panel framebuffer, bytes swapped, at the PPA's places (the V2's and
  // 8-inch's way, p4_dsi_cpu_rotate.h) instead of through M5GFX, and
  // written back for the DMA (p4_dsi_writeback.h).
  if (uint16_t* const fb = ui_fb()) {
    const bool flipped = (g_rotation & 0x02) != 0;
    const int32_t dst_x = flipped ? y : kLogicalHeight - y - h;
    const int32_t dst_y = flipped ? kLogicalWidth - x - w : x;
    if (!g_hidden_active) p4_dsi_readout::beforeWrite(dst_y, w);
    const uint32_t copy_start_us = micros();
    p4_dsi_cpu_rotate::rotate_into(fb, kPanelWidth, dst_x, dst_y, w, h, data, flipped, true);
    p4_dsi_writeback::rect(fb, kPanelWidth, dst_x, dst_y, h, w, flush_cache_for_dma);
    p4_dsi_readout::afterWrite(w, micros() - copy_start_us);
    return;
  }

  if (dma) {
    M5.Display.pushImageDMA(x, y, w, h, data);
  } else {
    M5.Display.pushImage(x, y, w, h, data);
  }
}

// Camera full screen (#65): the Bridge's frames, 720 x 1280 and already in
// the panel's orientation, go from the JPEG decoder straight into the one
// framebuffer M5GFX scans (it has no second one); a copy of the UI comes back
// afterwards. Each decode starts right after a panel refresh: the decoder
// fills the framebuffer (about 11 ms) faster than the panel reads it (about
// 16 ms), so the scan stays behind it and shows no half frame.
uint16_t* g_full_ui_copy = nullptr;
bool g_full_active = false;
SemaphoreHandle_t g_full_refresh = nullptr;
bool g_full_refresh_tried = false;

// M5GFX keeps its DPI panel handle protected and registers no DPI callbacks.
struct PanelDsiAccess : lgfx::Panel_DSI {
  static esp_lcd_panel_handle_t handle(lgfx::Panel_DSI* panel) {
    return panel ? panel->*(&PanelDsiAccess::_disp_panel_handle) : nullptr;
  }
};

bool IRAM_ATTR on_full_refresh_done(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*,
                                    void* user_ctx) {
  // When the panel read its frame: the waits before narrow writes.
  p4_dsi_readout::noteRefresh();
  SemaphoreHandle_t sem = static_cast<SemaphoreHandle_t>(user_ctx);
  if (!sem) return false;
  BaseType_t high_task_woken = pdFALSE;
  xSemaphoreGiveFromISR(sem, &high_task_woken);
  return high_task_woken == pdTRUE;
}

// Once: the refresh signal. Without it the frames still show, maybe torn.
void ensure_full_refresh_signal() {
  if (g_full_refresh_tried) return;
  g_full_refresh_tried = true;
  auto* panel = static_cast<lgfx::Panel_DSI*>(M5.Display.getPanel());
  const esp_lcd_panel_handle_t handle = PanelDsiAccess::handle(panel);
  SemaphoreHandle_t sem = xSemaphoreCreateBinary();
  esp_err_t err = ESP_ERR_INVALID_STATE;
  if (handle && sem) {
    esp_lcd_dpi_panel_event_callbacks_t cbs = {};
    cbs.on_refresh_done = on_full_refresh_done;
    err = esp_lcd_dpi_panel_register_event_callbacks(handle, &cbs, sem);
  }
  if (err == ESP_OK) {
    g_full_refresh = sem;
  } else if (sem) {
    vSemaphoreDelete(sem);
  }
  Serial.printf("[Device/M5StacksTab5] Full screen refresh signal: %s\n",
                err == ESP_OK ? "ready" : "unavailable, frames may tear");
}

void sync_panel_fb(bool memory_to_cache) {
  esp_cache_msync(g_panel_fb, kPanelFrameBytes,
                  memory_to_cache
                      ? (ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_INVALIDATE |
                         ESP_CACHE_MSYNC_FLAG_TYPE_DATA)
                      : (ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_TYPE_DATA));
}

// The hidden frame into the panel's framebuffer in one PPA pass (no turn, no
// byte swap). False without the PPA: the caller copies with the CPU.
bool ppa_copy_hidden_frame() {
  ppa_rotate_finish();
  if (!g_ppa_ready || !g_ppa_handle || !g_ppa_async_ready || !g_ppa_done || ppa_cooldown_active()) {
    return false;
  }
  Dma2dArbiterGuard dma2d_guard(250);
  if (!dma2d_guard.locked()) return false;
  ppa_srm_oper_config_t oper = {};
  oper.in.buffer = g_hidden_fb;
  oper.in.pic_w = kPanelWidth;
  oper.in.pic_h = kPanelHeight;
  oper.in.block_w = kPanelWidth;
  oper.in.block_h = kPanelHeight;
  oper.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
  oper.out.buffer = g_panel_fb;
  oper.out.buffer_size = kPanelFrameBytes;
  oper.out.pic_w = kPanelWidth;
  oper.out.pic_h = kPanelHeight;
  oper.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
  oper.rotation_angle = PPA_SRM_ROTATION_ANGLE_0;
  oper.scale_x = 1.0f;
  oper.scale_y = 1.0f;
  oper.mode = PPA_TRANS_MODE_NON_BLOCKING;
  oper.user_data = g_ppa_done;
  xSemaphoreTake(g_ppa_done, 0);
  const esp_err_t err = ppa_do_scale_rotate_mirror(g_ppa_handle, &oper);
  if (err != ESP_OK) {
    log_ppa_fallback("hidden frame copy failed", static_cast<int>(err));
    note_ppa_fault();
    return false;
  }
  if (xSemaphoreTake(g_ppa_done, pdMS_TO_TICKS(kPpaRotateTimeoutMs + kPpaWedgeGraceMs)) != pdTRUE) {
    // A submitted SRM transaction cannot be cancelled (ppa_rotate_to_panel).
    dma2d_guard.detach();
    p4_dsi_camera_presenter::restartAfterPpaTimeout(
        "M5StacksTab5", "hidden UI frame copy", 0, 0, kPanelWidth, kPanelHeight,
        kPanelWidth, g_rotation, kPpaRotateTimeoutMs + kPpaWedgeGraceMs);
  }
  g_ppa_consecutive_faults = 0;
  // The PPA wrote memory: no stale CPU line may stand for its pixels.
  sync_panel_fb(true);
  return true;
}

// The PPA's or the CPU's copy of the whole frame.
void copy_hidden_frame() {
  if (ppa_copy_hidden_frame()) return;
  // The CPU reads what the PPA wrote to memory, and writes it back at once.
  esp_cache_msync(g_hidden_fb, kPanelFrameBytes,
                  ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_INVALIDATE |
                      ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
  std::memcpy(g_panel_fb, g_hidden_fb, kPanelFrameBytes);
  sync_panel_fb(false);
}

// The last flush of a hidden frame: the whole buffer goes into the panel's
// framebuffer right after a refresh, so the copy runs ahead of the panel's
// read-out from the top and the scan shows the old frame or the new one, as
// the camera full screen's decoder does (displayAcquireFullFrame). The
// following frames draw into the panel's framebuffer again.
void show_hidden_frame() {
  if (!g_hidden_active || g_sliding) return;
  g_hidden_active = false;
  const bool drawn = g_hidden_drawn;
  g_hidden_drawn = false;
  // Not drawn yet: the pending redraw goes straight to the panel instead.
  if (!drawn || !g_hidden_fb || !g_panel_fb) return;
  if (g_full_refresh) {
    // A refresh that already passed does not count: start with the next one.
    xSemaphoreTake(g_full_refresh, 0);
    xSemaphoreTake(g_full_refresh, pdMS_TO_TICKS(40));
  }
  copy_hidden_frame();
}

bool ensure_hidden_fb() {
  if (g_hidden_fb) return true;
  g_hidden_fb = static_cast<uint16_t*>(
      heap_caps_aligned_calloc(kCacheLineSize, 1, kPanelFrameBytes, MALLOC_CAP_SPIRAM));
  if (g_hidden_fb) {
    esp_cache_msync(g_hidden_fb, kPanelFrameBytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
    return true;
  }
  static bool logged = false;
  if (!logged) Serial.println("[Device/M5StacksTab5] Hidden frame: no memory, drawn in sight");
  logged = true;
  return false;
}

void end_slide(bool forward);

bool begin_hidden_frame() {
  // A page that only gives way shows a strip of the hidden framebuffer.
  if (g_sliding && display_slide::only_pulled()) end_slide(true);
  if (!g_display_ready || !g_panel_fb || g_full_active) return false;
  if (g_hidden_active) return true;
  ensure_full_refresh_signal();
  if (!ensure_hidden_fb()) return false;
  // No stale CPU line of it may be written back over the PPA's pixels.
  esp_cache_msync(g_hidden_fb, kPanelFrameBytes,
                  ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_INVALIDATE |
                      ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
  g_hidden_active = true;
  return true;
}

// The page that follows the finger (p4_dsi_slide_engine.h). M5GFX's panel
// reads one framebuffer only; the slide reads the new page out of the hidden
// one, and at its end the page is copied under it while it still shows.
p4_dsi_slide_engine::Surface slide_surface() {
  auto* panel = static_cast<lgfx::Panel_DSI*>(M5.Display.getPanel());
  return {PanelDsiAccess::handle(panel), {g_panel_fb, g_hidden_fb}, kPanelWidth, kPanelHeight, g_full_refresh, "M5StacksTab5"};
}

p4_dsi_slide_engine::Turn slide_turn() { return {g_upright, (g_rotation & 0x02) != 0}; }

bool slide_ready(PageWay way) {
  return g_display_ready && !g_full_active && !g_hidden_active && !g_sliding && p4_dsi_slide_engine::ready(way, slide_turn());
}

bool begin_slide(PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge) {
  if (!slide_ready(way) || !begin_hidden_frame()) return false;
  if (!p4_dsi_slide_engine::begin(slide_surface(), slide_turn(), way, head, strip, background, edge, g_hidden_fb, g_panel_fb)) {
    g_hidden_active = false;
    return false;
  }
  g_sliding = true;
  // Without a page that comes the UI goes on in the one on show.
  if (display_slide::only_pulled()) g_hidden_active = false;
  return true;
}

// forward: the new page stays. Otherwise the panel shows the old one again,
// and the UI, still out of sight, is drawn anew by the caller.
void end_slide(bool forward) {
  if (!g_sliding) return;
  ppa_rotate_finish();
  g_sliding = false;
  if (!display_slide::only_pulled()) {
    g_hidden_drawn = false;
    if (forward) {
      g_hidden_active = false;
      copy_hidden_frame();
    }
  }
  p4_dsi_slide_engine::end();
}

void init_slides() {
  if (!g_panel_fb || !g_full_refresh) return;
  display_slide::offer([] {
    if (g_hidden_active || g_full_active) return false;
    if (ensure_hidden_fb() && p4_dsi_slide_engine::init(slide_surface())) {
      display_slide::use(p4_dsi_slide_engine::engine(slide_ready, begin_slide, end_slide, [] { return g_sliding; }));
    }
    return true;
  });
}

}  // namespace

bool DeviceM5StacksTab5::init() {
  if (g_display_ready) {
    return true;
  }

  Serial.println("[Device/M5StacksTab5] Initialising board...");
  Serial.flush();

  if (!init_display()) {
    return false;
  }

  M5.Display.setBrightness(0);

  Serial.println("[Device/M5StacksTab5] Init complete");
  Serial.flush();
  return true;
}

void DeviceM5StacksTab5::update() {
  if (!g_display_ready) {
    return;
  }

  M5.update();
}

void DeviceM5StacksTab5::displayPushPixels(int32_t x, int32_t y, int32_t w, int32_t h,
                                          const uint16_t* data) {
  if (!g_display_ready || !data || !rect_inside_logical_bounds(x, y, w, h)) {
    return;
  }

  push_pixels_with_ppa_fallback(x, y, w, h, data, false);
}

void DeviceM5StacksTab5::displayPushPixelsDMA(int32_t x, int32_t y, int32_t w, int32_t h,
                                             const uint16_t* data) {
  if (!g_display_ready || !data || !rect_inside_logical_bounds(x, y, w, h)) {
    return;
  }

  push_pixels_with_ppa_fallback(x, y, w, h, data, true);
}

bool DeviceM5StacksTab5::displayTryFullFramePreview(
    int32_t x, int32_t y, int32_t w, int32_t h,
    int32_t source_stride, const uint16_t* data, size_t data_size,
    bool byte_swap) {
  if (!g_display_ready || !data || !rect_inside_logical_bounds(x, y, w, h) ||
      !g_ppa_async_ready || !g_ppa_done ||
      source_stride < w ||
      (reinterpret_cast<uintptr_t>(data) & (kCacheLineSize - 1)) != 0) {
    return false;
  }
  const size_t required_bytes =
      ((static_cast<size_t>(h - 1) * static_cast<size_t>(source_stride)) +
       static_cast<size_t>(w)) * sizeof(uint16_t);
  if (data_size < required_bytes) return false;

  end_slide(true);
  return ppa_rotate_to_panel(
      x, y, w, h, source_stride, data, byte_swap);
}

bool DeviceM5StacksTab5::displayFullFrameInfo(uint16_t& width, uint16_t& height,
                                              uint16_t& turn_cw) {
  if (!g_display_ready || !g_panel_fb) return false;
  width = static_cast<uint16_t>(kPanelWidth);
  height = static_cast<uint16_t>(kPanelHeight);
  // ppa_rotate_to_panel()'s counter-clockwise turns, clockwise.
  if (g_upright) {
    turn_cw = (g_rotation & 0x02) ? 180 : 0;
  } else {
    turn_cw = (g_rotation & 0x02) ? 270 : 90;
  }
  return true;
}

bool DeviceM5StacksTab5::displayBeginFullFrames() {
  if (!g_display_ready || !g_panel_fb) return false;
  if (g_full_active) return true;
  // Pages under way and a hidden frame are shown first: the UI copy starts
  // from them.
  end_slide(true);
  show_hidden_frame();
  ensure_full_refresh_signal();
  if (!g_full_ui_copy) {
    g_full_ui_copy = static_cast<uint16_t*>(
        heap_caps_aligned_alloc(kCacheLineSize, kPanelFrameBytes, MALLOC_CAP_SPIRAM));
  }
  if (!g_full_ui_copy) {
    Serial.println("[Device/M5StacksTab5] Full screen: no memory for the UI copy");
    return false;
  }
  // The UI as the panel scans it (PPA writes reach memory only), then black where
  // it may not stay until the first full frame.
  sync_panel_fb(true);
  std::memcpy(g_full_ui_copy, g_panel_fb, kPanelFrameBytes);
  const bool black = !full_frame_paint::keep();
  if (black) {
    std::memset(g_panel_fb, 0, kPanelFrameBytes);
    sync_panel_fb(false);
  }
  g_full_active = true;
  Serial.printf("[Device/M5StacksTab5] Full screen: UI kept, %s\n", black ? "screen black" : "on screen until the first frame");
  return true;
}

uint16_t* DeviceM5StacksTab5::displayAcquireFullFrame(size_t& bytes) {
  bytes = 0;
  if (!g_full_active || !g_panel_fb) return nullptr;
  if (g_full_refresh) {
    // A refresh that already passed does not count: start with the next one.
    xSemaphoreTake(g_full_refresh, 0);
    xSemaphoreTake(g_full_refresh, pdMS_TO_TICKS(40));
  }
  bytes = kPanelFrameBytes;
  return g_panel_fb;
}

bool DeviceM5StacksTab5::displaySubmitFullFrame() {
  if (!g_full_active || !g_panel_fb) return false;
  // The decoder wrote memory: no stale CPU line may stand for its pixels.
  sync_panel_fb(true);
  return true;
}

void DeviceM5StacksTab5::displayEndFullFrames() {
  if (!g_full_active) return;
  g_full_active = false;
  if (g_full_ui_copy && g_panel_fb) {
    full_frame_paint::into(g_full_ui_copy);
    std::memcpy(g_panel_fb, g_full_ui_copy, kPanelFrameBytes);
    sync_panel_fb(false);
  }
  heap_caps_free(g_full_ui_copy);
  g_full_ui_copy = nullptr;
  Serial.println("[Device/M5StacksTab5] Full screen ended: UI back");
}

void DeviceM5StacksTab5::displayWaitDMA() {
  if (!g_display_ready) {
    return;
  }

  M5.Display.waitDMA();
}

void DeviceM5StacksTab5::displayFillScreen(uint16_t color) {
  if (!g_display_ready) {
    return;
  }

  M5.Display.waitDMA();
  M5.Display.fillScreen(color);
  M5.Display.waitDMA();
}

void DeviceM5StacksTab5::displaySetRotation(uint8_t rotation) {
  g_rotation = rotation & 0x03;

  if (!g_display_ready) {
    return;
  }

  M5.Display.waitDMA();
  M5.Display.setRotation(to_panel_rotation(g_rotation));
}

void DeviceM5StacksTab5::displaySetUpright(bool upright) {
  g_upright = upright;
  Serial.printf("[Device/M5StacksTab5] UI %s\n", upright ? "upright (no quarter turn)" : "landscape");
}

void DeviceM5StacksTab5::setBrightness(uint8_t value) {
  g_brightness = value;

  if (!g_display_ready) {
    return;
  }

  apply_backlight(value);
}

uint8_t DeviceM5StacksTab5::getBrightness() {
  return g_brightness;
}

bool DeviceM5StacksTab5::getTouch(int16_t& x, int16_t& y) {
  if (!g_display_ready) {
    return false;
  }

  m5gfx::touch_point_t tp;
  if (!M5.Display.getTouch(&tp, 1)) {
    return false;
  }

  int32_t mapped_x = tp.x;
  int32_t mapped_y = tp.y;
  if (mapped_x < 0) mapped_x = 0;
  if (mapped_y < 0) mapped_y = 0;
  if (mapped_x >= kLogicalWidth) mapped_x = kLogicalWidth - 1;
  if (mapped_y >= kLogicalHeight) mapped_y = kLogicalHeight - 1;

  x = static_cast<int16_t>(mapped_x);
  y = static_cast<int16_t>(mapped_y);
  return true;
}

void DeviceM5StacksTab5::displaySleep() {
  if (!g_display_ready) {
    return;
  }

  M5.Display.waitDMA();
  // Keep the Tab5 panel/touch controller awake. Full display sleep stops
  // touch wake on this device, so sleep mode only blanks the backlight.
  apply_backlight(0);
}

void DeviceM5StacksTab5::displayWake() {
  if (!g_display_ready) {
    return;
  }

  M5.Display.wakeup();
  apply_backlight(g_brightness);
}

void DeviceM5StacksTab5::displayWakeDark() {
  if (!g_display_ready) {
    return;
  }

  M5.Display.wakeup();
  apply_backlight(0);
}

void DeviceM5StacksTab5::displayPowerSaveOn() {
  if (!g_display_ready) {
    return;
  }

  M5.Display.waitDMA();
  // Tab5 touch wake only works while the display controller stays awake.
  // Power save therefore means backlight off, not panel sleep/powerSaveOn.
  apply_backlight(0);
  M5.Display.waitDMA();
}

void DeviceM5StacksTab5::displayPowerSaveOff() {
  if (!g_display_ready) {
    return;
  }

  M5.Display.waitDMA();
  apply_backlight(g_brightness);
}

// Also the last flush of a frame (display_manager commit_display_if_last): a
// frame drawn out of sight is shown now.
void DeviceM5StacksTab5::displayWaitDisplay() {
  if (!g_display_ready) {
    return;
  }

  M5.Display.waitDMA();
  show_hidden_frame();
}

// One whole frame drawn out of sight and shown at its last flush
// (show_hidden_frame): a popup changing its color or a new cover comes up in
// one piece; the caller redraws the screen. Not while the camera full screen
// owns the framebuffer.
bool DeviceM5StacksTab5::displayBeginAtomicFrame(const char* reason) {
  (void)reason;
  return begin_hidden_frame();
}

void DeviceM5StacksTab5::prepareForRestart() {
  if (!g_display_ready) {
    return;
  }

  M5.Display.waitDMA();
  M5.Display.fillScreen(0x0000);
  M5.Display.waitDMA();
  apply_backlight(0);
  M5.Display.sleep();
}

bool DeviceM5StacksTab5::initSDCard() {
  if (g_sd_available && SD.cardType() != CARD_NONE) {
    return true;
  }

  const uint32_t now = millis();
  if (g_sd_init_attempted && (now - g_sd_retry_tick_ms) < 1500) {
    return false;
  }
  g_sd_init_attempted = true;
  g_sd_retry_tick_ms = now;

  SD.end();
  SPI.begin(kSdClkPin, kSdMisoPin, kSdMosiPin, kSdCsPin);
  if (!SD.begin(kSdCsPin, SPI, kSdClockHz)) {
    g_sd_available = false;
    Serial.println("[Device/M5StacksTab5] SD card mount failed");
    Serial.flush();
    return false;
  }

  if (SD.cardType() == CARD_NONE) {
    g_sd_available = false;
    Serial.println("[Device/M5StacksTab5] SD card absent after mount");
    Serial.flush();
    SD.end();
    return false;
  }

  g_sd_available = true;
  Serial.printf("[Device/M5StacksTab5] SD card OK, type=%u, size=%llu MB\n",
                static_cast<unsigned>(SD.cardType()),
                static_cast<unsigned long long>(SD.cardSize() / (1024ULL * 1024ULL)));
  Serial.flush();
  return true;
}

bool DeviceM5StacksTab5::storageReady() {
  return g_littlefs_ready;
}

fs::FS& DeviceM5StacksTab5::storageFS() {
  return LittleFS;
}

bool DeviceM5StacksTab5::sdReady() {
  return initSDCard();
}

fs::FS& DeviceM5StacksTab5::sdFS() {
  return SD;
}

bool DeviceM5StacksTab5::suspendSDCardForNetworkTransition() {
  const bool was_mounted = g_sd_available && SD.cardType() != CARD_NONE;
  if (!was_mounted) return false;

  SD.end();
  g_sd_available = false;
  g_sd_init_attempted = false;
  Serial.println("[Device/M5StacksTab5] SD card suspended for network transition");
  return true;
}

bool DeviceM5StacksTab5::resumeSDCardAfterNetworkTransition() {
  g_sd_available = false;
  g_sd_init_attempted = false;
  const bool mounted = initSDCard();
  Serial.printf("[Device/M5StacksTab5] SD card remount after network transition: %s\n",
                mounted ? "OK" : "failed");
  return mounted;
}

bool DeviceM5StacksTab5::initLittleFS() {
  if (g_littlefs_ready) {
    return true;
  }
  if (!LittleFS.begin(true, "/littlefs", 10, "spiffs")) {
    Serial.println("[Device/M5StacksTab5] LittleFS mount failed");
    return false;
  }
  g_littlefs_ready = true;
  Serial.printf("[Device/M5StacksTab5] LittleFS ready, total=%u, used=%u\n",
                static_cast<unsigned>(LittleFS.totalBytes()),
                static_cast<unsigned>(LittleFS.usedBytes()));
  return true;
}

static bool copyFile(fs::FS& srcFS, fs::FS& dstFS, const char* path) {
  File src = srcFS.open(path, FILE_READ);
  if (!src) {
    return false;
  }
  File dst = dstFS.open(path, FILE_WRITE);
  if (!dst) {
    src.close();
    return false;
  }
  uint8_t buf[512];
  while (src.available()) {
    const size_t n = src.read(buf, sizeof(buf));
    if (n == 0) break;
    dst.write(buf, n);
  }
  dst.close();
  src.close();
  return true;
}

static void copyDirectory(fs::FS& srcFS, fs::FS& dstFS, const char* dirPath) {
  File dir = srcFS.open(dirPath);
  if (!dir || !dir.isDirectory()) {
    return;
  }
  dstFS.mkdir(dirPath);
  File entry = dir.openNextFile();
  while (entry) {
    String fullPath = String(dirPath) + "/" + entry.name();
    if (entry.isDirectory()) {
      copyDirectory(srcFS, dstFS, fullPath.c_str());
    } else {
      copyFile(srcFS, dstFS, fullPath.c_str());
      Serial.printf("[Storage] Migrated: %s (%u bytes)\n", fullPath.c_str(),
                    static_cast<unsigned>(entry.size()));
    }
    entry = dir.openNextFile();
  }
}

void DeviceM5StacksTab5::migrateStorageFromSD() {
  if (!g_littlefs_ready) {
    return;
  }
  if (LittleFS.exists("/_migrated")) {
    return;
  }

  LittleFS.mkdir("/_tile_grids");
  LittleFS.mkdir("/_tile_links");

  if (initSDCard()) {
    Serial.println("[Storage] Migrating data from SD to LittleFS...");
    copyDirectory(SD, LittleFS, "/_tile_grids");
    copyDirectory(SD, LittleFS, "/_tile_links");
    Serial.println("[Storage] Migration complete");
  } else {
    Serial.println("[Storage] No SD card, starting fresh");
  }

  File flag = LittleFS.open("/_migrated", FILE_WRITE);
  if (flag) {
    flag.print("1");
    flag.close();
  }
}

#endif
