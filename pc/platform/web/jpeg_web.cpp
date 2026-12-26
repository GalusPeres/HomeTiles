// The ESP32-P4 JPEG interface for the browser build, on TJpgDec, the small
// decoder LVGL brings along. It takes baseline files, as the Bridge sends for
// covers and camera pictures. The output matches platform/src/jpeg.cpp and the
// hardware: rows and columns padded to whole MCU blocks with the last pixel,
// RGB565 little endian for the "BGR" element order and byte-swapped for "RGB".
// There is no encoder yet (the Web Admin's screenshot); the callers treat the
// refusal like a hardware encoder that cannot take a picture.
#include <stdlib.h>
#include <string.h>

#include "driver/jpeg_decode.h"
#include "driver/jpeg_encode.h"
#include "libs/tjpgd/tjpgd.h"

struct ht_jpeg_decoder { int unused; };
struct ht_jpeg_encoder { int unused; };

namespace {

// TJpgDec's work area, as LVGL's own decoder uses it (lv_tjpgd.c).
constexpr size_t kPool = 4096;

struct Job {
  const uint8_t* data;
  size_t length;
  size_t at;
  uint16_t* out;
  uint32_t stride;
  bool swap;
};

size_t input(JDEC* jd, uint8_t* buffer, size_t wanted) {
  Job* job = static_cast<Job*>(jd->device);
  const size_t left = job->length - job->at;
  const size_t n = wanted < left ? wanted : left;
  if (buffer) memcpy(buffer, job->data + job->at, n);
  job->at += n;
  return n;
}

// LVGL's TJpgDec writes three bytes per pixel: blue, green, red.
int output(JDEC* jd, void* bitmap, JRECT* rect) {
  Job* job = static_cast<Job*>(jd->device);
  const uint8_t* bgr = static_cast<const uint8_t*>(bitmap);
  for (unsigned y = rect->top; y <= rect->bottom; ++y) {
    uint16_t* line = job->out + static_cast<size_t>(y) * job->stride;
    for (unsigned x = rect->left; x <= rect->right; ++x, bgr += 3) {
      const uint16_t c = static_cast<uint16_t>(((bgr[2] & 0xF8) << 8) | ((bgr[1] & 0xFC) << 3) | (bgr[0] >> 3));
      line[x] = job->swap ? __builtin_bswap16(c) : c;
    }
  }
  return 1;
}

uint32_t up(uint32_t v, uint32_t to) { return (v + to - 1) / to * to; }

jpeg_down_sampling_type_t sampling(const JDEC& jd) {
  if (jd.ncomp == 1) return JPEG_DOWN_SAMPLING_GRAY;
  if (jd.msx == 2 && jd.msy == 2) return JPEG_DOWN_SAMPLING_YUV420;
  return jd.msx == 2 ? JPEG_DOWN_SAMPLING_YUV422 : JPEG_DOWN_SAMPLING_YUV444;
}

}  // namespace

extern "C" {

esp_err_t jpeg_new_decoder_engine(const jpeg_decode_engine_cfg_t*, jpeg_decoder_handle_t* out) {
  *out = new ht_jpeg_decoder();
  return ESP_OK;
}
esp_err_t jpeg_del_decoder_engine(jpeg_decoder_handle_t handle) { delete handle; return ESP_OK; }
void* jpeg_alloc_decoder_mem(size_t size, const jpeg_decode_memory_alloc_cfg_t*, size_t* allocated) {
  const size_t bytes = (size + 63) / 64 * 64;
  void* p = aligned_alloc(64, bytes ? bytes : 64);
  if (allocated) *allocated = p ? bytes : 0;
  return p;
}

esp_err_t jpeg_decoder_get_info(const uint8_t* data, uint32_t length, jpeg_decode_picture_info_t* out) {
  if (!data || !out) return ESP_ERR_INVALID_ARG;
  void* pool = malloc(kPool);
  if (!pool) return ESP_ERR_NO_MEM;
  JDEC jd;
  Job job{data, length, 0, nullptr, 0, false};
  const JRESULT rc = jd_prepare(&jd, input, pool, kPool, &job);
  if (rc == JDR_OK) {
    out->width = jd.width;
    out->height = jd.height;
    out->sample_method = sampling(jd);
  }
  free(pool);
  return rc == JDR_OK ? ESP_OK : ESP_ERR_INVALID_ARG;
}

esp_err_t jpeg_decoder_process(jpeg_decoder_handle_t handle, const jpeg_decode_cfg_t* cfg, const uint8_t* data,
                               uint32_t length, uint8_t* out, uint32_t out_size, uint32_t* written) {
  if (!handle || !cfg || !data || !out) return ESP_ERR_INVALID_ARG;
  if (cfg->output_format != JPEG_DECODE_OUT_FORMAT_RGB565) return ESP_ERR_NOT_SUPPORTED;
  void* pool = malloc(kPool);
  if (!pool) return ESP_ERR_NO_MEM;
  JDEC jd;
  Job job{data, length, 0, reinterpret_cast<uint16_t*>(out), 0, cfg->rgb_order == JPEG_DEC_RGB_ELEMENT_ORDER_RGB};
  JRESULT rc = jd_prepare(&jd, input, pool, kPool, &job);
  if (rc != JDR_OK) {
    free(pool);
    return ESP_ERR_INVALID_STATE;
  }
  const uint32_t w = jd.width, h = jd.height;
  const uint32_t stride = up(w, jd.msx * 8u), rows = up(h, jd.msy * 8u);
  if (static_cast<uint64_t>(stride) * rows * 2 > out_size) {
    free(pool);
    return ESP_ERR_INVALID_SIZE;
  }
  job.stride = stride;
  rc = jd_decomp(&jd, output, 0);
  free(pool);
  if (rc != JDR_OK) return ESP_ERR_INVALID_STATE;
  uint16_t* pixels = job.out;
  for (uint32_t y = 0; y < h; ++y) {
    uint16_t* line = pixels + static_cast<size_t>(y) * stride;
    for (uint32_t x = w; x < stride; ++x) line[x] = line[w - 1];
  }
  for (uint32_t y = h; y < rows; ++y) {
    memcpy(pixels + static_cast<size_t>(y) * stride, pixels + static_cast<size_t>(h - 1) * stride, stride * 2);
  }
  if (written) *written = stride * rows * 2;
  return ESP_OK;
}

esp_err_t jpeg_new_encoder_engine(const jpeg_encode_engine_cfg_t*, jpeg_encoder_handle_t* out) {
  *out = new ht_jpeg_encoder();
  return ESP_OK;
}
esp_err_t jpeg_del_encoder_engine(jpeg_encoder_handle_t handle) { delete handle; return ESP_OK; }
void* jpeg_alloc_encoder_mem(size_t size, const jpeg_encode_memory_alloc_cfg_t*, size_t* allocated) {
  return jpeg_alloc_decoder_mem(size, nullptr, allocated);
}
esp_err_t jpeg_encoder_process(jpeg_encoder_handle_t, const jpeg_encode_cfg_t*, const uint8_t*, uint32_t, uint8_t*,
                               uint32_t, uint32_t*) {
  return ESP_ERR_NOT_SUPPORTED;
}

}  // extern "C"
