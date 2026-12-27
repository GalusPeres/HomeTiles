#include "p4_dsi_ui_ppa.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <Arduino.h>
#include <esp_cache.h>
#include "src/core/display/display_flush_gate.h"
#include "src/core/display/dma2d_arbiter.h"
#include "src/devices/common/p4_dsi_slide_engine.h"

namespace p4_dsi_ui_ppa {
namespace {

constexpr uint32_t kPpaRotateTimeoutMs = 200;
constexpr uint32_t kPpaPreviewGraceMs = 800;
constexpr uint32_t kPpaFaultCooldownMs = 1200;
constexpr uint32_t kPpaReinitRetryMs = 1000;
constexpr uint8_t kPpaFaultsBeforeReset = 2;
constexpr uintptr_t kCacheLineSize = 64;
// The PPA SRM engine can only rotate WIDE bands out of the fast SRAM draw
// buffer. A narrower partial flush stalls it, and a stalled non-blocking
// rotate then holds the engine's single pending slot ("ppa_srm: exceed
// maximum pending transactions"); noteFault() heals that, but it still costs
// a cooldown, so the known jammer stays off the PPA entirely. That jammer is
// the scrolling media-title band: a media tile is capped to 3x3 cells, so
// its widest possible title is 3*168 + 2*16 = 536 px (MEDIA_TILE_MAX_SPAN).
// The popup bands that DO want the PPA are wider: forecast/energy charts are
// 752 px, popup cards 792 px, full-screen repaints 1280 px. So the gate sits
// between them; 600 leaves margin on both sides. History (Waveshare 8-inch):
// 256 let the title jam the engine (display slow forever); 768 pushed the
// 752 px charts onto the CPU (popups felt sluggish).
constexpr int32_t kPpaMinRotateWidth = 600;
// LVGL scrolling can expose full-width dirty strips only a few rows tall.
// Those stay on the CPU: the ESP32-P4 can accept a tiny SRM transaction
// without ever producing the completion callback (issue #190: 676x3, 731x7
// and 996x7 strips restarted a Waveshare 10.1).
constexpr int32_t kPpaMinRotateHeight = 8;

bool IRAM_ATTR on_ppa_trans_done(ppa_client_handle_t, ppa_event_data_t*,
                                void* user_data) {
  auto sem = static_cast<SemaphoreHandle_t>(user_data);
  if (!sem) return false;
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(sem, &woken);
  return woken == pdTRUE;
}

}  // namespace

bool Client::cooldownActive() const {
  return cooldown_until_ms_ != 0 &&
         static_cast<int32_t>(millis() - cooldown_until_ms_) < 0;
}

void Client::pauseFor(uint32_t duration_ms) {
  if (!duration_ms) return;
  const uint32_t until = millis() + duration_ms;
  if (!cooldown_until_ms_ ||
      static_cast<int32_t>(until - cooldown_until_ms_) > 0) {
    cooldown_until_ms_ = until;
  }
}

void Client::scheduleReinit() {
  reset_pending_ = true;
  reinit_at_ms_ = millis() + kPpaReinitRetryMs;
  if (!reinit_at_ms_) reinit_at_ms_ = 1;
}

void Client::init() {
  reset(true);
}

void Client::reset(bool initial) {
  async_ready_ = false;
  reset_pending_ = true;
  if (handle_) {
    const esp_err_t err = ppa_unregister_client(handle_);
    if (err != ESP_OK) {
      // An outstanding transaction still owns the handle and its buffers.
      // Retain it until retirement succeeds; never leak its pending slot.
      scheduleReinit();
      Serial.printf("[Device/%s] PPA client busy err=%d, retry reset in %lu ms\n",
                    device_name_, static_cast<int>(err),
                    static_cast<unsigned long>(kPpaReinitRetryMs));
      return;
    }
    handle_ = nullptr;
  }

  ppa_client_config_t config = {};
  config.oper_type = PPA_OPERATION_SRM;
  const esp_err_t err = ppa_register_client(&config, &handle_);
  if (err != ESP_OK || !handle_) {
    handle_ = nullptr;
    scheduleReinit();
    Serial.printf("[Device/%s] PPA client register failed err=%d, retry in %lu ms\n",
                  device_name_, static_cast<int>(err),
                  static_cast<unsigned long>(kPpaReinitRetryMs));
    return;
  }
  if (initial) Serial.printf("[Device/%s] PPA client registered\n", device_name_);
  if (!done_) done_ = xSemaphoreCreateBinary();
  if (done_) {
    ppa_event_callbacks_t callbacks = {};
    callbacks.on_trans_done = on_ppa_trans_done;
    async_ready_ =
        ppa_client_register_event_callbacks(handle_, &callbacks) == ESP_OK;
  }
  if (!async_ready_) {
    scheduleReinit();
    Serial.printf("[Device/%s] PPA timeout callback unavailable, retrying client reset\n",
                  device_name_);
    return;
  }
  reinit_at_ms_ = 0;
  reset_pending_ = false;
  Serial.printf("[Device/%s] %s\n", device_name_, initial
                    ? "PPA timeout-safe mode ready"
                    : "PPA client reset after fault");
}

void Client::noteFault() {
  if (++consecutive_faults_ >= kPpaFaultsBeforeReset) {
    reset();
    consecutive_faults_ = 0;
  }
  pauseFor(kPpaFaultCooldownMs);
}

p4_dsi_camera_presenter::PpaRuntime Client::runtime(void (*note_fault)()) const {
  return {handle_, done_, async_ready_, reset_pending_, cooldownActive(),
          note_fault, nullptr};
}

Client::PanelRect Client::panelRect(int32_t panel_width, int32_t panel_height,
                                    int32_t x, int32_t y, int32_t w, int32_t h,
                                    uint8_t rotation, bool upright) {
  const bool flipped = (rotation & 0x02) != 0;
  if (upright) {
    return {flipped ? panel_width - x - w : x, flipped ? panel_height - y - h : y, w, h};
  }
  return {flipped ? y : panel_width - y - h, flipped ? panel_height - x - w : x, h, w};
}

Result Client::rotate(p4_dsi_camera_presenter::Presenter& presenter,
                      int32_t panel_width, int32_t panel_height,
                      int32_t x, int32_t y, int32_t w, int32_t h,
                      const uint16_t* data, uint8_t rotation, bool upright) {
  const Result started = rotateBegin(presenter, panel_width, panel_height, x, y, w, h, data, rotation, upright);
  if (started != Result::Drawn) return started;
  return rotateFinish(presenter);
}

Result Client::rotateBegin(p4_dsi_camera_presenter::Presenter& presenter,
                           int32_t panel_width, int32_t panel_height,
                           int32_t x, int32_t y, int32_t w, int32_t h,
                           const uint16_t* data, uint8_t rotation, bool upright) {
  // One rotation at a time: a started one is completed first.
  if (pending_.active) rotateFinish(presenter);
  return submit(presenter.activeFramebuffer(), panel_width, panel_height, x, y, w, h, data, rotation, upright);
}

Result Client::rotateBeginInto(uint16_t* framebuffer,
                               int32_t panel_width, int32_t panel_height,
                               int32_t x, int32_t y, int32_t w, int32_t h,
                               const uint16_t* data, uint8_t rotation, bool upright, bool swap_bytes) {
  // One rotation at a time: the caller completes a started one first.
  if (pending_.active) return Result::CpuFallback;
  return submit(framebuffer, panel_width, panel_height, x, y, w, h, data, rotation, upright, swap_bytes);
}

Result Client::submit(uint16_t* framebuffer, int32_t panel_width, int32_t panel_height,
                      int32_t x, int32_t y, int32_t w, int32_t h,
                      const uint16_t* data, uint8_t rotation, bool upright, bool swap_bytes) {
  if (reinit_at_ms_ && static_cast<int32_t>(millis() - reinit_at_ms_) >= 0) {
    reinit_at_ms_ = 0;
    reset();
  }
  // The UI's own size: the panel's, or the panel's turned by a quarter.
  const int32_t ui_width = upright ? panel_width : panel_height;
  const int32_t ui_height = upright ? panel_height : panel_width;
  if (!data || w <= 0 || h <= 0 || x < 0 || y < 0 ||
      w > ui_width || h > ui_height ||
      x > ui_width - w || y > ui_height - h) {
    return Result::Failed;
  }
  if (!(handle_ && async_ready_ && !reset_pending_ && !cooldownActive() &&
        w >= kPpaMinRotateWidth && h >= kPpaMinRotateHeight)) {
    return Result::CpuFallback;
  }
  if (!framebuffer) return Result::CpuFallback;

  const uintptr_t start = reinterpret_cast<uintptr_t>(data);
  const uintptr_t aligned_start = start & ~(kCacheLineSize - 1);
  const size_t source_bytes = static_cast<size_t>(w) * h * sizeof(uint16_t);
  const uintptr_t aligned_end =
      (start + source_bytes + kCacheLineSize - 1) & ~(kCacheLineSize - 1);
  if (esp_cache_msync(reinterpret_cast<void*>(aligned_start),
                      aligned_end - aligned_start,
                      ESP_CACHE_MSYNC_FLAG_DIR_C2M |
                          ESP_CACHE_MSYNC_FLAG_TYPE_DATA) != ESP_OK) {
    noteFault();
    return Result::CpuFallback;
  }

  const bool flipped = (rotation & 0x02) != 0;
  const PanelRect dst = panelRect(panel_width, panel_height, x, y, w, h, rotation, upright);
  const int32_t dst_x = dst.x, dst_y = dst.y, dst_w = dst.w, dst_h = dst.h;
  ppa_srm_oper_config_t oper = {};
  oper.in.buffer = data;
  oper.in.pic_w = w;
  oper.in.pic_h = h;
  oper.in.block_w = w;
  oper.in.block_h = h;
  oper.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
  oper.out.buffer = framebuffer;
  oper.out.buffer_size =
      static_cast<size_t>(panel_width) * panel_height * sizeof(uint16_t);
  oper.out.pic_w = panel_width;
  oper.out.pic_h = panel_height;
  oper.out.block_offset_x = dst_x;
  oper.out.block_offset_y = dst_y;
  oper.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
  if (upright) {
    oper.rotation_angle = flipped ? PPA_SRM_ROTATION_ANGLE_180 : PPA_SRM_ROTATION_ANGLE_0;
  } else {
    oper.rotation_angle = flipped ? PPA_SRM_ROTATION_ANGLE_90 : PPA_SRM_ROTATION_ANGLE_270;
  }
  oper.scale_x = 1.0f;
  oper.scale_y = 1.0f;
  oper.byte_swap = swap_bytes;
  oper.mode = PPA_TRANS_MODE_NON_BLOCKING;
  oper.user_data = done_;

  // The DMA2D lease stays held until rotateFinish() (dma2d_arbiter.h): no
  // JPEG decode may share the 2D-DMA channels while the rotation runs.
  if (!done_ || !dma2d_arbiter::lock(25)) return Result::CpuFallback;
  xSemaphoreTake(done_, 0);
  const esp_err_t err = ppa_do_scale_rotate_mirror(handle_, &oper);
  if (err != ESP_OK) {
    dma2d_arbiter::unlock();
    Serial.printf("[Device/%s] PPA rotate submit failed err=%d -> CPU cooldown\n",
                  device_name_, static_cast<int>(err));
    noteFault();
    return Result::CpuFallback;
  }
  pending_.active = true;
  pending_.x = x;
  pending_.y = y;
  pending_.w = w;
  pending_.h = h;
  pending_.dst_x = dst_x;
  pending_.dst_y = dst_y;
  pending_.dst_w = dst_w;
  pending_.dst_h = dst_h;
  pending_.rotation = rotation;
  return Result::Drawn;
}

bool Client::rotateDone() const {
  return !pending_.active || (done_ && uxSemaphoreGetCount(done_) > 0);
}

bool Client::awaitEngine(const Pending& p) {
  bool lease_held = true;
  if (xSemaphoreTake(done_, pdMS_TO_TICKS(kPpaRotateTimeoutMs)) != pdTRUE &&
      xSemaphoreTake(done_, pdMS_TO_TICKS(kPpaPreviewGraceMs)) != pdTRUE) {
    // Accepted DMA work cannot be cancelled. Keep ownership through restart;
    // a CPU fallback here would race an engine still writing the framebuffer.
    lease_held = false;
    p4_dsi_camera_presenter::restartAfterPpaTimeout(
        device_name_, "LVGL PPA rotation", p.x, p.y, p.w, p.h, p.w, p.rotation,
        kPpaRotateTimeoutMs + kPpaPreviewGraceMs);
  }
  return lease_held;
}

Result Client::rotateFinishInto(bool (*written)(int32_t x, int32_t y, int32_t w, int32_t h)) {
  if (!pending_.active) return Result::Drawn;
  const Pending p = pending_;
  pending_.active = false;
  const bool lease_held = awaitEngine(p);
  noteSuccess();
  const bool synced = !written || written(p.dst_x, p.dst_y, p.dst_w, p.dst_h);
  if (lease_held) dma2d_arbiter::unlock();
  if (!synced) {
    Serial.printf("[Device/%s] UI framebuffer cache sync failed\n", device_name_);
    return Result::Failed;
  }
  return Result::Drawn;
}

Result Client::rotateFinish(p4_dsi_camera_presenter::Presenter& presenter) {
  if (!pending_.active) return Result::Drawn;
  const Pending p = pending_;
  pending_.active = false;
  const bool lease_held = awaitEngine(p);
  noteSuccess();
  const bool synced = presenter.noteUiWrite(p.dst_x, p.dst_y, p.dst_w, p.dst_h, true);
  if (lease_held) dma2d_arbiter::unlock();
  if (!synced) {
    Serial.printf("[Device/%s] UI framebuffer cache sync failed\n", device_name_);
    return Result::Failed;
  }
  return Result::Drawn;
}

namespace {

BandCopy g_band;

// How the UI lies on the panel right now: the rotation the engine gets and
// whether the band keeps its orientation.
struct Placement { uint8_t rotation; bool straight; };
Placement placement() {
  const uint8_t rotation = g_band.rotation ? *g_band.rotation : 0;
  const bool upright = g_band.presenter->upright();
  if (g_band.native_panel) {
    return {static_cast<uint8_t>(upright ? rotation ^ 0x02 : rotation), !upright};
  }
  return {rotation, upright};
}

void mark_band(int32_t x, int32_t y, int32_t w, int32_t h, const Placement& p) {
  if (!g_band.mark_dirty) return;
  const Client::PanelRect dst =
      Client::panelRect(g_band.panel_width, g_band.panel_height, x, y, w, h, p.rotation, p.straight);
  g_band.mark_dirty(dst.x, dst.y, dst.w, dst.h);
}

// A band's copy runs on while LVGL walks the next band. The CPU's work on
// small areas stays synchronous in the driver's push.
bool band_begin(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
  if (!g_band.client || !data || w <= 0 || h <= 0) return false;
  const Placement p = placement();
  if (g_band.client->rotateBegin(*g_band.presenter, g_band.panel_width, g_band.panel_height,
                                 x, y, w, h, data, p.rotation, p.straight) != Result::Drawn) {
    return false;
  }
  mark_band(x, y, w, h, p);
  return true;
}

bool band_done() { return !g_band.client || g_band.client->rotateDone(); }

void band_finish() {
  if (g_band.client) g_band.client->rotateFinish(*g_band.presenter);
}

}  // namespace

void registerBandCopy(const BandCopy& copy) {
  if (!copy.client || !copy.presenter || copy.panel_width <= 0 || copy.panel_height <= 0) return;
  g_band = copy;
  // The display manager puts the gate into LVGL's draw dispatch.
  display_flush_gate::set_backend({band_begin, band_done, band_finish});
  // Every board with this layer: pages that follow the finger.
  p4_dsi_slide_engine::start(*copy.presenter, [] {
    const Placement p = placement();
    return p4_dsi_slide_engine::Turn{p.straight, (p.rotation & 0x02) != 0};
  });
}

namespace {

FramebufferCopy g_framebuffer_copy;

bool framebuffer_begin(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
  const FramebufferCopy& copy = g_framebuffer_copy;
  if (!copy.client || !data || w <= 0 || h <= 0) return false;
  // Arduino_GFX's rotations as the engine's: 0 straight, 2 straight and
  // turned by 180 degrees, 1 a quarter turn, 3 a quarter turn the other way.
  const uint8_t turns = copy.quarter_turns() & 0x03;
  const bool straight = (turns & 0x01) == 0;
  const uint8_t rotation = turns >= 2 ? 0x02 : 0x00;
  return copy.client->rotateBeginInto(copy.framebuffer(), copy.panel_width, copy.panel_height,
                                      x, y, w, h, data, rotation, straight) == Result::Drawn;
}

bool framebuffer_done() {
  return !g_framebuffer_copy.client || g_framebuffer_copy.client->rotateDone();
}

void framebuffer_finish() {
  if (g_framebuffer_copy.client) g_framebuffer_copy.client->rotateFinishInto(g_framebuffer_copy.written);
}

}  // namespace

void registerFramebufferCopy(const FramebufferCopy& copy) {
  if (!copy.client || !copy.framebuffer || !copy.quarter_turns || !copy.written ||
      copy.panel_width <= 0 || copy.panel_height <= 0) {
    return;
  }
  g_framebuffer_copy = copy;
  display_flush_gate::set_backend({framebuffer_begin, framebuffer_done, framebuffer_finish});
}

bool drawStraightBand(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
  if (!g_band.client || !data || w <= 0 || h <= 0) return false;
  const Placement p = placement();
  if (!p.straight) return false;
  if (g_band.client->rotate(*g_band.presenter, g_band.panel_width, g_band.panel_height,
                            x, y, w, h, data, p.rotation, true) != Result::Drawn) {
    return false;
  }
  mark_band(x, y, w, h, p);
  return true;
}

}  // namespace p4_dsi_ui_ppa

#endif
