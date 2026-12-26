#pragma once
// ESP-IDF's PDM receive mode, as far as HomeTiles' speaker uses it for a PDM
// microphone (platform/web/i2s_web.cpp).
#include "driver/i2s_common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { I2S_PDM_DSR_8S = 0, I2S_PDM_DSR_16S } i2s_pdm_dsr_t;
typedef enum { I2S_PDM_SLOT_LEFT = 1, I2S_PDM_SLOT_RIGHT = 2, I2S_PDM_SLOT_BOTH = 3 } i2s_pdm_slot_mask_t;

typedef struct {
  uint32_t sample_rate_hz;
  i2s_clock_src_t clk_src;
  i2s_mclk_multiple_t mclk_multiple;
  i2s_pdm_dsr_t dn_sample_mode;
  uint32_t bclk_div;
} i2s_pdm_rx_clk_config_t;

typedef struct {
  i2s_data_bit_width_t data_bit_width;
  i2s_slot_bit_width_t slot_bit_width;
  i2s_slot_mode_t slot_mode;
  i2s_pdm_slot_mask_t slot_mask;
} i2s_pdm_rx_slot_config_t;

typedef struct {
  gpio_num_t clk;
  gpio_num_t din;
  struct {
    uint32_t clk_inv : 1;
  } invert_flags;
} i2s_pdm_rx_gpio_config_t;

typedef struct {
  i2s_pdm_rx_clk_config_t clk_cfg;
  i2s_pdm_rx_slot_config_t slot_cfg;
  i2s_pdm_rx_gpio_config_t gpio_cfg;
} i2s_pdm_rx_config_t;

#define I2S_PDM_RX_CLK_DEFAULT_CONFIG(rate) { (rate), I2S_CLK_SRC_DEFAULT, I2S_MCLK_MULTIPLE_256, I2S_PDM_DSR_8S, 8 }
#define I2S_PDM_RX_SLOT_DEFAULT_CONFIG(bits, mode) { (bits), I2S_SLOT_BIT_WIDTH_AUTO, (mode), I2S_PDM_SLOT_LEFT }

esp_err_t i2s_channel_init_pdm_rx_mode(i2s_chan_handle_t handle, const i2s_pdm_rx_config_t* config);

#ifdef __cplusplus
}
#endif
