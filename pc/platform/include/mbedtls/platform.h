#pragma once
#include_next <mbedtls/platform.h>
#include <stddef.h>
// Alpine's library has fixed allocators. The shared code moves TLS buffers to
// PSRAM with this call; there is only one kind of memory here.
static inline int ht_mbedtls_set_allocators(void* (*c)(size_t, size_t), void (*f)(void*)) { (void)c; (void)f; return 0; }
#define mbedtls_platform_set_calloc_free ht_mbedtls_set_allocators
