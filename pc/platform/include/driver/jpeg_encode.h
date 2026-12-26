#pragma once
// The ESP32-P4's JPEG encoder interface (Web Admin screenshots), encoded by
// libjpeg-turbo (platform/src/jpeg.cpp).
#include "driver/jpeg_types.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct ht_jpeg_encoder* jpeg_encoder_handle_t;
typedef struct { int intr_priority; int timeout_ms; } jpeg_encode_engine_cfg_t;
typedef enum { JPEG_ENC_ALLOC_INPUT_BUFFER, JPEG_ENC_ALLOC_OUTPUT_BUFFER } jpeg_enc_buffer_alloc_direction_t;
typedef struct { jpeg_enc_buffer_alloc_direction_t buffer_direction; } jpeg_encode_memory_alloc_cfg_t;
typedef struct { uint32_t height, width; jpeg_enc_input_format_t src_type; jpeg_down_sampling_type_t sub_sample; uint32_t image_quality; } jpeg_encode_cfg_t;
esp_err_t jpeg_new_encoder_engine(const jpeg_encode_engine_cfg_t* cfg, jpeg_encoder_handle_t* out);
esp_err_t jpeg_del_encoder_engine(jpeg_encoder_handle_t handle);
esp_err_t jpeg_encoder_process(jpeg_encoder_handle_t handle, const jpeg_encode_cfg_t* cfg, const uint8_t* in,
                               uint32_t in_size, uint8_t* out, uint32_t out_size, uint32_t* written);
void* jpeg_alloc_encoder_mem(size_t size, const jpeg_encode_memory_alloc_cfg_t* cfg, size_t* allocated);
#ifdef __cplusplus
}
#endif
