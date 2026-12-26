#pragma once
// The ESP32-P4's JPEG decoder interface, decoded by libjpeg-turbo
// (platform/src/jpeg.cpp).
#include "driver/jpeg_types.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct ht_jpeg_decoder* jpeg_decoder_handle_t;
typedef struct { int intr_priority; int timeout_ms; } jpeg_decode_engine_cfg_t;
typedef enum { JPEG_DEC_ALLOC_INPUT_BUFFER, JPEG_DEC_ALLOC_OUTPUT_BUFFER } jpeg_dec_buffer_alloc_direction_t;
typedef struct { jpeg_dec_buffer_alloc_direction_t buffer_direction; } jpeg_decode_memory_alloc_cfg_t;
typedef struct { uint32_t width, height; jpeg_down_sampling_type_t sample_method; } jpeg_decode_picture_info_t;
typedef struct { jpeg_dec_output_format_t output_format; jpeg_dec_rgb_element_order_t rgb_order; jpeg_yuv_rgb_conv_std_t conv_std; } jpeg_decode_cfg_t;
esp_err_t jpeg_new_decoder_engine(const jpeg_decode_engine_cfg_t* cfg, jpeg_decoder_handle_t* out);
esp_err_t jpeg_del_decoder_engine(jpeg_decoder_handle_t handle);
esp_err_t jpeg_decoder_get_info(const uint8_t* data, uint32_t length, jpeg_decode_picture_info_t* info);
// Like the hardware: rows and columns are padded to whole 16-pixel blocks.
esp_err_t jpeg_decoder_process(jpeg_decoder_handle_t handle, const jpeg_decode_cfg_t* cfg, const uint8_t* data,
                               uint32_t length, uint8_t* out, uint32_t out_size, uint32_t* written);
void* jpeg_alloc_decoder_mem(size_t size, const jpeg_decode_memory_alloc_cfg_t* cfg, size_t* allocated);
#ifdef __cplusplus
}
#endif
