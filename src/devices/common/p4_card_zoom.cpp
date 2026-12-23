#include "src/devices/common/p4_card_zoom.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <Arduino.h>
#include <esp_timer.h>

#include "src/core/display/dma2d_arbiter.h"
#include "src/devices/common/p4_dsi_slide_rows.h"

namespace p4_card_zoom {
namespace {

// The engine takes a strip a few rows tall and may never say that it is done
// (issue #190). Every card is far larger.
constexpr int32_t kSmallest = 64;
// A cover's decoder has the 2D-DMA for some 20 ms.
constexpr uint32_t kLockMs = 40;
// The largest card takes some 20 ms.
constexpr uint32_t kHungAfterUs = 400000;

SemaphoreHandle_t g_done = nullptr;
State g_state = State::Idle;
uint32_t g_started_us = 0;
uint32_t g_took_us = 0;

uint32_t now_us() { return static_cast<uint32_t>(esp_timer_get_time()); }

State finished() {
  g_took_us = now_us() - g_started_us;
  g_state = State::Done;
  dma2d_arbiter::unlock();
  return g_state;
}

}  // namespace

bool start(const Job& job, const p4_dsi_camera_presenter::PpaRuntime& runtime) {
  if (g_state == State::Busy || g_state == State::Hung || !job.from || !job.to || !runtime.handle || !runtime.done ||
      !runtime.async_ready || runtime.reset_pending || runtime.cooldown_active) {
    return false;
  }
  const int32_t w = p4_dsi_slide::source_size(job.at.w, job.of16);
  const int32_t h = p4_dsi_slide::source_size(job.at.h, job.of16);
  if (job.at.w < kSmallest || job.at.h < kSmallest || w > job.source.w || h > job.source.h) return false;

  ppa_srm_oper_config_t oper = {};
  oper.in.buffer = job.from;
  oper.in.pic_w = static_cast<uint32_t>(job.width);
  oper.in.pic_h = static_cast<uint32_t>(job.rows);
  oper.in.block_w = static_cast<uint32_t>(w);
  oper.in.block_h = static_cast<uint32_t>(h);
  oper.in.block_offset_x = static_cast<uint32_t>(job.source.x);
  oper.in.block_offset_y = static_cast<uint32_t>(job.source.y);
  oper.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
  oper.out.buffer = job.to;
  oper.out.buffer_size = job.to_bytes;
  oper.out.pic_w = static_cast<uint32_t>(job.width);
  oper.out.pic_h = static_cast<uint32_t>(job.to_rows);
  oper.out.block_offset_x = static_cast<uint32_t>(job.at.x);
  oper.out.block_offset_y = static_cast<uint32_t>(job.at.y - job.first_row);
  oper.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
  oper.rotation_angle = PPA_SRM_ROTATION_ANGLE_0;
  oper.scale_x = static_cast<float>(job.of16) / 16.0f;
  oper.scale_y = oper.scale_x;
  oper.mode = PPA_TRANS_MODE_NON_BLOCKING;
  oper.user_data = runtime.done;

  if (!dma2d_arbiter::lock(kLockMs)) return false;
  while (xSemaphoreTake(runtime.done, 0) == pdTRUE) {
  }
  g_done = runtime.done;
  g_started_us = now_us();
  const esp_err_t err = ppa_do_scale_rotate_mirror(runtime.handle, &oper);
  if (err != ESP_OK) {
    dma2d_arbiter::unlock();
    Serial.printf("[Slide] The picture engine refused a card: %s\n", esp_err_to_name(err));
    return false;
  }
  g_state = State::Busy;
  return true;
}

State state() {
  if (g_state != State::Busy) return g_state;
  if (xSemaphoreTake(g_done, 0) == pdTRUE) return finished();
  // The lock stays: nobody may use the engine any more.
  if (now_us() - g_started_us > kHungAfterUs) g_state = State::Hung;
  return g_state;
}

State wait() {
  if (g_state != State::Busy) return g_state;
  if (xSemaphoreTake(g_done, pdMS_TO_TICKS(kHungAfterUs / 1000U)) == pdTRUE) return finished();
  g_state = State::Hung;
  return g_state;
}

uint32_t took_us() { return g_took_us; }

}  // namespace p4_card_zoom

#endif  // CONFIG_IDF_TARGET_ESP32P4
