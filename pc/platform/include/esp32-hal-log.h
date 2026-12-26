#pragma once
#include <inttypes.h>
#include <stdio.h>
#include "esp_log.h"
#define log_v(...) ((void)0)
#define log_d(...) ((void)0)
#define log_i(...) ((void)0)
// The firmware builds have the Arduino core's own messages off as well: a
// missing optional setting would print one line each.
#if defined(HOMETILES_ARDUINO_LOG)
#define log_w(fmt, ...) fprintf(stderr, "[W][%s:%d] " fmt "\n", __func__, __LINE__, ##__VA_ARGS__)
#define log_e(fmt, ...) fprintf(stderr, "[E][%s:%d] " fmt "\n", __func__, __LINE__, ##__VA_ARGS__)
#else
#define log_w(...) ((void)0)
#define log_e(...) ((void)0)
#endif
#define log_n(fmt, ...) fprintf(stderr, "[N] " fmt "\n", ##__VA_ARGS__)
#include <string.h>
static inline const char* pathToFileName(const char* path) { const char* at = strrchr(path, '/'); return at ? at + 1 : path; }
