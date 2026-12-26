#pragma once
// The part of ESP-IDF's I2S channel interface HomeTiles' speaker uses
// (src/audio/speaker.cpp), for the browser build (platform/web/i2s_web.cpp):
// the output goes to the web page, the input hears silence.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { I2S_NUM_0 = 0, I2S_NUM_1 = 1, I2S_NUM_2 = 2, I2S_NUM_AUTO } i2s_port_t;
typedef enum { I2S_ROLE_MASTER, I2S_ROLE_SLAVE } i2s_role_t;
typedef enum {
  I2S_DATA_BIT_WIDTH_8BIT = 8,
  I2S_DATA_BIT_WIDTH_16BIT = 16,
  I2S_DATA_BIT_WIDTH_24BIT = 24,
  I2S_DATA_BIT_WIDTH_32BIT = 32,
} i2s_data_bit_width_t;
typedef enum {
  I2S_SLOT_BIT_WIDTH_AUTO = 0,
  I2S_SLOT_BIT_WIDTH_8BIT = 8,
  I2S_SLOT_BIT_WIDTH_16BIT = 16,
  I2S_SLOT_BIT_WIDTH_24BIT = 24,
  I2S_SLOT_BIT_WIDTH_32BIT = 32,
} i2s_slot_bit_width_t;
typedef enum { I2S_SLOT_MODE_MONO = 1, I2S_SLOT_MODE_STEREO = 2 } i2s_slot_mode_t;
typedef enum {
  I2S_MCLK_MULTIPLE_128 = 128,
  I2S_MCLK_MULTIPLE_256 = 256,
  I2S_MCLK_MULTIPLE_384 = 384,
  I2S_MCLK_MULTIPLE_512 = 512,
} i2s_mclk_multiple_t;
typedef int i2s_clock_src_t;
#define I2S_CLK_SRC_DEFAULT 0
#define I2S_GPIO_UNUSED GPIO_NUM_NC

typedef struct i2s_channel_obj_t* i2s_chan_handle_t;

typedef struct {
  i2s_port_t id;
  i2s_role_t role;
  uint32_t dma_desc_num;
  uint32_t dma_frame_num;
  bool auto_clear;
  bool auto_clear_before_cb;
  bool allow_pd;
  int intr_priority;
} i2s_chan_config_t;

#define I2S_CHANNEL_DEFAULT_CONFIG(i2s_num, i2s_role) \
  { (i2s_port_t)(i2s_num), (i2s_role), 6, 240, false, false, false, 0 }

esp_err_t i2s_new_channel(const i2s_chan_config_t* config, i2s_chan_handle_t* tx, i2s_chan_handle_t* rx);
esp_err_t i2s_del_channel(i2s_chan_handle_t handle);
esp_err_t i2s_channel_enable(i2s_chan_handle_t handle);
esp_err_t i2s_channel_disable(i2s_chan_handle_t handle);
esp_err_t i2s_channel_write(i2s_chan_handle_t handle, const void* src, size_t size, size_t* written,
                            uint32_t timeout_ms);
esp_err_t i2s_channel_read(i2s_chan_handle_t handle, void* dest, size_t size, size_t* read, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
