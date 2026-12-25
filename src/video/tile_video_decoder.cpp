#include "src/video/tile_video_decoder.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>
#include <soc/soc_caps.h>

#include <atomic>

#include "src/core/tasks/idle_gives_way.h"

#if (defined(CONFIG_IDF_TARGET_ESP32P4) || defined(CONFIG_IDF_TARGET_ESP32S31)) && \
    defined(SOC_JPEG_DECODE_SUPPORTED) && SOC_JPEG_DECODE_SUPPORTED
#define TILE_VIDEO_HW_JPEG 1
#include <driver/jpeg_decode.h>

#include "src/core/display/dma2d_arbiter.h"
#else
#define TILE_VIDEO_HW_JPEG 0
#include <esp_jpeg_dec.h>
#endif

namespace tile_video_decoder {
namespace {

// As the camera popup's decoding tasks (camera_stream.cpp).
constexpr uint32_t kStackBytes = 16384;

enum class Stage : uint8_t { Free, Given, Done };

// The loop fills it while Free, the task while Given.
Job g_job;
bool g_ok = false;
uint32_t g_took_us = 0;
std::atomic<Stage> g_stage{Stage::Free};
TaskHandle_t g_task = nullptr;

#if TILE_VIDEO_HW_JPEG

// Kept once made: making one takes the 2D-DMA channels the PPA shares.
jpeg_decoder_handle_t g_engine = nullptr;

bool decode(const Job& job) {
  jpeg_decode_picture_info_t info{};
  if (jpeg_decoder_get_info(job.jpeg, static_cast<uint32_t>(job.length), &info) != ESP_OK ||
      info.width != job.width || info.height != job.height) {
    return false;
  }
  jpeg_decode_cfg_t config{};
  config.output_format = JPEG_DECODE_OUT_FORMAT_RGB565;
  // BGR order is the decoder's little-endian RGB565, LVGL's own (jpeg_types.h).
  config.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR;
  config.conv_std = JPEG_YUV_RGB_CONV_STD_BT601;
  const uint32_t bytes = static_cast<uint32_t>(job.width) * job.height * sizeof(uint16_t);
  // Never beside a PPA transfer (dma2d_arbiter.h).
  Dma2dArbiterGuard guard(500);
  if (!guard.locked()) return false;
  if (!g_engine) {
    jpeg_decode_engine_cfg_t engine{};
    engine.timeout_ms = 200;
    if (jpeg_new_decoder_engine(&engine, &g_engine) != ESP_OK) {
      g_engine = nullptr;
      return false;
    }
  }
  uint32_t decoded = 0;
  const esp_err_t result = jpeg_decoder_process(g_engine, &config, job.jpeg, static_cast<uint32_t>(job.length),
                                                reinterpret_cast<uint8_t*>(job.pixels), bytes, &decoded);
  if (result == ESP_OK && decoded == bytes) return true;
  if (result != ESP_OK) {
    jpeg_del_decoder_engine(g_engine);
    g_engine = nullptr;
  }
  return false;
}

void close() {}

#else

// One decoder for the pictures of one size; the header of the next picture
// lets go of what the one before left (camera_stream.cpp SoftJpegDecoder).
jpeg_dec_handle_t g_decoder = nullptr;

void close() {
  if (g_decoder) jpeg_dec_close(g_decoder);
  g_decoder = nullptr;
}

bool decode(const Job& job) {
  if (!g_decoder) {
    jpeg_dec_config_t config = DEFAULT_JPEG_DEC_CONFIG();
    config.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    // One row of blocks a call, with a tick between them: the RGB panel scans
    // its picture out of the same PSRAM.
    config.block_enable = true;
    if (jpeg_dec_open(&config, &g_decoder) != JPEG_ERR_OK) {
      g_decoder = nullptr;
      return false;
    }
  }
  jpeg_dec_io_t io{};
  io.inbuf = const_cast<uint8_t*>(job.jpeg);
  io.inbuf_len = static_cast<int>(job.length);
  jpeg_dec_header_info_t header{};
  int count = 0;
  const size_t bytes = static_cast<size_t>(job.width) * job.height * sizeof(uint16_t);
  size_t at = 0;
  bool ok = jpeg_dec_parse_header(g_decoder, &io, &header) == JPEG_ERR_OK && header.width == job.width &&
            header.height == job.height && jpeg_dec_get_process_count(g_decoder, &count) == JPEG_ERR_OK;
  for (int i = 0; ok && i < count; ++i) {
    io.outbuf = reinterpret_cast<uint8_t*>(job.pixels) + at;
    ok = at < bytes && jpeg_dec_process(g_decoder, &io) == JPEG_ERR_OK;
    at += static_cast<size_t>(io.out_size);
    ok = ok && at <= bytes;
    if (ok && i + 1 < count) vTaskDelay(1);
  }
  ok = ok && at == bytes;
  if (!ok) close();
  return ok;
}

#endif

void task(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (g_stage.load(std::memory_order_acquire) != Stage::Given) continue;
    const uint32_t started_us = micros();
    g_ok = decode(g_job);
    if (g_ok && g_job.finish) g_job.finish(g_job.pixels, g_job.user);
    g_took_us = micros() - started_us;
    g_stage.store(Stage::Done, std::memory_order_release);
    idle_gives_way::rest();
  }
}

bool ensureTask() {
  if (g_task) return true;
  // Beside the display, one above the idle task like the camera's.
  if (xTaskCreatePinnedToCoreWithCaps(task, "tileVideo", kStackBytes, nullptr, tskIDLE_PRIORITY + 1, &g_task,
                                      ARDUINO_RUNNING_CORE == 0 ? 1 : 0, MALLOC_CAP_SPIRAM) == pdPASS) {
    return true;
  }
  g_task = nullptr;
  return false;
}

}  // namespace

uint16_t* allocPixels(uint16_t width, uint16_t height) {
  const size_t bytes = static_cast<size_t>(width) * height * sizeof(uint16_t);
#if TILE_VIDEO_HW_JPEG
  jpeg_decode_memory_alloc_cfg_t config{};
  config.buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER;
  size_t allocated = 0;
  uint16_t* pixels = static_cast<uint16_t*>(jpeg_alloc_decoder_mem(bytes, &config, &allocated));
  if (pixels && allocated < bytes) {
    free(pixels);
    pixels = nullptr;
  }
  return pixels;
#else
  return static_cast<uint16_t*>(heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#endif
}

bool start(const Job& job) {
  if (!job.jpeg || job.length < 4 || !job.pixels || busy() || !ensureTask()) return false;
  g_job = job;
  g_stage.store(Stage::Given, std::memory_order_release);
  xTaskNotifyGive(g_task);
  return true;
}

bool busy() { return g_stage.load(std::memory_order_acquire) != Stage::Free; }

bool finished(bool& ok, uint32_t& took_us) {
  if (g_stage.load(std::memory_order_acquire) != Stage::Done) return false;
  ok = g_ok;
  took_us = g_took_us;
  g_job = Job();
  g_stage.store(Stage::Free, std::memory_order_release);
  return true;
}

void rest() {
  if (!busy()) close();
}

}  // namespace tile_video_decoder
