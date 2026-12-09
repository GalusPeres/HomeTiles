#include "src/devices/guition_jc8012p4a1_v2/device_guition_jc8012p4a1_v2.h"

#include "src/devices/device_select.h"

#if defined(DEVICE_GUITION_JC8012P4A1_V2)

#include <Arduino.h>
#include <LittleFS.h>
#include <cmath>
#include <cstring>
#include <utility>
#include <driver/gpio.h>
#include <driver/ledc.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_ldo_regulator.h>
#include <esp_timer.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_vendor.h>
#include <esp_lcd_mipi_dsi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <driver/ppa.h>
#include <hal/lcd_types.h>

#include "src/core/display/display_flush_gate.h"
#include "src/devices/common/p4_dsi_ui_ppa.h"
#include "src/devices/common/p4_dsi_camera_presenter.h"
#include "src/devices/common/p4_dsi_cpu_rotate.h"
#include "src/devices/common/p4_dsi_refresh_sync.h"
#include "src/devices/common/touch_one_euro.h"
#include "src/devices/guition_jc8012p4a1_v2/vendor/displays_config.h"
#include "src/devices/guition_jc8012p4a1_v2/vendor/gsl3680_touch.h"
#include "src/devices/guition_jc8012p4a1_v2/vendor/guition_sdmmc.h"
#include "src/devices/guition_jc8012p4a1_v2/vendor/jd9365_init_cmds.h"
#include "src/devices/waveshare_touch_lcd_8/vendor/jd9365/esp_lcd_jd9365.h"

namespace {

constexpr gpio_num_t kBacklightPin = GPIO_NUM_23;
constexpr ledc_channel_t kBacklightChannel = LEDC_CHANNEL_0;
constexpr ledc_timer_t kBacklightTimer = LEDC_TIMER_1;
constexpr uint32_t kBacklightFreq = 20000;
constexpr ledc_timer_bit_t kBacklightBits = LEDC_TIMER_10_BIT;
constexpr bool kBacklightActiveLow = false;
constexpr uint8_t kBacklightInputMin = 121;
constexpr uint8_t kBacklightInputMax = 255;
constexpr uint32_t kBootBlackWarmupMs = 90;
constexpr uint32_t kBootBlackGapMs = 60;
constexpr uint32_t kPanelLaneCount = 2;
constexpr uint32_t kPanelFrameBufferCount = 2;
constexpr size_t kFillChunkRows = 40;
constexpr uintptr_t kCacheLineSize = 64;
// The largest span flush_framebuffer_rect writes back in one call (about 40
// framebuffer rows).
constexpr size_t kSingleWritebackMaxBytes = 64 * 1024;
constexpr uint32_t kPpaPreviewTimeoutMs = 200;
constexpr uint32_t kPpaPreviewGraceMs = 800;
constexpr uint8_t kTouchReleaseDebounceReads = 0;
constexpr uint8_t kTouchSamplePointCount = 2;
constexpr uint8_t kInvalidTouchTrackId = 0xFF;

esp_lcd_dsi_bus_handle_t g_dsi_bus = nullptr;
esp_lcd_panel_io_handle_t g_panel_io = nullptr;
esp_lcd_panel_handle_t g_panel = nullptr;
esp_lcd_touch_handle_t g_touch = nullptr;
esp_ldo_channel_handle_t g_mipi_phy_ldo = nullptr;
p4_dsi_ui_ppa::Client g_ui_ppa("Guition JC8012P4A1 V2");
SemaphoreHandle_t g_transfer_done = nullptr;
SemaphoreHandle_t g_refresh_done = nullptr;
// When the panel finished its last frame and how long one frame takes, both
// in microseconds (the low 32 bits: one word, read whole from the UI task).
volatile uint32_t g_last_refresh_us = 0;
volatile uint32_t g_refresh_period_us = 0;
#if defined(HOMETILES_ISSUE38_BETA)
void wait_for_panel_readout(int32_t first_row, int32_t rows);
void note_small_copy(int32_t rows, uint32_t copy_us);
#endif

bool g_pmic_ready = false;
uint16_t* g_rotate_buf = nullptr;
size_t g_rotate_buf_pixels = 0;
uint16_t* g_panel_fbs[kPanelFrameBufferCount] = {nullptr};
bool g_panel_fb_ready = false;
p4_dsi_camera_presenter::Presenter g_camera_presenter;
bool g_frame_dirty = false;
int32_t g_dirty_x1 = 0;
int32_t g_dirty_y1 = 0;
int32_t g_dirty_x2 = 0;
int32_t g_dirty_y2 = 0;

uint8_t g_brightness = 200;
bool g_backlight_ready = false;
bool g_littlefs_ready = false;
bool g_sd_available = false;
bool g_sd_init_attempted = false;
uint32_t g_sd_retry_tick_ms = 0;
// A failed mount is not retried until the next restart (issue #55). The
// card shares the SDMMC controller with the C6 Wi-Fi link on slot 1; a
// failed mount's cleanup reset the controller under it, and the next Wi-Fi
// transfer crashed the panel (Web Admin asked for the card every few
// seconds). The boot attempt runs before Wi-Fi starts. Without a
// card-detect pin a missing card and a failing one look the same, so a
// card inserted later needs a restart.
bool g_sd_mount_failed = false;
uint8_t g_rotation = DeviceGuitionJC8012P4A1V2::kProfile.rotation_default;
bool g_touch_active = false;
uint8_t g_touch_release_reads = 0;
int32_t g_touch_stable_x = 0;
int32_t g_touch_stable_y = 0;
// The newest point, reported with the next read (getTouch).
int32_t g_touch_next_x = 0;
int32_t g_touch_next_y = 0;
// The touch point's smoothing per axis and the time of the last read.
TouchOneEuro g_touch_filter_x;
TouchOneEuro g_touch_filter_y;
uint32_t g_touch_last_ms = 0;
uint8_t g_touch_active_track_id = kInvalidTouchTrackId;

void log_step(const char* message) {
  Serial.print("[Device/Guition JC8012P4A1 V2] ");
  Serial.println(message);
  Serial.flush();
}

bool IRAM_ATTR on_color_trans_done(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*, void* user_ctx) {
  SemaphoreHandle_t sem = static_cast<SemaphoreHandle_t>(user_ctx);
  if (!sem) {
    return false;
  }

  BaseType_t high_task_woken = pdFALSE;
  xSemaphoreGiveFromISR(sem, &high_task_woken);
  return high_task_woken == pdTRUE;
}

bool IRAM_ATTR on_refresh_done(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*, void*) {
  const uint32_t now_us = static_cast<uint32_t>(esp_timer_get_time());
  const uint32_t period_us = now_us - g_last_refresh_us;
  if (period_us > 10000 && period_us < 30000) g_refresh_period_us = period_us;
  g_last_refresh_us = now_us;
  if (!g_refresh_done) {
    return false;
  }

  BaseType_t high_task_woken = pdFALSE;
  xSemaphoreGiveFromISR(g_refresh_done, &high_task_woken);
  return high_task_woken == pdTRUE;
}

void note_ppa_fault() {
  g_ui_ppa.noteFault();
}

void drain_transfer_signal() {
  if (!g_transfer_done) {
    return;
  }
  while (xSemaphoreTake(g_transfer_done, 0) == pdTRUE) {
  }
}

void wait_transfer_done(size_t pixels) {
  if (!g_transfer_done) {
    return;
  }

  const TickType_t timeout = pdMS_TO_TICKS(pixels >= 32768 ? 250 : 50);
  if (xSemaphoreTake(g_transfer_done, timeout) != pdTRUE) {
    Serial.printf("[Device/Guition JC8012P4A1 V2] draw transfer timeout (%u px)\n",
                  static_cast<unsigned>(pixels));
  }
}

void drain_refresh_signal() {
  if (!g_refresh_done) {
    return;
  }
  while (xSemaphoreTake(g_refresh_done, 0) == pdTRUE) {
  }
}

void wait_refresh_done() {
  if (!g_refresh_done) {
    return;
  }

  if (xSemaphoreTake(g_refresh_done, pdMS_TO_TICKS(50)) != pdTRUE) {
    Serial.println("[Device/Guition JC8012P4A1 V2] refresh timeout");
  }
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

bool ensure_rotate_buffer(size_t pixels) {
  if (pixels == 0) {
    return false;
  }
  if (g_rotate_buf && g_rotate_buf_pixels >= pixels) {
    return true;
  }

  if (g_rotate_buf) {
    heap_caps_free(g_rotate_buf);
    g_rotate_buf = nullptr;
    g_rotate_buf_pixels = 0;
  }

  const size_t bytes = pixels * sizeof(uint16_t);
  g_rotate_buf = static_cast<uint16_t*>(
      heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA));
  if (!g_rotate_buf) {
    g_rotate_buf = static_cast<uint16_t*>(
        heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
  }
  if (!g_rotate_buf) {
    Serial.printf("[Device/Guition JC8012P4A1 V2] Rotate buffer allocation failed (%u bytes)\n",
                  static_cast<unsigned>(bytes));
    return false;
  }

  g_rotate_buf_pixels = pixels;
  return true;
}

bool draw_physical(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
  if (!g_panel || !data || w <= 0 || h <= 0) {
    return false;
  }

  const int32_t panel_w = display_cfg.width;
  const int32_t panel_h = display_cfg.height;
  if (x < 0 || y < 0 || (x + w) > panel_w || (y + h) > panel_h) {
    Serial.printf("[Device/Guition JC8012P4A1 V2] Reject out-of-range draw x=%ld y=%ld w=%ld h=%ld\n",
                  static_cast<long>(x), static_cast<long>(y),
                  static_cast<long>(w), static_cast<long>(h));
    return false;
  }

  drain_transfer_signal();
  flush_cache_for_dma(data, static_cast<size_t>(w) * static_cast<size_t>(h) * sizeof(uint16_t));
  const esp_err_t err = esp_lcd_panel_draw_bitmap(g_panel, x, y, x + w, y + h, data);
  if (err != ESP_OK) {
    Serial.printf("[Device/Guition JC8012P4A1 V2] draw_bitmap failed: %d\n", static_cast<int>(err));
    return false;
  }
  wait_transfer_done(static_cast<size_t>(w) * static_cast<size_t>(h));
  return true;
}

size_t panel_pixel_count() {
  return static_cast<size_t>(display_cfg.width) * static_cast<size_t>(display_cfg.height);
}

size_t panel_frame_bytes() {
  return panel_pixel_count() * sizeof(uint16_t);
}

uint16_t* panel_fb() {
  return g_panel_fb_ready ? g_camera_presenter.activeFramebuffer() : nullptr;
}

void clear_panel_framebuffer(uint16_t color) {
  uint16_t* fb = panel_fb();
  if (!fb) {
    return;
  }

  const size_t pixels = panel_pixel_count();
  if (color == 0) {
    std::memset(fb, 0, panel_frame_bytes());
  } else {
    for (size_t i = 0; i < pixels; ++i) {
      fb[i] = color;
    }
  }
  flush_cache_for_dma(fb, panel_frame_bytes());
  g_frame_dirty = false;
  g_dirty_x1 = 0;
  g_dirty_y1 = 0;
  g_dirty_x2 = 0;
  g_dirty_y2 = 0;
}

void reset_dirty_rect() {
  g_frame_dirty = false;
  g_dirty_x1 = 0;
  g_dirty_y1 = 0;
  g_dirty_x2 = 0;
  g_dirty_y2 = 0;
}

void mark_dirty_rect(int32_t x, int32_t y, int32_t w, int32_t h) {
  if (!g_frame_dirty) {
    g_dirty_x1 = x;
    g_dirty_y1 = y;
    g_dirty_x2 = x + w - 1;
    g_dirty_y2 = y + h - 1;
    g_frame_dirty = true;
    return;
  }

  if (x < g_dirty_x1) g_dirty_x1 = x;
  if (y < g_dirty_y1) g_dirty_y1 = y;
  const int32_t x2 = x + w - 1;
  const int32_t y2 = y + h - 1;
  if (x2 > g_dirty_x2) g_dirty_x2 = x2;
  if (y2 > g_dirty_y2) g_dirty_y2 = y2;
}

void flush_framebuffer_rect(const uint16_t* fb, int32_t x, int32_t y, int32_t w, int32_t h) {
  if (!fb || w <= 0 || h <= 0) {
    return;
  }

  const size_t stride = display_cfg.width;
  const size_t row_bytes = static_cast<size_t>(w) * sizeof(uint16_t);
  const uint16_t* first = fb + (static_cast<size_t>(y) * stride) + static_cast<size_t>(x);
  // A short region (a small UI area turned by the CPU) takes one write-back
  // over its rows' whole span: every esp_cache_msync call costs about 20 us,
  // the clean lines between the rows almost nothing. One call per row cost
  // ~0.3 ms per moving Power flow dot (b536 log: 2.3 flushes, 0.73 ms per
  // frame). Wide regions keep one call per row.
  const size_t span_bytes = ((static_cast<size_t>(h) - 1) * stride + static_cast<size_t>(w)) * sizeof(uint16_t);
  if (h > 1 && span_bytes <= kSingleWritebackMaxBytes) {
    flush_cache_for_dma(first, span_bytes);
    return;
  }
  for (int32_t row = 0; row < h; ++row) {
    flush_cache_for_dma(first + static_cast<size_t>(row) * stride, row_bytes);
  }
}

void invalidate_framebuffer_rect(uint16_t* fb, int32_t x, int32_t y, int32_t w, int32_t h) {
  if (!fb || w <= 0 || h <= 0) {
    return;
  }

  const size_t stride = display_cfg.width;
  const size_t row_bytes = static_cast<size_t>(w) * sizeof(uint16_t);
  for (int32_t row = 0; row < h; ++row) {
    uint16_t* row_ptr = fb + (static_cast<size_t>(y + row) * stride) + static_cast<size_t>(x);
    const uintptr_t start = reinterpret_cast<uintptr_t>(row_ptr);
    const uintptr_t aligned_start = start & ~(kCacheLineSize - 1);
    const uintptr_t end = start + row_bytes;
    const uintptr_t aligned_end = (end + kCacheLineSize - 1) & ~(kCacheLineSize - 1);
    if (aligned_end <= aligned_start) {
      continue;
    }
    esp_cache_msync(reinterpret_cast<void*>(aligned_start),
                    aligned_end - aligned_start,
                    ESP_CACHE_MSYNC_FLAG_DIR_M2C |
                        ESP_CACHE_MSYNC_FLAG_INVALIDATE |
                        ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
  }
}

void copy_rect_to_fb(uint16_t* dst, int32_t x, int32_t y, int32_t w, int32_t h,
                     const uint16_t* src) {
  if (!dst || !src || w <= 0 || h <= 0) {
    return;
  }

  const size_t stride = display_cfg.width;
  const size_t row_bytes = static_cast<size_t>(w) * sizeof(uint16_t);
  for (int32_t row = 0; row < h; ++row) {
    std::memcpy(dst + (static_cast<size_t>(y + row) * stride) + static_cast<size_t>(x),
                src + static_cast<size_t>(row) * static_cast<size_t>(w),
                row_bytes);
  }
  flush_framebuffer_rect(dst, x, y, w, h);
}

bool init_panel_framebuffer() {
  if (!g_panel) {
    return false;
  }

  void* fb0 = nullptr;
  void* fb1 = nullptr;
  const esp_err_t err = esp_lcd_dpi_panel_get_frame_buffer(g_panel,
                                                           kPanelFrameBufferCount,
                                                           &fb0, &fb1);
  if (err != ESP_OK || !fb0 || !fb1) {
    Serial.printf("[Device/Guition JC8012P4A1 V2] Panel framebuffers unavailable err=%d fb0=%p fb1=%p\n",
                  static_cast<int>(err), fb0, fb1);
    g_panel_fb_ready = false;
    return false;
  }

  g_panel_fbs[0] = static_cast<uint16_t*>(fb0);
  g_panel_fbs[1] = static_cast<uint16_t*>(fb1);
  const p4_dsi_camera_presenter::Config presenter_config{
      display_cfg.width,
      display_cfg.height,
      p4_dsi_camera_presenter::Transform::Portrait90Or270,
      kPpaPreviewTimeoutMs,
      kPpaPreviewGraceMs,
      "GuitionJC8012P4A1V2",
  };
  g_panel_fb_ready = g_camera_presenter.init(
      presenter_config, g_panel, g_refresh_done, g_panel_fbs[0],
      g_panel_fbs[1]);
  if (!g_panel_fb_ready) {
    Serial.println(
        "[Device/Guition JC8012P4A1 V2] Shared camera presenter init failed");
    return false;
  }
#if defined(HOMETILES_ISSUE38_BETA)
  // The upright layout's writes wait for the panel's read-out like the
  // landscape layout's small areas.
  g_camera_presenter.setWriteTiming(wait_for_panel_readout, note_small_copy);
#endif
  reset_dirty_rect();
  Serial.printf("[Device/Guition JC8012P4A1 V2] Panel framebuffers OK fb0=%p fb1=%p\n",
                fb0, fb1);
  return true;
}

bool write_physical_to_panel(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
  if (!g_panel_fb_ready || !data || w <= 0 || h <= 0) {
    return false;
  }

  const int32_t panel_w = display_cfg.width;
  const int32_t panel_h = display_cfg.height;
  if (x < 0 || y < 0 || (x + w) > panel_w || (y + h) > panel_h) {
    Serial.printf("[Device/Guition JC8012P4A1 V2] Reject out-of-range framebuffer draw x=%ld y=%ld w=%ld h=%ld\n",
                  static_cast<long>(x), static_cast<long>(y),
                  static_cast<long>(w), static_cast<long>(h));
    return false;
  }

  uint16_t* fb = panel_fb();
  if (!fb) {
    return false;
  }

  copy_rect_to_fb(fb, x, y, w, h, data);
  mark_dirty_rect(x, y, w, h);
  g_camera_presenter.noteUiWrite(x, y, w, h, false);
  return true;
}

#if defined(HOMETILES_ISSUE38_BETA)
// Trial in local test builds (p4_dsi_refresh_sync.h): a small area turned by
// the CPU waits until the panel's read-out is clear of its rows, and is then
// turned and written back at once. The wait comes before the turn: turned
// pixels lie in the cache, and lines the cache gives up on its own reach the
// framebuffer early; with the wait behind the turn they showed as short
// vertical strokes in the dragged brightness bar (b751 on the V2). The time
// for turn and write-back is measured, not assumed. One line every five
// seconds of use says how often and how long it waited.
uint32_t g_small_copy_us_per_row = 40;

void note_small_copy(int32_t rows, uint32_t copy_us) {
  if (rows <= 0) return;
  const uint32_t per_row = copy_us / static_cast<uint32_t>(rows) + 1;
  // Rises at once, falls slowly: a copy that took longer must not be cut short.
  g_small_copy_us_per_row = per_row > g_small_copy_us_per_row
      ? per_row : (g_small_copy_us_per_row * 7 + per_row) / 8;
}

void wait_for_panel_readout(int32_t first_row, int32_t rows) {
  // A frame drawn out of sight is not read by the panel.
  if (g_camera_presenter.hiddenUi()) return;
  constexpr uint32_t kLongestWaitUs = 8000;
  static uint32_t copies = 0, waits = 0, skipped = 0, waited_us = 0, longest_us = 0, report_ms = 0;
  const uint32_t period_us = g_refresh_period_us;
  const uint32_t phase_us = static_cast<uint32_t>(esp_timer_get_time()) - g_last_refresh_us;
  if (period_us == 0 || phase_us > 2 * period_us || first_row < 0 || rows <= 0) return;
  const uint32_t wait_us = p4_dsi_refresh_sync::wait_before_copy_us(
      phase_us, period_us, display_cfg.height, static_cast<uint32_t>(first_row),
      static_cast<uint32_t>(first_row + rows - 1), static_cast<uint32_t>(rows) * g_small_copy_us_per_row);
  ++copies;
  if (wait_us > kLongestWaitUs) {
    ++skipped;
  } else if (wait_us > 0) {
    ++waits;
    waited_us += wait_us;
    if (wait_us > longest_us) longest_us = wait_us;
    delayMicroseconds(wait_us);
  }
  const uint32_t now_ms = millis();
  if (now_ms - report_ms < 5000) return;
  report_ms = now_ms;
  Serial.printf("[Device/Guition JC8012P4A1 V2] Small writes: %lu, waited %lu (avg %lu us, max %lu us), too long %lu, copy %lu us per row, frame %lu us\n",
                static_cast<unsigned long>(copies), static_cast<unsigned long>(waits),
                static_cast<unsigned long>(waits ? waited_us / waits : 0), static_cast<unsigned long>(longest_us),
                static_cast<unsigned long>(skipped), static_cast<unsigned long>(g_small_copy_us_per_row),
                static_cast<unsigned long>(period_us));
  copies = waits = skipped = waited_us = longest_us = 0;
}
#endif

bool draw_landscape_area(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
  if (!data || w <= 0 || h <= 0) {
    return false;
  }

  const int32_t logical_w = display_cfg.height;
  const int32_t logical_h = display_cfg.width;
  if (x < 0 || y < 0 || (x + w) > logical_w || (y + h) > logical_h) {
    Serial.printf("[Device/Guition JC8012P4A1 V2] Reject out-of-range landscape draw x=%ld y=%ld w=%ld h=%ld\n",
                  static_cast<long>(x), static_cast<long>(y),
                  static_cast<long>(w), static_cast<long>(h));
    return false;
  }

  int32_t dst_x = 0;
  int32_t dst_y = 0;
  const int32_t dst_w = h;
  const int32_t dst_h = w;
  if (g_rotation & 0x02) {
    dst_x = y;
    dst_y = logical_w - x - w;
  } else {
    dst_x = logical_h - y - h;
    dst_y = x;
  }

  // Use the established wide-band PPA policy from the Waveshare 8-inch driver.
  // Small regions keep the existing CPU path and its exact panel geometry.
  const auto ppa_result = g_ui_ppa.rotate(
      g_camera_presenter, display_cfg.width, display_cfg.height,
      x, y, w, h, data, g_rotation);
  if (ppa_result == p4_dsi_ui_ppa::Result::Drawn) {
    mark_dirty_rect(dst_x, dst_y, dst_w, dst_h);
    return true;
  }
  if (ppa_result == p4_dsi_ui_ppa::Result::Failed) return false;

  // Small regions: rotate straight into the panel framebuffer
  // (p4_dsi_cpu_rotate.h) instead of through the PSRAM rotate buffer.
  if (g_panel_fb_ready) {
    if (uint16_t* fb = panel_fb()) {
#if defined(HOMETILES_ISSUE38_BETA)
      wait_for_panel_readout(dst_y, dst_h);
      const uint32_t copy_start_us = static_cast<uint32_t>(esp_timer_get_time());
#endif
      p4_dsi_cpu_rotate::rotate_into(fb, display_cfg.width, dst_x, dst_y, w, h,
                                     data, (g_rotation & 0x02) != 0);
      flush_framebuffer_rect(fb, dst_x, dst_y, dst_w, dst_h);
#if defined(HOMETILES_ISSUE38_BETA)
      note_small_copy(dst_h, static_cast<uint32_t>(esp_timer_get_time()) - copy_start_us);
#endif
      mark_dirty_rect(dst_x, dst_y, dst_w, dst_h);
      g_camera_presenter.noteUiWrite(dst_x, dst_y, dst_w, dst_h, false);
      return true;
    }
  }

  const size_t pixel_count = static_cast<size_t>(w) * static_cast<size_t>(h);
  if (!ensure_rotate_buffer(pixel_count)) {
    return false;
  }

  if (g_rotation & 0x02) {
    for (int32_t sy = 0; sy < h; ++sy) {
      const uint16_t* src_row = data + static_cast<size_t>(sy) * w;
      for (int32_t sx = 0; sx < w; ++sx) {
        g_rotate_buf[static_cast<size_t>(w - 1 - sx) * h + sy] = src_row[sx];
      }
    }
  } else {
    for (int32_t sy = 0; sy < h; ++sy) {
      const uint16_t* src_row = data + static_cast<size_t>(sy) * w;
      for (int32_t sx = 0; sx < w; ++sx) {
        g_rotate_buf[static_cast<size_t>(sx) * h + (h - 1 - sy)] = src_row[sx];
      }
    }
  }

  if (write_physical_to_panel(dst_x, dst_y, dst_w, dst_h, g_rotate_buf)) {
    return true;
  }

  return draw_physical(dst_x, dst_y, dst_w, dst_h, g_rotate_buf);
}

void hold_panel_reset_low() {
  if (display_cfg.lcd_rst < 0) {
    return;
  }

  const gpio_num_t rst_pin = static_cast<gpio_num_t>(display_cfg.lcd_rst);
  gpio_set_direction(rst_pin, GPIO_MODE_OUTPUT);
  gpio_set_level(rst_pin, 0);
}

void apply_backlight(uint8_t value) {
  if (!g_backlight_ready) {
    return;
  }

  uint32_t brightness_percent = 0;
  if (value == 0) {
    brightness_percent = 0;
  } else if (value <= kBacklightInputMin) {
    brightness_percent = 1;
  } else if (value >= kBacklightInputMax) {
    brightness_percent = 100;
  } else {
    const uint32_t span = static_cast<uint32_t>(kBacklightInputMax - kBacklightInputMin);
    brightness_percent =
        1u + ((static_cast<uint32_t>(value - kBacklightInputMin) * 99u) + (span / 2u)) / span;
  }

  constexpr uint32_t kMaxDuty = (1u << 10) - 1u;
  // Guition's BSP drives the active-high backlight with a 10-bit duty value
  // calculated from an integer percentage.
  uint32_t duty = (brightness_percent * kMaxDuty) / 100u;
  if (kBacklightActiveLow) {
    duty = kMaxDuty - duty;
  }

  ledc_set_duty(LEDC_LOW_SPEED_MODE, kBacklightChannel, duty);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, kBacklightChannel);
}

bool init_backlight() {
  if (g_backlight_ready) {
    return true;
  }

  gpio_set_direction(kBacklightPin, GPIO_MODE_OUTPUT);
  gpio_set_level(kBacklightPin, kBacklightActiveLow ? 1 : 0);

  ledc_timer_config_t timer_cfg = {};
  timer_cfg.speed_mode = LEDC_LOW_SPEED_MODE;
  timer_cfg.timer_num = kBacklightTimer;
  timer_cfg.duty_resolution = kBacklightBits;
  timer_cfg.freq_hz = kBacklightFreq;
  timer_cfg.clk_cfg = LEDC_AUTO_CLK;
  if (ledc_timer_config(&timer_cfg) != ESP_OK) {
    Serial.println("[Device/Guition JC8012P4A1 V2] Backlight timer init failed");
    return false;
  }

  ledc_channel_config_t ch_cfg = {};
  ch_cfg.speed_mode = LEDC_LOW_SPEED_MODE;
  ch_cfg.channel = kBacklightChannel;
  ch_cfg.timer_sel = kBacklightTimer;
  ch_cfg.gpio_num = kBacklightPin;
  ch_cfg.duty = kBacklightActiveLow ? ((1u << 10) - 1u) : 0;
  ch_cfg.hpoint = 0;
  if (ledc_channel_config(&ch_cfg) != ESP_OK) {
    Serial.println("[Device/Guition JC8012P4A1 V2] Backlight channel init failed");
    return false;
  }

  g_backlight_ready = true;
  apply_backlight(0);
  return true;
}

bool init_pmic() {
  if (g_pmic_ready) {
    return true;
  }

  g_pmic_ready = true;
  return true;
}

bool init_mipi_phy_power() {
  if (g_mipi_phy_ldo) {
    return true;
  }

  esp_ldo_channel_config_t ldo_cfg = {};
  ldo_cfg.chan_id = 3;
  ldo_cfg.voltage_mv = 2500;

  log_step("MIPI PHY LDO init start");
  const esp_err_t err = esp_ldo_acquire_channel(&ldo_cfg, &g_mipi_phy_ldo);
  if (err != ESP_OK) {
    Serial.printf("[Device/Guition JC8012P4A1 V2] MIPI PHY LDO init failed err=%d\n",
                  static_cast<int>(err));
    return false;
  }
  log_step("MIPI PHY LDO init OK");
  return true;
}

bool init_display() {
  if (g_panel) {
    return true;
  }
  if (!init_pmic()) {
    return false;
  }
  if (!init_mipi_phy_power()) {
    return false;
  }

  log_step("Allocating transfer semaphore");
  g_transfer_done = xSemaphoreCreateBinary();
  g_refresh_done = xSemaphoreCreateBinary();
  if (!g_transfer_done || !g_refresh_done) {
    Serial.println("[Device/Guition JC8012P4A1 V2] Transfer semaphore allocation failed");
    return false;
  }
  log_step("Transfer semaphore OK");

  esp_lcd_dsi_bus_config_t bus_cfg = {};
  bus_cfg.bus_id = 0;
  bus_cfg.num_data_lanes = kPanelLaneCount;
#if CONFIG_ESP_REV_MIN_FULL >= 300
  // The V3 board is this board with ESP32-P4 v3 silicon. v3.x builds accept
  // XTAL/APLL/CPLL/SPLL/MPLL only; PLL_F20M aborts in the low-level MIPI DSI
  // clock-source switch.
  bus_cfg.phy_clk_src = MIPI_DSI_PHY_PLLREF_CLK_SRC_DEFAULT;
#else
  // Pre-v3 builds accept PLL_F20M/RC_FAST/PLL_F25M only.
  bus_cfg.phy_clk_src = MIPI_DSI_PHY_PLLREF_CLK_SRC_PLL_F20M;
#endif
  bus_cfg.lane_bit_rate_mbps = static_cast<float>(display_cfg.lane_bit_rate);
  Serial.printf("[Device/Guition JC8012P4A1 V2] DSI bus init start lane=%u Mbps\n",
                static_cast<unsigned>(display_cfg.lane_bit_rate));
  Serial.flush();
  esp_err_t err = esp_lcd_new_dsi_bus(&bus_cfg, &g_dsi_bus);
  if (err != ESP_OK) {
    Serial.printf("[Device/Guition JC8012P4A1 V2] DSI bus init failed err=%d\n", static_cast<int>(err));
    return false;
  }
  log_step("DSI bus init OK");

  esp_lcd_dbi_io_config_t dbi_cfg = {};
  dbi_cfg.virtual_channel = 0;
  dbi_cfg.lcd_cmd_bits = 8;
  dbi_cfg.lcd_param_bits = 8;
  log_step("DSI DBI IO init start");
  err = esp_lcd_new_panel_io_dbi(g_dsi_bus, &dbi_cfg, &g_panel_io);
  if (err != ESP_OK) {
    Serial.printf("[Device/Guition JC8012P4A1 V2] DSI DBI IO init failed err=%d\n", static_cast<int>(err));
    return false;
  }
  log_step("DSI DBI IO init OK");

  esp_lcd_dpi_panel_config_t dpi_cfg = {};
  dpi_cfg.virtual_channel = 0;
  dpi_cfg.dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT;
  dpi_cfg.dpi_clock_freq_mhz = static_cast<float>(display_cfg.prefer_speed) / 1000000.0f;
  dpi_cfg.pixel_format = LCD_COLOR_PIXEL_FORMAT_RGB565;
  dpi_cfg.num_fbs = kPanelFrameBufferCount;
  dpi_cfg.video_timing.h_size = display_cfg.width;
  dpi_cfg.video_timing.v_size = display_cfg.height;
  dpi_cfg.video_timing.hsync_pulse_width = display_cfg.hsync_pulse_width;
  dpi_cfg.video_timing.hsync_back_porch = display_cfg.hsync_back_porch;
  dpi_cfg.video_timing.hsync_front_porch = display_cfg.hsync_front_porch;
  dpi_cfg.video_timing.vsync_pulse_width = display_cfg.vsync_pulse_width;
  dpi_cfg.video_timing.vsync_back_porch = display_cfg.vsync_back_porch;
  dpi_cfg.video_timing.vsync_front_porch = display_cfg.vsync_front_porch;
  dpi_cfg.flags.use_dma2d = true;

  jd9365_vendor_config_t vendor_cfg = {};
  vendor_cfg.init_cmds = guition_jc8012p4a1_v2_init_cmds;
  vendor_cfg.init_cmds_size = guition_jc8012p4a1_v2_init_cmds_count;
  vendor_cfg.mipi_config.dsi_bus = g_dsi_bus;
  vendor_cfg.mipi_config.dpi_config = &dpi_cfg;
  vendor_cfg.mipi_config.lane_num = kPanelLaneCount;

  esp_lcd_panel_dev_config_t panel_cfg = {};
  panel_cfg.reset_gpio_num = display_cfg.lcd_rst;
  panel_cfg.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
  panel_cfg.bits_per_pixel = 16;
  panel_cfg.flags.reset_active_high = false;
  panel_cfg.vendor_config = &vendor_cfg;

  log_step("JD9365 panel create start");
  err = esp_lcd_new_panel_jd9365(g_panel_io, &panel_cfg, &g_panel);
  if (err != ESP_OK) {
    Serial.printf("[Device/Guition JC8012P4A1 V2] JD9365 panel create failed err=%d\n", static_cast<int>(err));
    return false;
  }
  log_step("JD9365 panel create OK");

  if (init_panel_framebuffer()) {
    clear_panel_framebuffer(0x0000);
  }

  esp_lcd_dpi_panel_event_callbacks_t cbs = {};
  cbs.on_color_trans_done = on_color_trans_done;
  cbs.on_refresh_done = on_refresh_done;
  log_step("DPI callback register start");
  err = esp_lcd_dpi_panel_register_event_callbacks(g_panel, &cbs, g_transfer_done);
  if (err != ESP_OK) {
    Serial.printf("[Device/Guition JC8012P4A1 V2] DPI callback register failed err=%d\n", static_cast<int>(err));
    return false;
  }
  log_step("DPI callback register OK");

  log_step("Panel reset start");
  err = esp_lcd_panel_reset(g_panel);
  if (err != ESP_OK) {
    Serial.printf("[Device/Guition JC8012P4A1 V2] Panel reset failed err=%d\n", static_cast<int>(err));
    return false;
  }
  log_step("Panel reset OK");

  log_step("Panel init start");
  err = esp_lcd_panel_init(g_panel);
  if (err != ESP_OK) {
    Serial.printf("[Device/Guition JC8012P4A1 V2] Panel init failed err=%d\n", static_cast<int>(err));
    return false;
  }
  log_step("Panel init OK");

  log_step("Panel display on start");
  err = esp_lcd_panel_disp_on_off(g_panel, true);
  if (err != ESP_OK) {
    Serial.printf("[Device/Guition JC8012P4A1 V2] Panel display on failed err=%d\n", static_cast<int>(err));
    return false;
  }
  log_step("Panel display on OK");

  g_ui_ppa.init();

  return true;
}

// The upright layout's wide bands: the PPA copies them into the framebuffer
// like it turns the landscape ones. The CPU copy of a full upright frame took
// 62-87 ms against 6-7 ms plus 15 ms of waiting in landscape (V2 b756
// FrameProbe "flush", user 2026-12-09). False: not upright, or a small area
// the CPU copies (drawUpright).
bool draw_upright_band(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
  if (!g_camera_presenter.upright()) return false;
  return g_ui_ppa.rotate(g_camera_presenter, display_cfg.width, display_cfg.height,
                         x, y, w, h, data, g_rotation, true) == p4_dsi_ui_ppa::Result::Drawn;
}

// A band's PPA rotation runs on while LVGL walks the next band
// (display_flush_gate.h), in the upright layout its PPA copy. The CPU's work
// on small areas stays synchronous in displayPushPixels().
bool async_rotate_begin(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
  if (!data || w <= 0 || h <= 0) return false;
  if (g_camera_presenter.upright()) {
    return g_ui_ppa.rotateBegin(g_camera_presenter, display_cfg.width, display_cfg.height,
                                x, y, w, h, data, g_rotation, true) == p4_dsi_ui_ppa::Result::Drawn;
  }
  const int32_t logical_w = display_cfg.height;
  const int32_t logical_h = display_cfg.width;
  if (x < 0 || y < 0 || (x + w) > logical_w || (y + h) > logical_h) return false;
  if (g_ui_ppa.rotateBegin(g_camera_presenter, display_cfg.width, display_cfg.height,
                           x, y, w, h, data, g_rotation) != p4_dsi_ui_ppa::Result::Drawn) {
    return false;
  }
  // As draw_landscape_area marks a drawn rotation.
  if (g_rotation & 0x02) {
    mark_dirty_rect(y, logical_w - x - w, h, w);
  } else {
    mark_dirty_rect(logical_h - y - h, x, h, w);
  }
  return true;
}

bool async_rotate_done() { return g_ui_ppa.rotateDone(); }

void async_rotate_finish() { g_ui_ppa.rotateFinish(g_camera_presenter); }

bool init_touch() {
  if (g_touch) {
    return true;
  }

  for (uint8_t attempt = 1; attempt <= 3; ++attempt) {
    g_touch = touch_gsl3680_init();
    if (g_touch) {
      return true;
    }
    Serial.printf("[Device/Guition JC8012P4A1 V2] Touch init attempt %u failed\n",
                  static_cast<unsigned>(attempt));
    delay(150);
  }

  if (!g_touch) {
    Serial.println("[Device/Guition JC8012P4A1 V2] Touch init failed");
    return false;
  }

  return true;
}

void ensure_storage_layout() {
  if (!g_littlefs_ready) {
    return;
  }
  LittleFS.mkdir("/_tile_grids");
  LittleFS.mkdir("/_tile_links");
}

}  // namespace

bool DeviceGuitionJC8012P4A1V2::init() {
  Serial.println("[Device/Guition JC8012P4A1 V2] Initialising board...");

  if (!init_backlight()) {
    return false;
  }
  apply_backlight(0);

  if (!init_display()) {
    return false;
  }
  // The display manager puts the gate into LVGL's draw dispatch.
  display_flush_gate::set_backend({async_rotate_begin, async_rotate_done, async_rotate_finish});
  Serial.println("[Device/Guition JC8012P4A1 V2] Display OK");

  if (!init_touch()) {
    Serial.println("[Device/Guition JC8012P4A1 V2] Touch init failed, continuing without touch");
  } else {
    Serial.println("[Device/Guition JC8012P4A1 V2] Touch OK");
  }

  displayFillScreen(0x0000);
  displayWakeDark();
  delay(kBootBlackWarmupMs);
  displaySleep();
  delay(kBootBlackGapMs);
  displayFillScreen(0x0000);
  apply_backlight(0);
  Serial.println("[Device/Guition JC8012P4A1 V2] Init complete");
  return true;
}

void DeviceGuitionJC8012P4A1V2::update() {
}

bool DeviceGuitionJC8012P4A1V2::ppaCooldownActive() {
  return g_ui_ppa.cooldownActive();
}

void DeviceGuitionJC8012P4A1V2::displayPushPixels(int32_t x, int32_t y, int32_t w, int32_t h,
                                         const uint16_t* data) {
  // The upright layout's wide bands go through the PPA.
  if (draw_upright_band(x, y, w, h, data)) return;
  // The upright layout: straight into the panel (the shared way).
  if (g_camera_presenter.upright()) {
    g_camera_presenter.drawUpright(x, y, w, h, data, g_rotation);
    return;
  }
  draw_landscape_area(x, y, w, h, data);
}

void DeviceGuitionJC8012P4A1V2::displayPushPixelsDMA(int32_t x, int32_t y, int32_t w, int32_t h,
                                            const uint16_t* data) {
  displayPushPixels(x, y, w, h, data);
}

bool DeviceGuitionJC8012P4A1V2::displayTryFullFramePreview(
    int32_t x, int32_t y, int32_t w, int32_t h,
    int32_t source_stride, const uint16_t* data, size_t data_size,
    bool byte_swap) {
  const auto runtime = g_ui_ppa.runtime(note_ppa_fault);
  const bool presented = g_camera_presenter.present(
      x, y, w, h, source_stride, data, data_size, byte_swap, g_rotation,
      runtime);
  if (presented) g_ui_ppa.noteSuccess();
  return presented;
}

void DeviceGuitionJC8012P4A1V2::displayEndFullFramePreview() {
  g_camera_presenter.end();
}

bool DeviceGuitionJC8012P4A1V2::displayFullFrameInfo(uint16_t& width,
                                                     uint16_t& height,
                                                     uint16_t& turn_cw) {
  return g_panel_fb_ready &&
         g_camera_presenter.fullFrameInfo(g_rotation, width, height, turn_cw);
}

bool DeviceGuitionJC8012P4A1V2::displayBeginFullFrames() {
  return g_panel_fb_ready && g_camera_presenter.beginFullFrames();
}

uint16_t* DeviceGuitionJC8012P4A1V2::displayAcquireFullFrame(size_t& bytes) {
  bytes = 0;
  return g_panel_fb_ready ? g_camera_presenter.acquireFullFrame(bytes) : nullptr;
}

bool DeviceGuitionJC8012P4A1V2::displaySubmitFullFrame() {
  return g_panel_fb_ready && g_camera_presenter.submitFullFrame();
}

void DeviceGuitionJC8012P4A1V2::displayEndFullFrames() {
  if (g_panel_fb_ready) g_camera_presenter.endFullFrames();
}

void DeviceGuitionJC8012P4A1V2::displayWaitDMA() {
}

void DeviceGuitionJC8012P4A1V2::displayFillScreen(uint16_t color) {
  if (!g_panel) {
    return;
  }

  if (g_panel_fb_ready) {
    uint16_t* buf = panel_fb();
    if (buf) {
      const size_t pixels = panel_pixel_count();
      for (size_t i = 0; i < pixels; ++i) {
        buf[i] = color;
      }
      flush_cache_for_dma(buf, panel_frame_bytes());
      g_camera_presenter.noteUiWrite(
          0, 0, display_cfg.width, display_cfg.height, false);
    }

    reset_dirty_rect();
    return;
  }

  const size_t chunk_pixels = static_cast<size_t>(display_cfg.width) * kFillChunkRows;
  if (!ensure_rotate_buffer(chunk_pixels)) {
    return;
  }

  for (size_t i = 0; i < chunk_pixels; ++i) {
    g_rotate_buf[i] = color;
  }

  for (int32_t y = 0; y < display_cfg.height; y += static_cast<int32_t>(kFillChunkRows)) {
    int32_t rows = static_cast<int32_t>(kFillChunkRows);
    if (y + rows > display_cfg.height) {
      rows = display_cfg.height - y;
    }
    draw_physical(0, y, display_cfg.width, rows, g_rotate_buf);
  }
}

void DeviceGuitionJC8012P4A1V2::displaySetRotation(uint8_t rotation) {
  g_rotation = rotation & 0x03;
}

void DeviceGuitionJC8012P4A1V2::displaySetUpright(bool upright) {
  // The UI and the camera popup's frames without the quarter turn.
  g_camera_presenter.setUpright(upright);
}

void DeviceGuitionJC8012P4A1V2::setBrightness(uint8_t value) {
  g_brightness = value;
  apply_backlight(value);
}

uint8_t DeviceGuitionJC8012P4A1V2::getBrightness() {
  return g_brightness;
}

bool DeviceGuitionJC8012P4A1V2::getTouch(int16_t& x, int16_t& y) {
  if (!g_touch) {
    return false;
  }

  uint16_t px[kTouchSamplePointCount] = {0};
  uint16_t py[kTouchSamplePointCount] = {0};
  uint16_t strength[kTouchSamplePointCount] = {0};
  uint8_t track_ids[kTouchSamplePointCount] = {0};
  uint8_t count = 0;

  esp_lcd_touch_read_data(g_touch);
  const bool touched = esp_lcd_touch_get_coordinates(
      g_touch, px, py, strength, track_ids, &count, kTouchSamplePointCount);
  if (!touched || count == 0) {
    if (g_touch_active && g_touch_release_reads < kTouchReleaseDebounceReads) {
      ++g_touch_release_reads;
      x = static_cast<int16_t>(g_touch_stable_x);
      y = static_cast<int16_t>(g_touch_stable_y);
      return true;
    }
    g_touch_active = false;
    g_touch_release_reads = 0;
    g_touch_active_track_id = kInvalidTouchTrackId;
    return false;
  }

  g_touch_release_reads = 0;

  uint8_t selected = 0;
  bool selected_found = false;
  if (g_touch_active && g_touch_active_track_id != kInvalidTouchTrackId) {
    for (uint8_t i = 0; i < count; ++i) {
      if (track_ids[i] == g_touch_active_track_id) {
        selected = i;
        selected_found = true;
        break;
      }
    }
  }
  if (!selected_found && count > 1) {
    uint16_t best_strength = 0;
    for (uint8_t i = 0; i < count; ++i) {
      if (strength[i] >= best_strength) {
        best_strength = strength[i];
        selected = i;
        selected_found = true;
      }
    }
  }

  g_touch_active_track_id = track_ids[selected];

  int32_t mapped_x = 0;
  int32_t mapped_y = 0;

  const int32_t logical_w = static_cast<int32_t>(display_cfg.height);
  const int32_t logical_h = static_cast<int32_t>(display_cfg.width);

  // The clean GSL3680 driver returns the panel's long and short axes as
  // px=(physical Y) and py=(physical X), matching Espressif's raw scaling.
  // Apply the exact inverse of draw_landscape_area()'s framebuffer rotation.
  // An upright layout turns this landscape point in DisplayManager.
  if (g_rotation & 0x02) {
    mapped_x = logical_w - 1 - static_cast<int32_t>(px[selected]);
    mapped_y = logical_h - 1 - static_cast<int32_t>(py[selected]);
  } else {
    mapped_x = static_cast<int32_t>(px[selected]);
    mapped_y = static_cast<int32_t>(py[selected]);
  }

  if (mapped_x < 0) mapped_x = 0;
  if (mapped_y < 0) mapped_y = 0;
  if (mapped_x >= logical_w) mapped_x = logical_w - 1;
  if (mapped_y >= logical_h) mapped_y = logical_h - 1;

  const uint32_t now = millis();
  const bool fresh = !g_touch_active;
  if (!g_touch_active) {
    g_touch_filter_x.reset(static_cast<float>(mapped_x));
    g_touch_filter_y.reset(static_cast<float>(mapped_y));
    g_touch_stable_x = mapped_x;
    g_touch_stable_y = mapped_y;
    g_touch_active = true;
  } else {
    // The 1-euro filter (touch_one_euro.h) in place of a dead zone: a
    // dragged 5 px dead zone (b566) stopped the jitter but made sliders
    // start late and move in small bursts (user 2026-10-27). Whole pixels
    // with a pixel of hysteresis, so a value resting near a half pixel does
    // not flip between two pixels.
    const float dt_s = static_cast<float>(now - g_touch_last_ms) / 1000.0f;
    const float step_s = dt_s < 0.001f ? 0.001f : dt_s > 0.05f ? 0.05f : dt_s;
    const float fx = g_touch_filter_x.filter(static_cast<float>(mapped_x), step_s);
    const float fy = g_touch_filter_y.filter(static_cast<float>(mapped_y), step_s);
    if (fabsf(fx - static_cast<float>(g_touch_stable_x)) >= 1.0f) {
      g_touch_stable_x = static_cast<int32_t>(lroundf(fx));
    }
    if (fabsf(fy - static_cast<float>(g_touch_stable_y)) >= 1.0f) {
      g_touch_stable_y = static_cast<int32_t>(lroundf(fy));
    }
  }
  g_touch_last_ms = now;

  // One read late (about 9 ms): the newest point waits for the next read,
  // and a finger lifting drops it. The GSL3680 moves its last point before
  // a lift by 2 to 20 px (b564 log, e.g. 648,487 -> 652,489 just before the
  // release), and sliders and the graph cursor kept that as their value.
  const int32_t shown_x = fresh ? g_touch_stable_x : g_touch_next_x;
  const int32_t shown_y = fresh ? g_touch_stable_y : g_touch_next_y;
  g_touch_next_x = g_touch_stable_x;
  g_touch_next_y = g_touch_stable_y;
  x = static_cast<int16_t>(shown_x);
  y = static_cast<int16_t>(shown_y);

  static uint32_t touch_log_counter = 0;
  if (++touch_log_counter % 20 == 1) {
    Serial.printf("[Touch] raw px=%u py=%u mapped x=%d y=%d rot=%u\n",
                  static_cast<unsigned>(px[selected]),
                  static_cast<unsigned>(py[selected]),
                  static_cast<int>(g_touch_stable_x),
                  static_cast<int>(g_touch_stable_y),
                  static_cast<unsigned>(g_rotation));
  }

  return true;
}

void DeviceGuitionJC8012P4A1V2::displaySleep() {
  if (g_panel) {
    esp_lcd_panel_disp_on_off(g_panel, false);
  }
  apply_backlight(0);
}

void DeviceGuitionJC8012P4A1V2::displayWake() {
  if (g_panel) {
    esp_lcd_panel_disp_on_off(g_panel, true);
  }
  apply_backlight(g_brightness);
}

void DeviceGuitionJC8012P4A1V2::displayWakeDark() {
  if (g_panel) {
    esp_lcd_panel_disp_on_off(g_panel, true);
  }
  apply_backlight(0);
}

void DeviceGuitionJC8012P4A1V2::displayPowerSaveOn() {
  displaySleep();
}

void DeviceGuitionJC8012P4A1V2::displayPowerSaveOff() {
  displayWake();
}

// The last flush of a frame (display_manager commit_display_if_last): a frame
// drawn out of sight is shown now.
void DeviceGuitionJC8012P4A1V2::displayWaitDisplay() {
  if (g_panel_fb_ready) g_camera_presenter.showHiddenUi();
}

bool DeviceGuitionJC8012P4A1V2::displayBeginAtomicFrame(const char* reason) {
  (void)reason;
  return g_panel_fb_ready && g_camera_presenter.beginHiddenUi();
}

void DeviceGuitionJC8012P4A1V2::prepareForRestart() {
  if (g_panel) {
    displayFillScreen(0x0000);
    esp_lcd_panel_disp_on_off(g_panel, false);
  }

  hold_panel_reset_low();
  apply_backlight(0);
  ledc_stop(LEDC_LOW_SPEED_MODE, kBacklightChannel, kBacklightActiveLow ? 1u : 0u);
  gpio_set_direction(kBacklightPin, GPIO_MODE_OUTPUT);
  gpio_set_level(kBacklightPin, kBacklightActiveLow ? 1 : 0);
}

bool DeviceGuitionJC8012P4A1V2::initSDCard() {
  if (g_sd_available && GuitionSDMMC.cardType() != GUITION_CARD_NONE) {
    return true;
  }
  if (g_sd_mount_failed) {
    return false;
  }

  const uint32_t now = millis();
  if (g_sd_init_attempted && (now - g_sd_retry_tick_ms) < 1500) {
    return false;
  }
  g_sd_init_attempted = true;
  g_sd_retry_tick_ms = now;

  GuitionSDMMC.end();

  bool mounted = GuitionSDMMC.begin("/sdcard", SDMMC_FREQ_HIGHSPEED, 5);
  if (!mounted) {
    Serial.println("[Device/Guition JC8012P4A1 V2] Retrying SD at default speed");
    mounted = GuitionSDMMC.begin("/sdcard", SDMMC_FREQ_DEFAULT, 5);
  }
  if (!mounted) {
    g_sd_available = false;
    g_sd_mount_failed = true;
    Serial.println("[Device/Guition JC8012P4A1 V2] SD card mount failed; SD stays unavailable until restart");
    return false;
  }

  const GuitionSdCardType card_type = GuitionSDMMC.cardType();
  if (card_type == GUITION_CARD_NONE) {
    g_sd_available = false;
    g_sd_mount_failed = true;
    Serial.println("[Device/Guition JC8012P4A1 V2] SD card absent after mount; SD stays unavailable until restart");
    GuitionSDMMC.end();
    return false;
  }

  g_sd_available = true;
  Serial.printf("[Device/Guition JC8012P4A1 V2] SD card OK, type=%u, size=%llu MB\n",
                static_cast<unsigned>(card_type),
                static_cast<unsigned long long>(GuitionSDMMC.cardSize() / (1024ULL * 1024ULL)));
  return true;
}

bool DeviceGuitionJC8012P4A1V2::storageReady() {
  return g_littlefs_ready;
}

fs::FS& DeviceGuitionJC8012P4A1V2::storageFS() {
  return LittleFS;
}

bool DeviceGuitionJC8012P4A1V2::sdReady() {
  return initSDCard();
}

fs::FS& DeviceGuitionJC8012P4A1V2::sdFS() {
  return GuitionSDMMC;
}

bool DeviceGuitionJC8012P4A1V2::suspendSDCardForNetworkTransition() {
  const bool was_mounted =
      g_sd_available && GuitionSDMMC.cardType() != GUITION_CARD_NONE;
  if (!was_mounted) {
    return false;
  }

  GuitionSDMMC.end();
  g_sd_available = false;
  g_sd_init_attempted = false;
  Serial.println("[Device/Guition JC8012P4A1 V2] SD card suspended for network transition");
  return true;
}

bool DeviceGuitionJC8012P4A1V2::resumeSDCardAfterNetworkTransition() {
  g_sd_available = false;
  g_sd_init_attempted = false;
  const bool mounted = initSDCard();
  Serial.printf("[Device/Guition JC8012P4A1 V2] SD card remount after network transition: %s\n",
                mounted ? "OK" : "failed");
  return mounted;
}

bool DeviceGuitionJC8012P4A1V2::initLittleFS() {
  if (g_littlefs_ready) {
    return true;
  }
  if (!LittleFS.begin(true, "/littlefs", 10, "spiffs")) {
    Serial.println("[Device/Guition JC8012P4A1 V2] LittleFS mount failed");
    return false;
  }
  g_littlefs_ready = true;
  Serial.printf("[Device/Guition JC8012P4A1 V2] LittleFS ready, total=%u, used=%u\n",
                static_cast<unsigned>(LittleFS.totalBytes()),
                static_cast<unsigned>(LittleFS.usedBytes()));
  ensure_storage_layout();
  return true;
}

static bool copy_sd_file_to_littlefs(const char* path) {
  File source = GuitionSDMMC.open(path, FILE_READ);
  if (!source) {
    return false;
  }
  File destination = LittleFS.open(path, FILE_WRITE);
  if (!destination) {
    source.close();
    return false;
  }

  uint8_t buffer[512];
  while (source.available()) {
    const size_t count = source.read(buffer, sizeof(buffer));
    if (count == 0) {
      break;
    }
    destination.write(buffer, count);
  }
  destination.close();
  source.close();
  return true;
}

static void copy_sd_directory_to_littlefs(const char* directory_path) {
  File directory = GuitionSDMMC.open(directory_path);
  if (!directory || !directory.isDirectory()) {
    return;
  }

  LittleFS.mkdir(directory_path);
  File entry = directory.openNextFile();
  while (entry) {
    const String full_path = String(directory_path) + "/" + entry.name();
    if (entry.isDirectory()) {
      copy_sd_directory_to_littlefs(full_path.c_str());
    } else if (copy_sd_file_to_littlefs(full_path.c_str())) {
      Serial.printf("[Storage] Migrated: %s (%u bytes)\n",
                    full_path.c_str(),
                    static_cast<unsigned>(entry.size()));
    }
    entry = directory.openNextFile();
  }
}

void DeviceGuitionJC8012P4A1V2::migrateStorageFromSD() {
  if (!initLittleFS()) {
    return;
  }
  if (LittleFS.exists("/_migrated")) {
    return;
  }

  LittleFS.mkdir("/_tile_grids");
  LittleFS.mkdir("/_tile_links");

  if (initSDCard()) {
    Serial.println("[Storage] Migrating data from SD to LittleFS...");
    copy_sd_directory_to_littlefs("/_tile_grids");
    copy_sd_directory_to_littlefs("/_tile_links");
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

#endif  // defined(DEVICE_GUITION_JC8012P4A1_V2)
