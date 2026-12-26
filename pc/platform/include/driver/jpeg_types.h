#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
typedef enum { JPEG_DECODE_OUT_FORMAT_RGB888, JPEG_DECODE_OUT_FORMAT_RGB565, JPEG_DECODE_OUT_FORMAT_GRAY } jpeg_dec_output_format_t;
typedef enum { JPEG_DEC_RGB_ELEMENT_ORDER_BGR, JPEG_DEC_RGB_ELEMENT_ORDER_RGB } jpeg_dec_rgb_element_order_t;
typedef enum { JPEG_YUV_RGB_CONV_STD_BT601, JPEG_YUV_RGB_CONV_STD_BT709 } jpeg_yuv_rgb_conv_std_t;
typedef enum { JPEG_DOWN_SAMPLING_YUV444, JPEG_DOWN_SAMPLING_YUV422, JPEG_DOWN_SAMPLING_YUV420, JPEG_DOWN_SAMPLING_GRAY } jpeg_down_sampling_type_t;
typedef enum { JPEG_ENCODE_IN_FORMAT_RGB888, JPEG_ENCODE_IN_FORMAT_RGB565, JPEG_ENCODE_IN_FORMAT_GRAY } jpeg_enc_input_format_t;
