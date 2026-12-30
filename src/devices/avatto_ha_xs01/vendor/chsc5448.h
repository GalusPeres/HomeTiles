#pragma once

// Polled CHSC5448 capacitive touch driver for the AVATTO HA-XS01.
//
// The chip sits at I2C 0x2E on the shared SDA7/SCL8 bus, reset by GPIO23
// (active low), with no interrupt line: the panel firmware polls it at 50 Hz
// (update_interval 0.020s in the HA-XS01 boot log).
//
// Protocol follows Zephyr's Apache-2.0 drivers/input/input_chsc5x.c:
//   write {0x20, 0x00, 0x00, 0x2C}, then read 8 bytes:
//     [0] event type, 0xFF = touch report, 0xFE = gesture (unsupported)
//     [1] finger count (bits 3..0), 0 = all fingers lifted
//     [2] X low byte, [3] Y low byte
//     [5] X/Y high nibbles: X high = [5] & 0x0F, Y high = ([5] & 0xF0) >> 4
//     [6] touch event (bits 7..4, 0x04 = up) and touch id (bits 3..0, 0x0F = unused)

#include <stdint.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"

namespace DeviceAvattoHaXs01 {

class Chsc5448Touch {
 public:
  bool begin(i2c_master_bus_handle_t bus, gpio_num_t reset_pin, uint16_t width,
             uint16_t height);
  // Returns true when a finger is down and writes its coordinates. Throttled
  // to the chip's 50 Hz report interval, so callers may poll every frame.
  bool read(int16_t& x, int16_t& y);

 private:
  i2c_master_dev_handle_t dev_ = nullptr;
  uint16_t width_ = 720;
  uint16_t height_ = 720;
  uint32_t last_read_ms_ = 0;
  int16_t last_x_ = 0;
  int16_t last_y_ = 0;
  bool pressed_ = false;
  // Consecutive valid samples required before changing pressed_. The read
  // occasionally NACKs (err=264) or returns a torn/0xFF frame; treating those
  // as release splits one physical tap into several LVGL clicks.
  uint8_t press_run_ = 0;
  uint8_t release_run_ = 0;
  // Consecutive reads that said nothing about the finger.
  uint8_t lost_run_ = 0;
  // Such a read: the finger stays as it was, but not for good.
  bool keep(int16_t& x, int16_t& y);
};

}  // namespace DeviceAvattoHaXs01
