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

  // The same two halves for a board that keeps its framebuffer itself
  // (Waveshare 4B, Arduino_GFX's): the rotation goes into `framebuffer`, and
  // `written` gets the panel rectangle the engine filled while the DMA2D
  // lease is still held, to drop the CPU cache's lines for it. `swap_bytes`
  // for a UI in RGB565_SWAPPED (Tab5).
  Result rotateBeginInto(uint16_t* framebuffer,
                         int32_t panel_width, int32_t panel_height,
                         int32_t x, int32_t y, int32_t w, int32_t h,
                         const uint16_t* data, uint8_t rotation, bool upright, bool swap_bytes = false);
  Result rotateFinishInto(bool (*written)(int32_t x, int32_t y, int32_t w, int32_t h));

  // Where rotate() puts a UI area in the panel's framebuffer.
  struct PanelRect { int32_t x, y, w, h; };
  static PanelRect panelRect(int32_t panel_width, int32_t panel_height,
                             int32_t x, int32_t y, int32_t w, int32_t h,
                             uint8_t rotation, bool upright);

 private:
  void reset(bool initial = false);
  void scheduleReinit();
  Result submit(uint16_t* framebuffer, int32_t panel_width, int32_t panel_height,
                int32_t x, int32_t y, int32_t w, int32_t h,
                const uint16_t* data, uint8_t rotation, bool upright, bool swap_bytes = false);

  // The rotation rotateBegin() submitted and rotateFinish() completes.
  struct Pending {
    bool active = false;
    int32_t x = 0, y = 0, w = 0, h = 0;
    int32_t dst_x = 0, dst_y = 0, dst_w = 0, dst_h = 0;
    uint8_t rotation = 0;
  };
  Pending pending_;
  // Waits for the engine with rotate()'s timeouts; a hung engine restarts.
  // True: the DMA2D lease is still this client's to give back.
  bool awaitEngine(const Pending& pending);

  const char* device_name_;
  ppa_client_handle_t handle_ = nullptr;
  SemaphoreHandle_t done_ = nullptr;
  bool async_ready_ = false;
  bool reset_pending_ = false;
  uint32_t cooldown_until_ms_ = 0;
  uint32_t reinit_at_ms_ = 0;
  uint8_t consecutive_faults_ = 0;
};

// A board's band copy through the engine, for every P4 DSI driver alike
// (user 2026-12-15: what the V2 gained belongs on every board). The driver
// describes itself once; the wide bands of a frame then run on in the
// background while LVGL walks the next band (display_flush_gate.h), 5-7 ms of
// waiting per full frame against 22-25 ms (V2 and Waveshare 8-inch logs of
// 2026-12-15, 1280x800).
struct BandCopy {
  Client* client = nullptr;
  p4_dsi_camera_presenter::Presenter* presenter = nullptr;
  int32_t panel_width = 0;
  int32_t panel_height = 0;
  // The driver's rotation (bit 1: turned by 180 degrees), read per band.
  const uint8_t* rotation = nullptr;
  // The panel rectangle of a band the engine took, as the driver's own draw
  // marks it. May be null.
  void (*mark_dirty)(int32_t x, int32_t y, int32_t w, int32_t h) = nullptr;
  // False: a panel upright by itself under a landscape UI; the engine turns
  // a band by a quarter unless the layout is upright. True: a panel that
  // shows the UI in its own orientation; a turned layout turns it by a
  // quarter the other way round (rotation's 180 bit flipped).
  bool native_panel = false;
};

// Registers the board's copy as the flush gate's backend.
void registerBandCopy(const BandCopy& copy);

// The band copy of a board that keeps its framebuffer itself (Waveshare 4B:
// Arduino_GFX draws into the DPI panel's framebuffer and turns the UI by
// quarter turns). The engine writes where the library's own copy would.
struct FramebufferCopy {
  Client* client = nullptr;
  int32_t panel_width = 0;
  int32_t panel_height = 0;
  // The framebuffer the UI is drawn into right now; null: none, the board's
  // own push copies the band.
  uint16_t* (*framebuffer)() = nullptr;
  // Clockwise quarter turns of the UI on the panel, Arduino_GFX's rotation.
  uint8_t (*quarter_turns)() = nullptr;
  // The panel rectangle the engine filled, to drop the CPU cache's lines.
  bool (*written)(int32_t x, int32_t y, int32_t w, int32_t h) = nullptr;
};

// Registers that copy as the flush gate's backend.
void registerFramebufferCopy(const FramebufferCopy& copy);

// The synchronous twin for the driver's own push: a wide band the engine
// copies without a quarter turn (an upright layout on a panel upright by
// itself, the usual layout on a native panel). False: a quarter turn is due,
// which the driver's own draw does, or an area the CPU copies.
bool drawStraightBand(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data);

}  // namespace p4_dsi_ui_ppa

#endif
