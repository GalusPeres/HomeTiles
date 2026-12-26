// The firmware is built without TLS 1.3, Alpine's library has it. A server may
// then send session tickets after the handshake, which mbedTLS reports through
// the return value of a read; NetworkClientSecure would take that for an error
// and close the connection. Linked with --wrap=mbedtls_ssl_read.
#include <mbedtls/ssl.h>

extern "C" {
int __real_mbedtls_ssl_read(mbedtls_ssl_context* ssl, unsigned char* out, size_t length);
int __wrap_mbedtls_ssl_read(mbedtls_ssl_context* ssl, unsigned char* out, size_t length) {
  int result;
  do result = __real_mbedtls_ssl_read(ssl, out, length);
  while (result == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET);
  return result;
}
}
