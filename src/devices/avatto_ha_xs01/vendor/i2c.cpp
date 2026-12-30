#include "src/devices/device_select.h"

#if defined(DEVICE_AVATTO_HA_XS01)

#include "src/devices/avatto_ha_xs01/vendor/i2c.h"

#include <esp_err.h>
#include <esp_log.h>

static const char* TAG = "XS01-I2C";
static DEV_I2C_Port handle;

DEV_I2C_Port DEV_I2C_Init() {
  i2c_master_bus_config_t bus_config = {
      .i2c_port = XS01_I2C_MASTER_NUM,
      .sda_io_num = XS01_I2C_MASTER_SDA,
      .scl_io_num = XS01_I2C_MASTER_SCL,
      .clk_source = I2C_CLK_SRC_DEFAULT,
      .glitch_ignore_cnt = 7,
      // X01 uses the ESP32-P4 internal pull-ups on GPIO7/8 (see IO_PINOUT).
      // Without this the driver explicitly calls gpio_pullup_dis() and the
      // open-drain bus floats low, tripping the "clear bus failed" path.
      .flags = {.enable_internal_pullup = 1},
  };
  esp_err_t err = i2c_new_master_bus(&bus_config, &handle.bus);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "I2C bus init failed: %s", esp_err_to_name(err));
    handle.bus = nullptr;
    handle.dev = nullptr;
    return handle;
  }

  // Clients (CHSC5448, ES8311, ES7210) register their own device handles with
  // DEV_I2C_Set_Slave_Addr() at their configured address.
  handle.dev = nullptr;
  return handle;
}

void DEV_I2C_Set_Slave_Addr(i2c_master_dev_handle_t* dev_handle, uint8_t addr) {
  i2c_device_config_t dev_conf = {
      .device_address = addr,
      .scl_speed_hz = XS01_I2C_MASTER_FREQUENCY,
  };
  if (i2c_master_bus_add_device(handle.bus, &dev_conf, dev_handle) != ESP_OK) {
    ESP_LOGE(TAG, "I2C address 0x%02X add failed", addr);
  }
}

void DEV_I2C_Write_Byte(i2c_master_dev_handle_t dev_handle, uint8_t cmd, uint8_t value) {
  if (!dev_handle) return;
  uint8_t data[2] = {cmd, value};
  esp_err_t err = i2c_master_transmit(dev_handle, data, sizeof(data), 100);
  if (err != ESP_OK) ESP_LOGW(TAG, "write byte failed: %s", esp_err_to_name(err));
}

uint8_t DEV_I2C_Read_Byte(i2c_master_dev_handle_t dev_handle) {
  uint8_t data[1] = {0};
  if (!dev_handle) return 0;
  esp_err_t err = i2c_master_receive(dev_handle, data, 1, 100);
  if (err != ESP_OK) ESP_LOGW(TAG, "read byte failed: %s", esp_err_to_name(err));
  return data[0];
}

uint16_t DEV_I2C_Read_Word(i2c_master_dev_handle_t dev_handle, uint8_t cmd) {
  uint8_t data[2] = {cmd, 0};
  if (!dev_handle) return 0;
  esp_err_t err = i2c_master_transmit_receive(dev_handle, data, 1, data, 2, 100);
  if (err != ESP_OK) ESP_LOGW(TAG, "read word failed: %s", esp_err_to_name(err));
  return (static_cast<uint16_t>(data[1]) << 8) | data[0];
}

void DEV_I2C_Write_Nbyte(i2c_master_dev_handle_t dev_handle, uint8_t* pdata, uint8_t len) {
  if (!dev_handle) return;
  esp_err_t err = i2c_master_transmit(dev_handle, pdata, len, 100);
  if (err != ESP_OK) ESP_LOGW(TAG, "write nbyte failed: %s", esp_err_to_name(err));
}

void DEV_I2C_Read_Nbyte(i2c_master_dev_handle_t dev_handle, uint8_t cmd, uint8_t* pdata, uint8_t len) {
  if (!dev_handle) return;
  esp_err_t err = i2c_master_transmit_receive(dev_handle, &cmd, 1, pdata, len, 100);
  if (err != ESP_OK) ESP_LOGW(TAG, "read nbyte failed: %s", esp_err_to_name(err));
}

#endif  // defined(DEVICE_AVATTO_HA_XS01)
