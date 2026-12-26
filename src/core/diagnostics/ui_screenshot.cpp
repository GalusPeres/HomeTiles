#include "src/core/diagnostics/ui_screenshot.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <lvgl.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

#include "src/core/display/display_manager.h"
#include "src/devices/device.h"
#include "src/devices/guition_esp32_4848s040/s3_diagnostics.h"
#if defined(CONFIG_IDF_TARGET_ESP32S3)
#include <img_converters.h>
#else
#include <driver/jpeg_encode.h>
#include "src/core/display/dma2d_arbiter.h"
#endif

namespace ui_screenshot {
namespace {

// The JPEG scale, 1 to 100 and higher is better, on every chip. The S3 had 7
// here, taken for the camera sensors' scale (0 to 63, lower is better): its
// screenshots were all blocks and smears.
constexpr uint32_t kJpegQuality = 92;

#if defined(CONFIG_IDF_TARGET_ESP32S3)
// The encoder's bytes in PSRAM, as many as come. fmt2jpg() has a fixed 128 KB
// instead and cuts what is longer without a word: a screensaver photo at this
// quality can be.
struct Growing {
  uint8_t* data = nullptr;
  size_t size = 0;
  size_t room = 0;
  bool failed = false;
};

size_t append(void* arg, size_t, const void* data, size_t length) {
  Growing& to = *static_cast<Growing*>(arg);
  if (!data || length == 0 || to.failed) return 0;
  if (length > to.room - to.size) {
    const size_t room = std::max(to.size + length, to.room ? to.room * 2 : static_cast<size_t>(64 * 1024));
    uint8_t* bigger = static_cast<uint8_t*>(heap_caps_realloc(to.data, room, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!bigger) {
      to.failed = true;
      return 0;
    }
    to.data = bigger;
    to.room = room;
  }
  memcpy(to.data + to.size, data, length);
  to.size += length;
  return length;
}

// No JPEG encoder in this chip: the esp32-camera converter (Apache-2.0) that
// comes with the Arduino core.
bool encode(const uint8_t* pixels, size_t bytes, int32_t width, int32_t height, Picture& out, const char*& error) {
  // It takes RGB565 as big-endian unless told otherwise, LVGL's snapshot has
  // the low byte first; and it halves the colors' resolution unless told.
  jpgSetRgb565BE(false);
  jpgSetChroma(CHROMA_444);
#if HOMETILES_GUITION_S3_DIAGNOSTICS_ACTIVE
  Serial.printf("[S3Diag/Screenshot] input=%ldx%ld cf=RGB565 rgb565_be=0 bytes=%u\n", static_cast<long>(width),
                static_cast<long>(height), static_cast<unsigned>(bytes));
#endif
  Growing jpeg;
  const bool encoded =
      fmt2jpg_cb(const_cast<uint8_t*>(pixels), bytes, static_cast<uint16_t>(width), static_cast<uint16_t>(height),
                 PIXFORMAT_RGB565, static_cast<uint8_t>(kJpegQuality), append, &jpeg);
  if (!encoded || jpeg.failed || jpeg.size == 0) {
    free(jpeg.data);
    error = jpeg.failed ? "Not enough memory for the JPEG" : "JPEG software encoding failed";
    return false;
  }
  out.own(jpeg.data, jpeg.size);
  return true;
}
#else
// Other 2D-DMA users hold the arbiter for at most one frame or decode, so
// waiting this long lets a requested screenshot finish instead of failing.
constexpr uint32_t kArbiterTimeoutMs = 2000;

bool encode(const uint8_t* pixels, size_t bytes, int32_t width, int32_t height, Picture& out, const char*& error) {
  jpeg_encode_memory_alloc_cfg_t output_mem_cfg = {};
  output_mem_cfg.buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER;
  size_t capacity = 0;
  uint8_t* output = static_cast<uint8_t*>(jpeg_alloc_encoder_mem(bytes, &output_mem_cfg, &capacity));
  if (!output || capacity == 0) {
    free(output);
    error = "JPEG output buffer allocation failed";
    return false;
  }

  esp_err_t result = ESP_FAIL;
  uint32_t size = 0;
  {
    // The JPEG engine shares the 2D-DMA pool with display PPA rotation and
    // the camera, cover and screensaver decoders; never overlap them. Keep
    // the engine lifecycle and encoding under one lock, as the decoders do.
    Dma2dArbiterGuard dma2d_guard(kArbiterTimeoutMs);
    if (!dma2d_guard.locked()) {
      free(output);
      Serial.println("[Screenshot] 2D DMA arbiter timeout, JPEG not encoded");
      error = "JPEG encoder busy (2D DMA arbiter timeout)";
      return false;
    }

    jpeg_encode_engine_cfg_t engine_cfg = {};
    engine_cfg.timeout_ms = 1000;
    jpeg_encoder_handle_t encoder = nullptr;
    result = jpeg_new_encoder_engine(&engine_cfg, &encoder);
    if (result != ESP_OK) {
      free(output);
      Serial.printf("[Screenshot] JPEG encoder not started: %s\n", esp_err_to_name(result));
      error = "Could not start JPEG encoder";
      return false;
    }

    jpeg_encode_cfg_t encode_cfg = {};
    encode_cfg.height = static_cast<uint32_t>(height);
    encode_cfg.width = static_cast<uint32_t>(width);
    encode_cfg.src_type = JPEG_ENCODE_IN_FORMAT_RGB565;
    encode_cfg.sub_sample = JPEG_DOWN_SAMPLING_YUV444;
    encode_cfg.image_quality = kJpegQuality;
    result = jpeg_encoder_process(encoder, &encode_cfg, pixels, static_cast<uint32_t>(bytes), output,
                                  static_cast<uint32_t>(capacity), &size);
    jpeg_del_encoder_engine(encoder);
  }

  if (result != ESP_OK || size == 0 || size > capacity) {
    free(output);
    Serial.printf("[Screenshot] JPEG not encoded: %s, %lu bytes\n", esp_err_to_name(result),
                  static_cast<unsigned long>(size));
    error = "JPEG encoding failed";
    return false;
  }
  out.own(output, size);
  return true;
}
#endif

// The snapshot's rows without what LVGL leaves between them, in memory the
// encoder takes.
bool encode_snapshot(const lv_draw_buf_t* draw_buf, Picture& out, const char*& error) {
  if (!draw_buf || !draw_buf->data) {
    error = "Screenshot buffer missing";
    return false;
  }
  if (draw_buf->header.cf != LV_COLOR_FORMAT_RGB565) {
    error = "Unsupported screenshot color format";
    return false;
  }
  const int32_t width = draw_buf->header.w;
  const int32_t height = draw_buf->header.h;
  const size_t stride = draw_buf->header.stride;
  const size_t row_bytes = static_cast<size_t>(width) * sizeof(uint16_t);
  if (width <= 0 || height <= 0 || width > UINT16_MAX || height > UINT16_MAX || stride < row_bytes) {
    error = "Invalid screenshot size";
    return false;
  }
  const size_t bytes = row_bytes * static_cast<size_t>(height);

  const uint32_t started_ms = millis();
#if defined(CONFIG_IDF_TARGET_ESP32S3)
  if (stride == row_bytes) {
    if (!encode(draw_buf->data, bytes, width, height, out, error)) return false;
  } else
#endif
  {
    size_t capacity = bytes;
#if defined(CONFIG_IDF_TARGET_ESP32S3)
    uint8_t* input = static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#else
    jpeg_encode_memory_alloc_cfg_t input_mem_cfg = {};
    input_mem_cfg.buffer_direction = JPEG_ENC_ALLOC_INPUT_BUFFER;
    uint8_t* input = static_cast<uint8_t*>(jpeg_alloc_encoder_mem(bytes, &input_mem_cfg, &capacity));
#endif
    if (!input || capacity < bytes) {
      free(input);
      error = "JPEG input buffer allocation failed";
      return false;
    }
    for (int32_t y = 0; y < height; ++y) {
      memcpy(input + static_cast<size_t>(y) * row_bytes, draw_buf->data + static_cast<size_t>(y) * stride, row_bytes);
    }
    const bool encoded = encode(input, bytes, width, height, out, error);
    free(input);
    if (!encoded) return false;
  }
  Serial.printf("[Screenshot] JPEG %ldx%ld quality=%u: %u KB in %u ms\n", static_cast<long>(width),
                static_cast<long>(height), static_cast<unsigned>(kJpegQuality),
                static_cast<unsigned>((out.size() + 1023u) / 1024u), static_cast<unsigned>(millis() - started_ms));
  return true;
}

void getSnapshotAreaForObject(lv_obj_t* obj, lv_area_t& area) {
  lv_obj_update_layout(obj);
  lv_obj_get_coords(obj, &area);
}

bool hasVisibleDirectChildren(const lv_obj_t* parent) {
  if (!parent) return false;
  const uint32_t child_count = lv_obj_get_child_count(parent);
  for (uint32_t i = 0; i < child_count; ++i) {
    const lv_obj_t* child = lv_obj_get_child(parent, static_cast<int32_t>(i));
    if (child && !lv_obj_has_flag(child, LV_OBJ_FLAG_HIDDEN)) {
      return true;
    }
  }
  return false;
}

uint16_t packRgb565(uint8_t r, uint8_t g, uint8_t b) {
  return static_cast<uint16_t>(((static_cast<uint16_t>(r) & 0xF8u) << 8) |
                               ((static_cast<uint16_t>(g) & 0xFCu) << 3) |
                               (static_cast<uint16_t>(b) >> 3));
}

bool blendArgb8888OverRgb565(lv_draw_buf_t* base,
                             const lv_area_t& base_area,
                             const lv_draw_buf_t* overlay,
                             const lv_area_t& overlay_area,
                             const char*& error) {
  if (!base || !base->data || !overlay || !overlay->data) {
    error = "Screenshot buffers missing";
    return false;
  }
  if (base->header.cf != LV_COLOR_FORMAT_RGB565) {
    error = "Unsupported base screenshot format";
    return false;
  }
  if (overlay->header.cf != LV_COLOR_FORMAT_ARGB8888) {
    error = "Unsupported overlay screenshot format";
    return false;
  }

  const int32_t x1 = std::max(base_area.x1, overlay_area.x1);
  const int32_t y1 = std::max(base_area.y1, overlay_area.y1);
  const int32_t x2 = std::min(base_area.x2, overlay_area.x2);
  const int32_t y2 = std::min(base_area.y2, overlay_area.y2);
  if (x1 > x2 || y1 > y2) {
    return true;
  }

  const uint32_t base_stride = base->header.stride;
  const uint32_t overlay_stride = overlay->header.stride;

  for (int32_t y = y1; y <= y2; ++y) {
    uint16_t* dst = reinterpret_cast<uint16_t*>(
        base->data + static_cast<uint32_t>(y - base_area.y1) * base_stride) + (x1 - base_area.x1);
    const lv_color32_t* src = reinterpret_cast<const lv_color32_t*>(
        overlay->data + static_cast<uint32_t>(y - overlay_area.y1) * overlay_stride) + (x1 - overlay_area.x1);

    for (int32_t x = x1; x <= x2; ++x, ++dst, ++src) {
      const uint8_t alpha = src->alpha;
      if (alpha == 0) continue;

      const uint8_t src_r = src->red;
      const uint8_t src_g = src->green;
      const uint8_t src_b = src->blue;

      if (alpha >= 255) {
        *dst = packRgb565(src_r, src_g, src_b);
        continue;
      }

      const uint16_t dst565 = *dst;
      const uint8_t dst_r = static_cast<uint8_t>((((dst565 >> 11) & 0x1Fu) * 255u) / 31u);
      const uint8_t dst_g = static_cast<uint8_t>((((dst565 >> 5) & 0x3Fu) * 255u) / 63u);
      const uint8_t dst_b = static_cast<uint8_t>(((dst565 & 0x1Fu) * 255u) / 31u);
      const uint16_t inv_alpha = static_cast<uint16_t>(255u - alpha);

      const uint8_t out_r = static_cast<uint8_t>((static_cast<uint16_t>(src_r) * alpha +
                                                  static_cast<uint16_t>(dst_r) * inv_alpha + 127u) / 255u);
      const uint8_t out_g = static_cast<uint8_t>((static_cast<uint16_t>(src_g) * alpha +
                                                  static_cast<uint16_t>(dst_g) * inv_alpha + 127u) / 255u);
      const uint8_t out_b = static_cast<uint8_t>((static_cast<uint16_t>(src_b) * alpha +
                                                  static_cast<uint16_t>(dst_b) * inv_alpha + 127u) / 255u);
      *dst = packRgb565(out_r, out_g, out_b);
    }
  }

  return true;
}

}  // namespace

void Picture::reset() {
  free(data_);
  data_ = nullptr;
  size_ = 0;
}

void Picture::own(uint8_t* data, size_t size) {
  reset();
  data_ = data;
  size_ = size;
}

bool take(Picture& out, const char*& error) {
  out.reset();
  lv_display_t* disp = displayManager.getDisplay();
  lv_obj_t* screen = lv_screen_active();
  if (!disp || !screen) {
    error = "Display not ready";
    return false;
  }

  lv_refr_now(disp);
  Device::displayWaitDisplay();

  lv_area_t screen_area;
  getSnapshotAreaForObject(screen, screen_area);
  lv_draw_buf_t* draw_buf = lv_snapshot_take(screen, LV_COLOR_FORMAT_RGB565);
  if (!draw_buf) {
    error = "LVGL snapshot failed";
    return false;
  }

  // The popups on the top layer, then the light theme's screen corners on
  // the system layer (UIManager::applyScreenCorners), as the panel shows them.
  for (lv_obj_t* layer : {lv_display_get_layer_top(disp), lv_display_get_layer_sys(disp)}) {
    if (!layer || !hasVisibleDirectChildren(layer)) continue;
    lv_area_t layer_area;
    getSnapshotAreaForObject(layer, layer_area);
    lv_draw_buf_t* overlay_buf = lv_snapshot_take(layer, LV_COLOR_FORMAT_ARGB8888);
    if (!overlay_buf) {
      lv_draw_buf_destroy(draw_buf);
      error = "Popup overlay snapshot failed";
      return false;
    }

    const bool blended = blendArgb8888OverRgb565(draw_buf, screen_area, overlay_buf, layer_area, error);
    lv_draw_buf_destroy(overlay_buf);
    if (!blended) {
      lv_draw_buf_destroy(draw_buf);
      return false;
    }
  }

  const bool ok = encode_snapshot(draw_buf, out, error);
  lv_draw_buf_destroy(draw_buf);
  return ok;
}

}  // namespace ui_screenshot
