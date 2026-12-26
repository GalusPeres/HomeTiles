#pragma once
#include <psa/crypto.h>
#define ESP_ROM_MD5_DIGEST_LEN 16
typedef psa_hash_operation_t md5_context_t;
static inline void esp_rom_md5_init(md5_context_t* c) { psa_crypto_init(); *c = psa_hash_operation_init(); psa_hash_setup(c, PSA_ALG_MD5); }
static inline void esp_rom_md5_update(md5_context_t* c, const void* p, uint32_t n) { psa_hash_update(c, (const uint8_t*)p, n); }
static inline void esp_rom_md5_final(uint8_t* out, md5_context_t* c) { size_t n = 0; psa_hash_finish(c, out, ESP_ROM_MD5_DIGEST_LEN, &n); }
