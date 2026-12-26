// The I2S channels of the browser build's speaker (src/devices/linux_panel/
// speaker_board.h). Like the DMA they keep the pace of their sample rate: a
// write returns once no more than the channel's buffers are ahead of the
// clock, a read once its samples would have been recorded. The output goes
// into a ring the web page plays (web/panel.js, ht_web_audio_ring); the
// microphone hears silence.
#include <emscripten.h>
#include <string.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>

#include "driver/i2s_pdm.h"
#include "driver/i2s_std.h"

struct i2s_channel_obj_t {
  bool tx = false;
  bool enabled = false;
  uint32_t rate = 16000;
  uint32_t channels = 1;       // samples per frame
  uint32_t buffer_frames = 0;  // what the DMA buffers hold
  int64_t clock_us = 0;        // when the frames given so far have gone out or come in
};

namespace {

int64_t now_us() {
  return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

void wait_until(int64_t at_us) {
  const int64_t wait = at_us - now_us();
  if (wait > 0) usleep(static_cast<useconds_t>(wait));
}

int64_t duration_us(uint64_t frames, uint32_t rate) { return static_cast<int64_t>(frames * 1000000 / rate); }

// What the page plays: mono 16-bit samples at `rate`. `written` counts every
// sample ever put in; the page keeps its own count of what it played.
constexpr uint32_t kRingSamples = 1u << 16;
struct Ring {
  int16_t samples[kRingSamples];
  std::atomic<uint32_t> written{0};
  std::atomic<uint32_t> rate{16000};
};
static_assert(sizeof(std::atomic<uint32_t>) == 4, "the page reads the ring's counters as 32-bit words");
Ring g_ring;

}  // namespace

extern "C" {

// The ring's address: kRingSamples samples, then `written` and `rate`.
EMSCRIPTEN_KEEPALIVE void* ht_web_audio_ring() { return &g_ring; }

esp_err_t i2s_new_channel(const i2s_chan_config_t* config, i2s_chan_handle_t* tx, i2s_chan_handle_t* rx) {
  if (!config || (!tx && !rx)) return ESP_ERR_INVALID_ARG;
  const uint32_t frames = std::max<uint32_t>(1, config->dma_desc_num) * std::max<uint32_t>(1, config->dma_frame_num);
  if (tx) {
    *tx = new i2s_channel_obj_t();
    (*tx)->tx = true;
    (*tx)->buffer_frames = frames;
  }
  if (rx) {
    *rx = new i2s_channel_obj_t();
    (*rx)->buffer_frames = frames;
  }
  return ESP_OK;
}

esp_err_t i2s_del_channel(i2s_chan_handle_t handle) {
  delete handle;
  return ESP_OK;
}

esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t handle, const i2s_std_config_t* config) {
  if (!handle || !config || config->clk_cfg.sample_rate_hz == 0) return ESP_ERR_INVALID_ARG;
  handle->rate = config->clk_cfg.sample_rate_hz;
  handle->channels = config->slot_cfg.slot_mode == I2S_SLOT_MODE_STEREO ? 2 : 1;
  return ESP_OK;
}

esp_err_t i2s_channel_reconfig_std_clock(i2s_chan_handle_t handle, const i2s_std_clk_config_t* clk) {
  if (!handle || !clk || clk->sample_rate_hz == 0) return ESP_ERR_INVALID_ARG;
  if (handle->enabled) return ESP_ERR_INVALID_STATE;
  handle->rate = clk->sample_rate_hz;
  return ESP_OK;
}

esp_err_t i2s_channel_init_pdm_rx_mode(i2s_chan_handle_t handle, const i2s_pdm_rx_config_t* config) {
  if (!handle || handle->tx || !config || config->clk_cfg.sample_rate_hz == 0) return ESP_ERR_INVALID_ARG;
  handle->rate = config->clk_cfg.sample_rate_hz;
  handle->channels = config->slot_cfg.slot_mode == I2S_SLOT_MODE_STEREO ? 2 : 1;
  return ESP_OK;
}

esp_err_t i2s_channel_enable(i2s_chan_handle_t handle) {
  if (!handle) return ESP_ERR_INVALID_ARG;
  if (handle->enabled) return ESP_ERR_INVALID_STATE;
  handle->enabled = true;
  handle->clock_us = now_us();
  return ESP_OK;
}

esp_err_t i2s_channel_disable(i2s_chan_handle_t handle) {
  if (!handle) return ESP_ERR_INVALID_ARG;
  if (!handle->enabled) return ESP_ERR_INVALID_STATE;
  handle->enabled = false;
  return ESP_OK;
}

esp_err_t i2s_channel_write(i2s_chan_handle_t handle, const void* src, size_t size, size_t* written, uint32_t) {
  if (written) *written = 0;
  if (!handle || !handle->tx || !src) return ESP_ERR_INVALID_ARG;
  if (!handle->enabled) return ESP_ERR_INVALID_STATE;
  const int16_t* in = static_cast<const int16_t*>(src);
  const size_t frames = size / (2 * handle->channels);
  g_ring.rate.store(handle->rate);
  const uint32_t at = g_ring.written.load();
  for (size_t i = 0; i < frames; ++i) {
    int32_t s = in[i * handle->channels];
    if (handle->channels == 2) s = (s + in[i * 2 + 1]) / 2;
    g_ring.samples[(at + i) & (kRingSamples - 1)] = static_cast<int16_t>(s);
  }
  g_ring.written.store(at + static_cast<uint32_t>(frames));
  handle->clock_us = std::max(handle->clock_us, now_us()) + duration_us(frames, handle->rate);
  wait_until(handle->clock_us - duration_us(handle->buffer_frames, handle->rate));
  if (written) *written = frames * 2 * handle->channels;
  return ESP_OK;
}

esp_err_t i2s_channel_read(i2s_chan_handle_t handle, void* dest, size_t size, size_t* read, uint32_t) {
  if (read) *read = 0;
  if (!handle || handle->tx || !dest) return ESP_ERR_INVALID_ARG;
  if (!handle->enabled) return ESP_ERR_INVALID_STATE;
  const size_t frames = size / (2 * handle->channels);
  // A late reader finds at most the DMA buffers' worth already recorded.
  const int64_t oldest = now_us() - duration_us(handle->buffer_frames, handle->rate);
  handle->clock_us = std::max(handle->clock_us, oldest) + duration_us(frames, handle->rate);
  wait_until(handle->clock_us);
  memset(dest, 0, frames * 2 * handle->channels);
  if (read) *read = frames * 2 * handle->channels;
  return ESP_OK;
}

}  // extern "C"
