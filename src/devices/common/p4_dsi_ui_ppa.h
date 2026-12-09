#pragma once

#include "src/devices/common/p4_dsi_camera_presenter.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)

namespace p4_dsi_ui_ppa {

enum class Result { CpuFallback, Drawn, Failed };

// Shared Waveshare 8-inch UI rotation and recovery policy. Board drivers own
// panel initialization and the existing CPU fallback for small dirty regions.
class Client {
 public:
  explicit Client(const char* device_name) : device_name_(device_name) {}
  void init();
  void pauseFor(uint32_t duration_ms);
  bool cooldownActive() const;
  void noteFault();
  void noteSuccess() { consecutive_faults_ = 0; }
  p4_dsi_camera_presenter::PpaRuntime runtime(void (*note_fault)()) const;

  // `upright`: the UI is drawn in the panel's own orientation (an upright
  // layout); the engine then copies the band without a quarter turn (turned by
  // 180 degrees for a flipped rotation) instead of the CPU copying it.
  Result rotate(p4_dsi_camera_presenter::Presenter& presenter,
                int32_t panel_width, int32_t panel_height,
                int32_t x, int32_t y, int32_t w, int32_t h,
                const uint16_t* data, uint8_t rotation, bool upright = false);

  // rotate() in two halves (display_flush_gate.h): rotateBegin() submits the
  // rotation and keeps the DMA2D lease (Drawn = started, finish follows),
  // rotateDone() tells without waiting whether the engine finished, and
  // rotateFinish() waits for it with rotate()'s timeouts and completes it.
  Result rotateBegin(p4_dsi_camera_presenter::Presenter& presenter,
                     int32_t panel_width, int32_t panel_height,
                     int32_t x, int32_t y, int32_t w, int32_t h,
                     const uint16_t* data, uint8_t rotation, bool upright = false);
  bool rotateDone() const;
  Result rotateFinish(p4_dsi_camera_presenter::Presenter& presenter);

 private:
  void reset(bool initial = false);
  void scheduleReinit();

  // The rotation rotateBegin() submitted and rotateFinish() completes.
  struct Pending {
    bool active = false;
    int32_t x = 0, y = 0, w = 0, h = 0;
    int32_t dst_x = 0, dst_y = 0, dst_w = 0, dst_h = 0;
    uint8_t rotation = 0;
  };
  Pending pending_;

  const char* device_name_;
  ppa_client_handle_t handle_ = nullptr;
  SemaphoreHandle_t done_ = nullptr;
  bool async_ready_ = false;
  bool reset_pending_ = false;
  uint32_t cooldown_until_ms_ = 0;
  uint32_t reinit_at_ms_ = 0;
  uint8_t consecutive_faults_ = 0;
};

}  // namespace p4_dsi_ui_ppa

#endif
