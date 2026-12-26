// The ESP32-P4 JPEG decoder interface on the Raspberry Pi's video block
// (jpeg_hardware.cpp) or else libjpeg-turbo. The output matches the
// hardware's: rows and columns padded to whole MCU blocks, RGB565 little
// endian for the "BGR" element order and byte-swapped for "RGB".
#include "driver/jpeg_decode.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <vector>

#include <jpeglib.h>

#include "ht_jpeg_hardware.h"

struct ht_jpeg_decoder { std::vector<uint8_t> row; };

namespace {

struct Failure { jpeg_error_mgr mgr; jmp_buf back; };
void on_error(j_common_ptr info) { longjmp(reinterpret_cast<Failure*>(info->err)->back, 1); }
void on_message(j_common_ptr) {}

void mcu_size(const jpeg_decompress_struct& info, uint32_t* w, uint32_t* h) {
  *w = static_cast<uint32_t>(info.max_h_samp_factor) * 8;
  *h = static_cast<uint32_t>(info.max_v_samp_factor) * 8;
}

uint32_t up(uint32_t v, uint32_t to) { return (v + to - 1) / to * to; }

}  // namespace

extern "C" {

esp_err_t jpeg_new_decoder_engine(const jpeg_decode_engine_cfg_t*, jpeg_decoder_handle_t* out) {
  *out = new ht_jpeg_decoder();
  return ESP_OK;
}

esp_err_t jpeg_del_decoder_engine(jpeg_decoder_handle_t handle) { delete handle; return ESP_OK; }

void* jpeg_alloc_decoder_mem(size_t size, const jpeg_decode_memory_alloc_cfg_t*, size_t* allocated) {
  const size_t bytes = (size + 63) / 64 * 64;
#ifdef _WIN32
  // Freed with free(): Windows' aligned blocks would need _aligned_free().
  // A PC needs no 64-byte alignment for the decoder's output.
  void* p = malloc(bytes ? bytes : 64);
#else
  void* p = aligned_alloc(64, bytes ? bytes : 64);
#endif
  if (allocated) *allocated = p ? bytes : 0;
  return p;
}

esp_err_t jpeg_decoder_get_info(const uint8_t* data, uint32_t length, jpeg_decode_picture_info_t* out) {
  jpeg_decompress_struct info{};
  Failure failure;
  info.err = jpeg_std_error(&failure.mgr);
  failure.mgr.error_exit = on_error;
  failure.mgr.output_message = on_message;
  if (setjmp(failure.back)) { jpeg_destroy_decompress(&info); return ESP_ERR_INVALID_ARG; }
  jpeg_create_decompress(&info);
  jpeg_mem_src(&info, data, length);
  jpeg_read_header(&info, TRUE);
  out->width = info.image_width;
  out->height = info.image_height;
  out->sample_method = info.num_components == 1 ? JPEG_DOWN_SAMPLING_GRAY
                       : info.max_h_samp_factor == 2 && info.max_v_samp_factor == 2 ? JPEG_DOWN_SAMPLING_YUV420
                       : info.max_h_samp_factor == 2 ? JPEG_DOWN_SAMPLING_YUV422 : JPEG_DOWN_SAMPLING_YUV444;
  // The hardware refuses progressive files; the callers have their own
  // software path for those, and this decoder simply takes them.
  jpeg_destroy_decompress(&info);
  return ESP_OK;
}

esp_err_t jpeg_decoder_process(jpeg_decoder_handle_t handle, const jpeg_decode_cfg_t* cfg, const uint8_t* data,
                               uint32_t length, uint8_t* out, uint32_t out_size, uint32_t* written) {
  if (!handle || !data || !out) return ESP_ERR_INVALID_ARG;
  if (cfg->output_format != JPEG_DECODE_OUT_FORMAT_RGB565) return ESP_ERR_NOT_SUPPORTED;
  jpeg_decompress_struct info{};
  Failure failure;
  info.err = jpeg_std_error(&failure.mgr);
  failure.mgr.error_exit = on_error;
  failure.mgr.output_message = on_message;
  if (setjmp(failure.back)) { jpeg_destroy_decompress(&info); return ESP_ERR_INVALID_STATE; }
  jpeg_create_decompress(&info);
  jpeg_mem_src(&info, data, length);
  jpeg_read_header(&info, TRUE);
  uint32_t mcu_w, mcu_h;
  mcu_size(info, &mcu_w, &mcu_h);
  const uint32_t w = info.image_width, h = info.image_height;
  const uint32_t stride = up(w, mcu_w), rows = up(h, mcu_h);
  if (static_cast<uint64_t>(stride) * rows * 2 > out_size) { jpeg_destroy_decompress(&info); return ESP_ERR_INVALID_SIZE; }
  // The video block takes ordinary color pictures only.
  const bool ordinary = !info.progressive_mode && !info.arith_code && info.num_components == 3 && info.data_precision == 8;
  const HtJpegJob job{data, length, static_cast<int>(w), static_cast<int>(h), reinterpret_cast<uint16_t*>(out),
                      static_cast<int>(stride), static_cast<int>(rows), cfg->rgb_order == JPEG_DEC_RGB_ELEMENT_ORDER_RGB};
  const bool hardware = ordinary && ht_jpeg_hardware_wanted(job.width, job.height);
  if (hardware && ht_jpeg_hardware_proven() && ht_jpeg_hardware_decode(job, 0)) {
    jpeg_destroy_decompress(&info);
    if (written) *written = stride * rows * 2;
    return ESP_OK;
  }
  timespec before, after;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &before);
  info.out_color_space = JCS_RGB565;
  info.dither_mode = JDITHER_NONE;
  info.dct_method = JDCT_IFAST;
  jpeg_start_decompress(&info);
  uint16_t* pixels = reinterpret_cast<uint16_t*>(out);
  while (info.output_scanline < h) {
    uint16_t* line = pixels + static_cast<size_t>(info.output_scanline) * stride;
    JSAMPROW row = reinterpret_cast<JSAMPROW>(line);
    jpeg_read_scanlines(&info, &row, 1);
    for (uint32_t x = w; x < stride; ++x) line[x] = line[w - 1];
    if (cfg->rgb_order == JPEG_DEC_RGB_ELEMENT_ORDER_RGB) {
      for (uint32_t x = 0; x < stride; ++x) line[x] = __builtin_bswap16(line[x]);
    }
  }
  for (uint32_t y = h; y < rows; ++y) memcpy(pixels + static_cast<size_t>(y) * stride, pixels + static_cast<size_t>(h - 1) * stride, stride * 2);
  jpeg_finish_decompress(&info);
  jpeg_destroy_decompress(&info);
  if (written) *written = stride * rows * 2;
  if (hardware && !ht_jpeg_hardware_proven()) {
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &after);
    ht_jpeg_hardware_decode(job, static_cast<uint32_t>((after.tv_sec - before.tv_sec) * 1000000 + (after.tv_nsec - before.tv_nsec) / 1000));
  }
  return ESP_OK;
}

}  // extern "C"

#include "driver/jpeg_encode.h"

struct ht_jpeg_encoder { int unused; };

extern "C" {

esp_err_t jpeg_new_encoder_engine(const jpeg_encode_engine_cfg_t*, jpeg_encoder_handle_t* out) { *out = new ht_jpeg_encoder(); return ESP_OK; }
esp_err_t jpeg_del_encoder_engine(jpeg_encoder_handle_t handle) { delete handle; return ESP_OK; }
void* jpeg_alloc_encoder_mem(size_t size, const jpeg_encode_memory_alloc_cfg_t*, size_t* allocated) {
  return jpeg_alloc_decoder_mem(size, nullptr, allocated);
}

esp_err_t jpeg_encoder_process(jpeg_encoder_handle_t handle, const jpeg_encode_cfg_t* cfg, const uint8_t* in,
                               uint32_t in_size, uint8_t* out, uint32_t out_size, uint32_t* written) {
  if (!handle || !in || !out) return ESP_ERR_INVALID_ARG;
  if (cfg->src_type != JPEG_ENCODE_IN_FORMAT_RGB565) return ESP_ERR_NOT_SUPPORTED;
  if (static_cast<uint64_t>(cfg->width) * cfg->height * 2 > in_size) return ESP_ERR_INVALID_SIZE;
  jpeg_compress_struct info{};
  Failure failure;
  info.err = jpeg_std_error(&failure.mgr);
  failure.mgr.error_exit = on_error;
  failure.mgr.output_message = on_message;
  unsigned char* bytes = nullptr;
  unsigned long size = 0;
  if (setjmp(failure.back)) { jpeg_destroy_compress(&info); free(bytes); return ESP_FAIL; }
  jpeg_create_compress(&info);
  jpeg_mem_dest(&info, &bytes, &size);
  info.image_width = cfg->width;
  info.image_height = cfg->height;
  info.input_components = 3;
  info.in_color_space = JCS_RGB;
  jpeg_set_defaults(&info);
  jpeg_set_quality(&info, static_cast<int>(cfg->image_quality), TRUE);
  const bool half_w = cfg->sub_sample != JPEG_DOWN_SAMPLING_YUV444;
  info.comp_info[0].h_samp_factor = half_w ? 2 : 1;
  info.comp_info[0].v_samp_factor = cfg->sub_sample == JPEG_DOWN_SAMPLING_YUV420 ? 2 : 1;
  jpeg_start_compress(&info, TRUE);
  uint8_t* row = static_cast<uint8_t*>(malloc(static_cast<size_t>(cfg->width) * 3));
  const uint16_t* pixels = reinterpret_cast<const uint16_t*>(in);
  while (info.next_scanline < cfg->height) {
    const uint16_t* line = pixels + static_cast<size_t>(info.next_scanline) * cfg->width;
    for (uint32_t x = 0; x < cfg->width; ++x) {
      const uint32_t c = line[x], r = c >> 11, g = (c >> 5) & 63, b = c & 31;
      row[x * 3] = static_cast<uint8_t>((r << 3) | (r >> 2));
      row[x * 3 + 1] = static_cast<uint8_t>((g << 2) | (g >> 4));
      row[x * 3 + 2] = static_cast<uint8_t>((b << 3) | (b >> 2));
    }
    JSAMPROW at = row;
    jpeg_write_scanlines(&info, &at, 1);
  }
  free(row);
  jpeg_finish_compress(&info);
  jpeg_destroy_compress(&info);
  const bool fits = size <= out_size;
  if (fits) { memcpy(out, bytes, size); if (written) *written = static_cast<uint32_t>(size); }
  free(bytes);
  return fits ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

}  // extern "C"
