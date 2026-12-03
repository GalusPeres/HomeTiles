// Panel ID probe for the Waveshare LCD-4B / ESP32-P4-86-Panel-ETH-2RO.
//
// The bounded DCS read follows Waveshare's factory BSP
// (waveshare/waveshare_boards 0.3.7, lcd_panel_probe.c, Apache-2.0): the
// stock DBI rx_param waits without a deadline, so a panel that never answers
// would hang the boot.

#include "src/devices/waveshare_4b/panel_probe.h"

#include "src/devices/device_select.h"

#if defined(DEVICE_WAVESHARE_4B)

#include "src/devices/waveshare_4b/dsi_display.h"

#include <Arduino.h>
#include <esp_err.h>
#include <esp_lcd_mipi_dsi.h>
#include <esp_lcd_panel_io.h>
#include <esp_ldo_regulator.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <hal/mipi_dsi_host_ll.h>
#include <hal/mipi_dsi_types.h>
#include <string.h>

namespace {

constexpr int64_t kProbeTimeoutUs = 100000;
constexpr int kMipiPhyLdoChannel = 3;
constexpr int kMipiPhyLdoVoltageMv = 2500;

esp_err_t send_header(dsi_host_dev_t* host, mipi_dsi_data_type_t type,
                      uint8_t high, uint8_t low, int64_t deadline) {
  while (mipi_dsi_host_ll_gen_is_cmd_fifo_full(host)) {
    if (esp_timer_get_time() >= deadline) return ESP_ERR_TIMEOUT;
    vTaskDelay(1);
  }
  mipi_dsi_host_ll_gen_set_packet_header(host, 0, type, high, low);
  return ESP_OK;
}

esp_err_t bounded_dcs_read(uint8_t command, uint8_t* out, size_t size) {
  if (!out || size == 0 || size > 0xFFFF) return ESP_ERR_INVALID_ARG;

  dsi_host_dev_t* host = MIPI_DSI_LL_GET_HOST(0);
  const int64_t deadline = esp_timer_get_time() + kProbeTimeoutUs;
  memset(out, 0, size);
  while (!mipi_dsi_host_ll_gen_is_read_fifo_empty(host)) {
    (void)mipi_dsi_host_ll_gen_read_payload_fifo(host);
    if (esp_timer_get_time() >= deadline) return ESP_ERR_TIMEOUT;
  }

  esp_err_t ret = send_header(host, MIPI_DSI_DT_SET_MAXIMUM_RETURN_PKT,
                              (size >> 8) & 0xFF, size & 0xFF, deadline);
  if (ret != ESP_OK) return ret;

  mipi_dsi_host_ll_enable_video_mode(host, false);
  mipi_dsi_host_ll_enable_bta(host, true);
  mipi_dsi_host_ll_gen_set_rx_vcid(host, 0);

  size_t copied = 0;
  ret = send_header(host, MIPI_DSI_DT_DCS_READ_0, 0, command, deadline);
  if (ret == ESP_OK) {
    while (mipi_dsi_host_ll_gen_is_read_cmd_busy(host) ||
           mipi_dsi_host_ll_gen_is_read_fifo_empty(host)) {
      if (esp_timer_get_time() >= deadline) {
        ret = ESP_ERR_TIMEOUT;
        break;
      }
      vTaskDelay(1);
    }
  }
  if (ret == ESP_OK) {
    while (!mipi_dsi_host_ll_gen_is_read_fifo_empty(host)) {
      const uint32_t word = mipi_dsi_host_ll_gen_read_payload_fifo(host);
      for (int i = 0; i < 4 && copied < size; ++i) {
        out[copied++] = static_cast<uint8_t>((word >> (i * 8)) & 0xFF);
      }
      if (esp_timer_get_time() >= deadline) {
        ret = ESP_ERR_TIMEOUT;
        break;
      }
    }
    if (ret == ESP_OK && copied != size) ret = ESP_ERR_INVALID_RESPONSE;
  }

  mipi_dsi_host_ll_enable_bta(host, false);
  return ret;
}

esp_err_t dcs_write1(uint8_t command, uint8_t value) {
  return send_header(MIPI_DSI_LL_GET_HOST(0), MIPI_DSI_DT_DCS_SHORT_WRITE_1,
                     value, command, esp_timer_get_time() + kProbeTimeoutUs);
}

void identify(DeviceWaveshare4B::PanelProbeResult& result) {
  using DeviceWaveshare4B::PanelKind;

  esp_err_t ret = bounded_dcs_read(0x04, result.dcs_id, sizeof(result.dcs_id));
  result.dcs_read_ok = (ret == ESP_OK);
  Serial.printf("[Device/Waveshare4B] Panel probe: DCS ID %02X %02X %02X (%s)\n",
                result.dcs_id[0], result.dcs_id[1], result.dcs_id[2],
                esp_err_to_name(ret));
  // A timeout leaves the command engine in an unknown state: no JD writes.
  if (ret != ESP_OK) return;

  if (result.dcs_id[0] == 0x38 && result.dcs_id[1] == 0x21 &&
      result.dcs_id[2] == 0x1F) {
    result.kind = PanelKind::St7703;
    return;
  }

  // JD9365 manufacturer command set unlock, then page 1.
  static const uint8_t kUnlock[][2] = {
      {0xE0, 0x00}, {0xE1, 0x93}, {0xE2, 0x65}, {0xE3, 0xF8}, {0xE0, 0x01},
  };
  for (const auto& w : kUnlock) {
    if (dcs_write1(w[0], w[1]) != ESP_OK) return;
  }
  ret = bounded_dcs_read(0x8D, &result.jd_id[0], 1);
  if (ret == ESP_OK) ret = bounded_dcs_read(0x8E, &result.jd_id[1], 1);
  result.jd_read_ok = (ret == ESP_OK);
  Serial.printf("[Device/Waveshare4B] Panel probe: JD9365 page 1 ID %02X %02X (%s)\n",
                result.jd_id[0], result.jd_id[1], esp_err_to_name(ret));
  if (ret == ESP_OK && result.jd_id[0] == 0x93 && result.jd_id[1] == 0x65) {
    result.kind = PanelKind::Jd9365;
  }
}

}  // namespace

namespace DeviceWaveshare4B {

PanelProbeResult probePanel(uint32_t lane_bit_rate_mbps) {
  PanelProbeResult result;

  esp_ldo_channel_handle_t phy_ldo = nullptr;
  esp_ldo_channel_config_t ldo_cfg = {};
  ldo_cfg.chan_id = kMipiPhyLdoChannel;
  ldo_cfg.voltage_mv = kMipiPhyLdoVoltageMv;
  esp_err_t err = esp_ldo_acquire_channel(&ldo_cfg, &phy_ldo);
  if (err != ESP_OK) {
    Serial.printf("[Device/Waveshare4B] Panel probe skipped: PHY LDO %s\n",
                  esp_err_to_name(err));
    return result;
  }

  esp_lcd_dsi_bus_config_t bus_cfg = {};
  bus_cfg.bus_id = 0;
  bus_cfg.num_data_lanes = 2;
  bus_cfg.phy_clk_src = dsiPhyClockSource();
  bus_cfg.lane_bit_rate_mbps = lane_bit_rate_mbps;
  esp_lcd_dsi_bus_handle_t bus = nullptr;
  err = esp_lcd_new_dsi_bus(&bus_cfg, &bus);
  if (err != ESP_OK) {
    Serial.printf("[Device/Waveshare4B] Panel probe skipped: DSI bus %s\n",
                  esp_err_to_name(err));
  } else {
    // The DBI IO switches the host's command and read packets to LP mode and
    // enables command ACKs (esp_lcd_panel_io_dbi.c); a DCS read needs LP for
    // the bus turn-around and times out without it (hardware-tested).
    esp_lcd_dbi_io_config_t dbi_cfg = {};
    dbi_cfg.virtual_channel = 0;
    dbi_cfg.lcd_cmd_bits = 8;
    dbi_cfg.lcd_param_bits = 8;
    esp_lcd_panel_io_handle_t io = nullptr;
    err = esp_lcd_new_panel_io_dbi(bus, &dbi_cfg, &io);
    if (err != ESP_OK) {
      Serial.printf("[Device/Waveshare4B] Panel probe skipped: DBI IO %s\n",
                    esp_err_to_name(err));
    } else {
      identify(result);
      esp_lcd_panel_io_del(io);
    }
    esp_lcd_del_dsi_bus(bus);
  }

  esp_ldo_release_channel(phy_ldo);
  return result;
}

const char* panelKindName(PanelKind kind) {
  switch (kind) {
    case PanelKind::St7703:
      return "ST7703";
    case PanelKind::Jd9365:
      return "JD9365DA";
    default:
      return "unknown";
  }
}

}  // namespace DeviceWaveshare4B

#endif  // defined(DEVICE_WAVESHARE_4B)
