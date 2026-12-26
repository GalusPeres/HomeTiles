// mbedTLS's own network layer for Windows hands a socket number to Winsock as
// a SOCKET handle. HomeTiles' sockets are numbers of its own (sockets_win.cpp),
// so every TLS handshake failed: the Windows build of mbedTLS leaves that
// layer out (MBEDTLS_NET_C, tools/build-windows.sh), and the two functions the
// TLS client uses (ssl_client.cpp) come from here, written like mbedTLS's POSIX
// version over HomeTiles' POSIX sockets.
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>

#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"

namespace {

int socket_of(void* ctx) { return static_cast<mbedtls_net_context*>(ctx)->fd; }

// Like mbedTLS: only a non-blocking socket "would block".
bool would_block(int fd, int err) {
  const bool nonblocking = (fcntl(fd, F_GETFL) & O_NONBLOCK) != 0;
  errno = err;
  return nonblocking && err == EAGAIN;
}

}  // namespace

int mbedtls_net_recv(void* ctx, unsigned char* buf, size_t len) {
  const int fd = socket_of(ctx);
  if (fd < 0) return MBEDTLS_ERR_NET_INVALID_CONTEXT;
  const ssize_t got = recv(fd, buf, len, 0);
  if (got >= 0) return static_cast<int>(got);
  const int err = errno;
  if (would_block(fd, err) || err == EINTR) return MBEDTLS_ERR_SSL_WANT_READ;
  if (err == EPIPE || err == ECONNRESET) return MBEDTLS_ERR_NET_CONN_RESET;
  return MBEDTLS_ERR_NET_RECV_FAILED;
}

int mbedtls_net_send(void* ctx, const unsigned char* buf, size_t len) {
  const int fd = socket_of(ctx);
  if (fd < 0) return MBEDTLS_ERR_NET_INVALID_CONTEXT;
  const ssize_t sent = send(fd, buf, len, 0);
  if (sent >= 0) return static_cast<int>(sent);
  const int err = errno;
  if (would_block(fd, err) || err == EINTR) return MBEDTLS_ERR_SSL_WANT_WRITE;
  if (err == EPIPE || err == ECONNRESET) return MBEDTLS_ERR_NET_CONN_RESET;
  return MBEDTLS_ERR_NET_SEND_FAILED;
}
