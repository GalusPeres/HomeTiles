#pragma once

#include <sdkconfig.h>

#if defined(CONFIG_IDF_TARGET_ESP32S3)

#include <esp_rom_sys.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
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
// Not for long: a picture that is not refreshed fades. What writes files, a
// tile that was moved, does it in many pieces, each of them in a pause of its
// own with whole frames in between (pace_begin()). And checked every time: a
// panel that does not go on, or whose DMA ran dry all the same, gets the dark
// backlight again until the restart.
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
  // For whoever looks whether the panel still gets its picture
  // (rgb_stream_check.h). unsure: the driver stopped the stream and nobody saw
  // it start again. revive: starts it anew; false: not now.
  bool (*unsure)() = nullptr;
  bool (*revive)() = nullptr;
};

inline Panel g_panel;
inline bool g_off = false;
inline bool g_standing = false;
inline uint32_t g_clock_source = 0;
inline uint32_t g_since_us = 0;       // the clock stands
inline uint32_t g_went_us = 0;        // it goes again
inline uint32_t g_frames_before = 0;  // when it went
inline uint32_t g_ended_us = 0;

inline uint32_t now_us() { return static_cast<uint32_t>(esp_timer_get_time()); }

inline void offer(const Panel& panel) {
  g_panel = panel;
  if (!g_standing) g_clock_source = LCD_CAM.lcd_clock.lcd_clk_sel;
}

// Whoever held the clock: it runs.
inline void let_go() {
  if (LCD_CAM.lcd_clock.lcd_clk_sel == 0) LCD_CAM.lcd_clock.lcd_clk_sel = g_clock_source;
  g_standing = false;
}

// Until the restart: this panel does not take it.
inline void give_up() { g_off = true; }

// A slip found this soon after a pause is the pause's.
inline bool just_ended() { return g_ended_us && now_us() - g_ended_us < 2000000U; }

// Until the frame after number `before` has ended. `seen`: it ended while this
// looked, just now; otherwise nobody knows how long ago.
inline bool wait_for_frame(uint32_t before, bool& seen) {
  const uint32_t started_us = now_us();
  // Also with the slower clock of the update check.
  const uint32_t most_us = 4U * g_panel.period_us + 10000U;
  seen = false;
  // Awake: the blanking is 1 to 2 ms, a sleeping task comes up to one late.
  while (*g_panel.frames == before) {
    seen = true;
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

inline bool possible() { return !g_off && g_panel.frames && g_panel.period_us && (!g_panel.ready || g_panel.ready()); }

// Stops the clock behind the frame that ends next, or behind the one that has
// just ended.
inline bool stand(bool just_ended_now) {
  const int dma = channel();
  if (dma < 0) return false;
  for (bool seen = just_ended_now; !seen;) {
    if (!wait_for_frame(*g_panel.frames, seen)) return false;
  }
  esp_rom_delay_us(g_panel.settle_us);
  rgb_panel_dma::forget_dry(dma);
  g_clock_source = LCD_CAM.lcd_clock.lcd_clk_sel;
  LCD_CAM.lcd_clock.lcd_clk_sel = 0;
  g_since_us = now_us();
  g_standing = true;
  // The DMA fills its FIFO for the next frame before the flash takes the bus.
  esp_rom_delay_us(20);
  return true;
}

// The clock goes on. Returns how long it stood.
inline uint32_t go() {
  g_frames_before = *g_panel.frames;
  const uint32_t stood_us = now_us() - g_since_us;
  if (g_panel.stood) g_panel.stood(stood_us);
  LCD_CAM.lcd_clock.lcd_clk_sel = g_clock_source;
  g_standing = false;
  g_went_us = now_us();
  return stood_us;
}

// After one whole frame: only then it is known that every pixel was there.
inline bool went_well(bool& seen) {
  // Most of the frame asleep, its end awake.
  while (*g_panel.frames == g_frames_before && now_us() - g_went_us + 4000U < g_panel.period_us) vTaskDelay(1);
  const int dma = channel();
  const bool well = wait_for_frame(g_frames_before, seen) && !(g_panel.direct && dma >= 0 && rgb_panel_dma::ran_dry(dma));
  g_ended_us = now_us() | 1U;
  return well;
}

// One pause for the whole write, a few settings. False: the caller hides it as
// before.
inline bool begin() { return possible() && stand(false); }

// False: the picture may be shifted, the stream has to start anew.
inline bool end(uint32_t& stood_us) {
  stood_us = go();
  bool seen = false;
  const bool well = went_well(seen);
  if (!well) give_up();
  return well;
}

// Files: from here on every piece this task writes into the flash or erases
// there gets its pause by itself (rgb_pause.cpp). False: the caller hides it.
struct Paced {
  uint32_t pauses = 0;
  uint32_t longest_us = 0;
  uint32_t stood_us = 0;  // all of them
  uint32_t took_ms = 0;
};
bool pace_begin();
bool pace_end(Paced& paced);

}  // namespace rgb_pause

#endif  // CONFIG_IDF_TARGET_ESP32S3
