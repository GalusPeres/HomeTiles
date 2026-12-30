#include "src/devices/device_select.h"

#if defined(DEVICE_AVATTO_HA_XS01)

#include "src/devices/avatto_ha_xs01/vendor/chsc5448.h"

#include <Arduino.h>
#include <esp_err.h>

namespace DeviceAvattoHaXs01 {

namespace {

constexpr uint8_t kTouchAddress = 0x2E;
constexpr uint32_t kI2cTimeoutMs = 100;
constexpr uint32_t kPollingIntervalMs = 20;  // 50 Hz, matches the stock firmware
constexpr uint8_t kBaseAddr1 = 0x20;
constexpr uint8_t kBaseAddr2 = 0x00;
constexpr uint8_t kBaseAddr3 = 0x00;
// Signature register used by the stock ESPHome component:
// write 0x20 0x00 0x00 0x18, read 4 bytes -> ASCII "CHSC" (stock log prints
// the same value as 0x43485343). The Zephyr 0x80 IC_TYPE probe is NACKed by
// this CHSC5448 firmware.
constexpr uint8_t kAddressSignature = 0x18;
constexpr uint8_t kSignatureChsc[4] = {'C', 'H', 'S', 'C'};
constexpr uint8_t kAddressTouchData = 0x2C;
constexpr size_t kTouchDataSize = 8;
constexpr uint8_t kEventTypeTouch = 0xFF;
constexpr uint8_t kTouchEventUp = 0x04;
constexpr uint8_t kTouchIdNone = 0x0F;
constexpr uint8_t kMaxFingers = 10;
constexpr uint8_t kConfirmSamples = 2;
// So many reads in a row without a word about the finger (300 ms) end a press:
// a controller that no longer answers must not hold the screen down.
constexpr uint8_t kLostReadsRelease = 15;

}  // namespace

bool Chsc5448Touch::begin(i2c_master_bus_handle_t bus, gpio_num_t reset_pin,
                          uint16_t width, uint16_t height) {
  width_ = width;
  height_ = height;

  if (!bus) {
    Serial.println("[XS01-CHSC5448] I2C bus is not ready");
    return false;
  }

  // Reset is ACTIVE LOW on the HA-XS01 (verified on hardware; the forum
  // IO_PINOUT "高有效" note is inverted): pull GPIO23 low for 500us, release
  // high, then wait out the controller's ~94ms boot before probing.
  gpio_set_direction(reset_pin, GPIO_MODE_OUTPUT);
  gpio_set_level(reset_pin, 0);
  delayMicroseconds(500);
  gpio_set_level(reset_pin, 1);
  delay(150);

  i2c_device_config_t dev_conf = {
      .device_address = kTouchAddress,
      .scl_speed_hz = 400000,
  };
  esp_err_t err = i2c_master_bus_add_device(bus, &dev_conf, &dev_);
  if (err != ESP_OK) {
    Serial.printf("[XS01-CHSC5448] add device 0x%02X failed: %s\n", kTouchAddress,
                  esp_err_to_name(err));
    return false;
  }

  // Probe the CHSC signature the same way the stock firmware does.
  const uint8_t cmd[] = {kBaseAddr1, kBaseAddr2, kBaseAddr3, kAddressSignature};
  uint8_t reply[4] = {0};
  for (int attempt = 0; attempt < 3; ++attempt) {
    err = i2c_master_transmit_receive(dev_, cmd, sizeof(cmd), reply, sizeof(reply),
                                      kI2cTimeoutMs);
    if (err != ESP_OK) {
      Serial.printf("[XS01-CHSC5448] probe attempt %d failed: %s\n", attempt + 1,
                    esp_err_to_name(err));
      delay(20);
      continue;
    }
    bool match = true;
    for (size_t i = 0; i < sizeof(kSignatureChsc); ++i) {
      if (reply[i] != kSignatureChsc[i]) match = false;
    }
    if (match) {
      return true;
    }
    Serial.printf("[XS01-CHSC5448] unexpected signature %02X %02X %02X %02X\n", reply[0],
                  reply[1], reply[2], reply[3]);
    delay(20);
  }
  Serial.println("[XS01-CHSC5448] CHSC signature probe failed");
  return false;
}

bool Chsc5448Touch::keep(int16_t& x, int16_t& y) {
  if (lost_run_ < kLostReadsRelease && ++lost_run_ == kLostReadsRelease) {
    if (pressed_) Serial.println("[XS01-CHSC5448] no answer for 300 ms, touch released");
    pressed_ = false;
    press_run_ = release_run_ = 0;
  }
  x = last_x_;
  y = last_y_;
  return pressed_;
}

bool Chsc5448Touch::read(int16_t& x, int16_t& y) {
  const uint32_t now = millis();
  if (static_cast<uint32_t>(now - last_read_ms_) < kPollingIntervalMs) {
    x = last_x_;
    y = last_y_;
    return pressed_;
  }
  last_read_ms_ = now;

  static const uint8_t cmd[] = {kBaseAddr1, kBaseAddr2, kBaseAddr3, kAddressTouchData};
  uint8_t buf[kTouchDataSize] = {0};
  esp_err_t err = i2c_master_transmit_receive(dev_, cmd, sizeof(cmd), buf,
                                              sizeof(buf), kI2cTimeoutMs);
  // A NACK or torn read says nothing about the finger: keep the previous state
  // (for a while: keep()) and let the next poll decide. On hardware this happens roughly once a
  // second (err=264); treating it as a release produced 2-3 clicks per tap.
  if (err != ESP_OK) return keep(x, y);

  // Unused slot / all-0xFF report, or any frame whose touch id is 0x0F: these
  // are idle or partially clocked-out buffers, not a finger-up event.
  if (buf[0] != kEventTypeTouch || (buf[6] & 0x0F) == kTouchIdNone) return keep(x, y);

  const uint8_t fingers = buf[1] & 0x0F;
  if (fingers > kMaxFingers) return keep(x, y);
  const uint8_t event = (buf[6] >> 4) & 0x0F;
  const bool released = (fingers == 0) || (event == kTouchEventUp);

  if (released) {
    lost_run_ = 0;
    press_run_ = 0;
    if (pressed_) {
      if (++release_run_ >= kConfirmSamples) {
        pressed_ = false;
        release_run_ = 0;
      }
    }
    x = last_x_;
    y = last_y_;
    return pressed_;
  }

  int16_t px = static_cast<int16_t>(buf[2] | ((buf[5] & 0x0F) << 8));
  int16_t py = static_cast<int16_t>(buf[3] | ((buf[5] & 0xF0) << 4));
  // Reject a torn press sample with an out-of-panel coordinate instead of
  // clamping it, which would otherwise teleport the pointer mid-press.
  if (px < 0 || py < 0 || px >= static_cast<int16_t>(width_) ||
      py >= static_cast<int16_t>(height_)) {
    return keep(x, y);
  }

  lost_run_ = 0;
  release_run_ = 0;
  if (!pressed_) {
    if (++press_run_ < kConfirmSamples) {
      x = last_x_;
      y = last_y_;
      return false;
    }
    pressed_ = true;
    press_run_ = 0;
  }

  last_x_ = px;
  last_y_ = py;
  x = px;
  y = py;
  return true;
}

}  // namespace DeviceAvattoHaXs01

#endif  // defined(DEVICE_AVATTO_HA_XS01)
