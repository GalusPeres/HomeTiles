#include "src/core/security/x25519.h"

#include <string.h>

// arduino-esp32 4.0 ships mbedTLS 4 (TF-PSA-Crypto), which removed the
// public ECP/MPI API: X25519 goes through PSA, which implements RFC 7748
// including the scalar clamping and the u-coordinate masking.
#include <psa/crypto.h>

#include "src/core/security/ht_crypto.h"

#if !defined(PSA_WANT_ECC_MONTGOMERY_255) || !defined(PSA_WANT_ALG_ECDH)
#error "The HomeTiles Bridge pairing needs X25519 ECDH in PSA crypto"
#endif

namespace x25519 {

namespace {

// scalar * point, or scalar * base point (the public key) when point is
// nullptr. PSA blinds the ladder with its own generator, which ESP-IDF feeds
// from the hardware RNG (MBEDTLS_PSA_DRIVER_GET_ENTROPY); the keys themselves
// still come from secure_random::fill.
bool multiply(const uint8_t scalar[kKeySize], const uint8_t* point,
              uint8_t out[kKeySize]) {
  if (psa_crypto_init() != PSA_SUCCESS) return false;
  psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_MONTGOMERY));
  psa_set_key_bits(&attributes, 255);
  psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_DERIVE | PSA_KEY_USAGE_EXPORT);
  psa_set_key_algorithm(&attributes, PSA_ALG_ECDH);

  mbedtls_svc_key_id_t key = MBEDTLS_SVC_KEY_ID_INIT;
  bool ok = psa_import_key(&attributes, scalar, kKeySize, &key) == PSA_SUCCESS;
  size_t written = 0;
  if (ok) {
    if (point) {
      ok = psa_raw_key_agreement(PSA_ALG_ECDH, key, point, kKeySize, out, kKeySize, &written) ==
           PSA_SUCCESS;
    } else {
      ok = psa_export_public_key(key, out, kKeySize, &written) == PSA_SUCCESS;
    }
    ok = ok && written == kKeySize;
  }
  psa_destroy_key(key);
  psa_reset_key_attributes(&attributes);
  if (!ok) ht_crypto::secureZero(out, kKeySize);
  return ok;
}

}  // namespace

bool publicKey(const uint8_t private_key[kKeySize], uint8_t public_key[kKeySize]) {
  if (!private_key || !public_key) return false;
  return multiply(private_key, nullptr, public_key);
}

bool sharedSecret(const uint8_t private_key[kKeySize],
                  const uint8_t peer_public_key[kKeySize], uint8_t out[kKeySize]) {
  if (!private_key || !peer_public_key || !out) return false;
  if (!multiply(private_key, peer_public_key, out)) return false;
  uint8_t any = 0;
  for (size_t i = 0; i < kKeySize; ++i) any |= out[i];
  if (any == 0) {
    ht_crypto::secureZero(out, kKeySize);
    return false;
  }
  return true;
}

bool selfTest() {
  static const uint8_t kAlicePrivate[kKeySize] = {
      0x77, 0x07, 0x6d, 0x0a, 0x73, 0x18, 0xa5, 0x7d, 0x3c, 0x16, 0xc1,
      0x72, 0x51, 0xb2, 0x66, 0x45, 0xdf, 0x4c, 0x2f, 0x87, 0xeb, 0xc0,
      0x99, 0x2a, 0xb1, 0x77, 0xfb, 0xa5, 0x1d, 0xb9, 0x2c, 0x2a};
  static const uint8_t kBobPublic[kKeySize] = {
      0xde, 0x9e, 0xdb, 0x7d, 0x7b, 0x7d, 0xc1, 0xb4, 0xd3, 0x5b, 0x61,
      0xc2, 0xec, 0xe4, 0x35, 0x37, 0x3f, 0x83, 0x43, 0xc8, 0x5b, 0x78,
      0x67, 0x4d, 0xad, 0xfc, 0x7e, 0x14, 0x6f, 0x88, 0x2b, 0x4f};
  static const uint8_t kShared[kKeySize] = {
      0x4a, 0x5d, 0x9d, 0x5b, 0xa4, 0xce, 0x2d, 0xe1, 0x72, 0x8e, 0x3b,
      0xf4, 0x80, 0x35, 0x0f, 0x25, 0xe0, 0x7e, 0x21, 0xc9, 0x47, 0xd1,
      0x9e, 0x33, 0x76, 0xf0, 0x9b, 0x3c, 0x1e, 0x16, 0x17, 0x42};
  uint8_t shared[kKeySize];
  const bool ok = sharedSecret(kAlicePrivate, kBobPublic, shared) &&
                  ht_crypto::equalConstantTime(shared, kShared, kKeySize);
  ht_crypto::secureZero(shared, sizeof(shared));
  return ok;
}

}  // namespace x25519
