#pragma once

#include <sdkconfig.h>

#if defined(CONFIG_IDF_TARGET_ESP32S3)

#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>

#include "src/devices/common/rgb_pause.h"

namespace rgb_stream {

// The whole start of the picture, as at boot: the LCD peripheral, its FIFO and
// the DMA. esp_lcd_rgb_panel_restart() only sets the DMA back, and only in the
// panel's next vertical blanking; a peripheral that stands has none. It goes on
// with the framebuffer the driver showed last. Like at boot, ESP-IDF switches
// the VSYNC interrupt on with it.
inline esp_err_t start_anew(esp_lcd_panel_handle_t panel) {
  rgb_pause::let_go();
  esp_err_t err = esp_lcd_panel_reset(panel);
  if (err == ESP_OK) err = esp_lcd_panel_init(panel);
  return err;
}

}  // namespace rgb_stream

#endif  // CONFIG_IDF_TARGET_ESP32S3
