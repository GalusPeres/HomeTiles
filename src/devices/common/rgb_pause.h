#pragma once

#include <sdkconfig.h>

#if defined(CONFIG_IDF_TARGET_ESP32S3)

#include <esp_rom_sys.h>
#include <esp_timer.h>
#include <soc/lcd_cam_struct.h>
#include <stdint.h>

#include "src/devices/common/rgb_panel_dma.h"

// An RGB panel's pixel clock stands still for a short flash write. The ESP32-S3
// sends the picture from PSRAM without a pause, and flash and PSRAM share their
// wires: during a write the panel gets no pixels, goes on without them and
// shows the picture shifted. So a write was hidden behind a dark backlight and
// the stream started anew after it: for 5 ms of settings (user logs
// 2026-12-25) the screen was dark for more than 100 (user: "wirklich nervig
// jedes Mal, dass er dunkel wird").
//
// Between two frames the panel needs no pixels. Stopped there, the LCD
// peripheral asks for none, the DMA's FIFO is full, and the glass holds its
// picture; the frame on show merely stands a few milliseconds longer. Clock
// source 0 is the peripheral's own way to stop (ESP-IDF, lcd_ll_select_clk_src:
// "disable LCD clock source").
//
// Not for long writes: a picture that is not refreshed fades. And checked every
// time: a panel that does not go on, or whose DMA ran dry all the same, gets
// the dark backlight again until the restart.
namespace rgb_pause {

struct Panel {
  const volatile uint32_t* frames = nullptr;  // counted by the interrupt at every frame's end
  uint32_t period_us = 0;
  uint32_t settle_us = 0;  // from there until the glass has the frame's last pixel
  bool direct = false;     // the DMA reads the framebuffer itself, without bounce buffers
  bool (*ready)() = nullptr;
  // The clock stood still for so long: for whoever reckons with frame times.
  // Called before it goes on.
  void (*stood)(uint32_t us) = nullptr;
};

inline Panel g_panel;
inline bool g_off = false;
inline uint32_t g_clock_source = 0;
inline uint32_t g_since_us = 0;
inline uint32_t g_ended_us = 0;

inline uint32_t now_us() { return static_cast<uint32_t>(esp_timer_get_time()); }

inline void offer(const Panel& panel) { g_panel = panel; }

// Until the restart: this panel does not take it.
inline void give_up() { g_off = true; }

// A slip found this soon after a pause is the pause's.
inline bool just_ended() { return g_ended_us && now_us() - g_ended_us < 2000000U; }

inline bool wait_for_frame(uint32_t before) {
  const uint32_t started_us = now_us();
  // Also with the slower clock of the update check.
  const uint32_t most_us = 4U * g_panel.period_us + 10000U;
  // Awake: the blanking is 1 to 2 ms, a sleeping task comes up to one late.
  while (*g_panel.frames == before) {
    if (now_us() - started_us > most_us) return false;
  }
  return true;
}

inline int channel() {
  for (int i = 0; i < rgb_panel_dma::kChannels; ++i) {
    if (rgb_panel_dma::sends_to_panel(i)) return i;
  }
  return -1;
}

// False: the caller hides the write as before.
inline bool begin() {
  if (g_off || !g_panel.frames || !g_panel.period_us || (g_panel.ready && !g_panel.ready())) return false;
  const int dma = channel();
  if (dma < 0 || !wait_for_frame(*g_panel.frames)) return false;
  esp_rom_delay_us(g_panel.settle_us);
  rgb_panel_dma::forget_dry(dma);
  g_clock_source = LCD_CAM.lcd_clock.lcd_clk_sel;
  LCD_CAM.lcd_clock.lcd_clk_sel = 0;
  g_since_us = now_us();
  // The DMA fills its FIFO for the next frame before the flash takes the bus.
  esp_rom_delay_us(20);
  return true;
}

// The clock goes on. False: the picture may be shifted, the stream has to
// start anew.
inline bool end(uint32_t& stood_us) {
  const uint32_t before = *g_panel.frames;
  stood_us = now_us() - g_since_us;
  if (g_panel.stood) g_panel.stood(stood_us);
  LCD_CAM.lcd_clock.lcd_clk_sel = g_clock_source;
  // One whole frame: only then it is known that every pixel was there.
  const int dma = channel();
  const bool goes_on = wait_for_frame(before) && !(g_panel.direct && dma >= 0 && rgb_panel_dma::ran_dry(dma));
  g_ended_us = now_us() | 1U;
  if (!goes_on) give_up();
  return goes_on;
}

}  // namespace rgb_pause

#endif  // CONFIG_IDF_TARGET_ESP32S3
