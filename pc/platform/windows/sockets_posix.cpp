// The POSIX socket functions of the Windows build, over Winsock
// (sockets_win.cpp). Sockets are file numbers from 1000 on; close(), read(),
// write(), fcntl() and ioctl() serve them and files of Windows' C library
// alike, as HomeTiles' code expects from Linux and the ESP32.
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>

#include "ht_winsock.h"

namespace {

// MSG_DONTWAIT is done here, the signal flags are Linux's only.
int winsock_flags(int flags) { return flags & (MSG_OOB | MSG_PEEK | MSG_WAITALL | MSG_DONTROUTE); }
int dontwait(int flags) { return (flags & MSG_DONTWAIT) != 0; }

int parse_ipv4(const char* text, uint32_t* out) {
  // Four decimal parts only, like inet_pton.
  uint32_t value = 0;
  for (int part = 0; part < 4; ++part) {
    if (*text < '0' || *text > '9') return 0;
    unsigned n = 0;
    int digits = 0;
    while (*text >= '0' && *text <= '9') {
      n = n * 10 + static_cast<unsigned>(*text++ - '0');
      if (++digits > 3 || n > 255) return 0;
    }
    value = value << 8 | n;
    if (part < 3 && *text++ != '.') return 0;
  }
  if (*text) return 0;
  *out = htonl(value);
  return 1;
}

int parse_ipv6(const char* text, uint8_t* out) {
  uint16_t words[8] = {};
  int count = 0, gap = -1;
  const char* at = text;
  if (at[0] == ':' && at[1] == ':') { gap = 0; at += 2; if (!*at) { memset(out, 0, 16); return 1; } }
  while (*at && count < 8) {
    // An IPv4 tail (::ffff:1.2.3.4).
    if (strchr(at, '.') && count <= 6) {
      uint32_t v4;
      if (!parse_ipv4(at, &v4)) return 0;
      v4 = ntohl(v4);
      words[count++] = static_cast<uint16_t>(v4 >> 16);
      words[count++] = static_cast<uint16_t>(v4);
      at += strlen(at);
      break;
    }
    unsigned n = 0;
    int digits = 0;
    while (true) {
      const char c = *at;
      int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
      if (d < 0) break;
      n = n << 4 | static_cast<unsigned>(d);
      if (++digits > 4) return 0;
      ++at;
    }
    if (!digits) return 0;
    words[count++] = static_cast<uint16_t>(n);
    if (!*at) break;
    if (*at != ':') return 0;
    ++at;
    if (*at == ':') {
      if (gap >= 0) return 0;
      gap = count;
      ++at;
      if (!*at) break;
    }
  }
  if (*at) return 0;
  uint16_t full[8] = {};
  if (gap >= 0) {
    const int tail = count - gap;
    for (int i = 0; i < gap; ++i) full[i] = words[i];
    for (int i = 0; i < tail; ++i) full[8 - tail + i] = words[gap + i];
  } else {
    if (count != 8) return 0;
    for (int i = 0; i < 8; ++i) full[i] = words[i];
  }
  for (int i = 0; i < 8; ++i) { out[i * 2] = static_cast<uint8_t>(full[i] >> 8); out[i * 2 + 1] = static_cast<uint8_t>(full[i]); }
  return 1;
}

}  // namespace

extern "C" {

const struct in6_addr in6addr_any = {};
const struct in6_addr in6addr_loopback = {{{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}}};
int h_errno = 0;

int socket(int domain, int type, int protocol) {
  return htw_socket(domain, type & ~(SOCK_NONBLOCK | SOCK_CLOEXEC), protocol, (type & SOCK_NONBLOCK) != 0);
}
int bind(int fd, const struct sockaddr* addr, socklen_t len) { return htw_bind(fd, addr, len); }
int listen(int fd, int backlog) { return htw_listen(fd, backlog); }
int accept(int fd, struct sockaddr* addr, socklen_t* len) { return htw_accept(fd, addr, len, 0); }
int accept4(int fd, struct sockaddr* addr, socklen_t* len, int flags) { return htw_accept(fd, addr, len, (flags & SOCK_NONBLOCK) != 0); }
int connect(int fd, const struct sockaddr* addr, socklen_t len) { return htw_connect(fd, addr, len); }
ssize_t send(int fd, const void* data, size_t len, int flags) { return htw_send(fd, data, len, winsock_flags(flags), dontwait(flags)); }
ssize_t recv(int fd, void* data, size_t len, int flags) { return htw_recv(fd, data, len, winsock_flags(flags), dontwait(flags)); }
ssize_t sendto(int fd, const void* data, size_t len, int flags, const struct sockaddr* to, socklen_t to_len) {
  return htw_sendto(fd, data, len, winsock_flags(flags), dontwait(flags), to, to_len);
}
ssize_t recvfrom(int fd, void* data, size_t len, int flags, struct sockaddr* from, socklen_t* from_len) {
  return htw_recvfrom(fd, data, len, winsock_flags(flags), dontwait(flags), from, from_len);
}
int shutdown(int fd, int how) { return htw_shutdown(fd, how); }
int getpeername(int fd, struct sockaddr* addr, socklen_t* len) { return htw_getpeername(fd, addr, len); }
int getsockname(int fd, struct sockaddr* addr, socklen_t* len) { return htw_getsockname(fd, addr, len); }

int setsockopt(int fd, int level, int name, const void* value, socklen_t len) {
  if (level == SOL_SOCKET && (name == SO_RCVTIMEO || name == SO_SNDTIMEO)) {
    if (!value || len < static_cast<socklen_t>(sizeof(timeval))) { errno = EINVAL; return -1; }
    const timeval* tv = static_cast<const timeval*>(value);
    const int ms = static_cast<int>(tv->tv_sec * 1000 + tv->tv_usec / 1000);
    // 0 waits for ever on both systems; under a millisecond is not nothing.
    const int value_ms = ms == 0 && tv->tv_usec > 0 ? 1 : ms;
    return htw_setsockopt(fd, level, name, &value_ms, sizeof(value_ms));
  }
  return htw_setsockopt(fd, level, name, value, len);
}

int getsockopt(int fd, int level, int name, void* value, socklen_t* len) {
  if (level == SOL_SOCKET && (name == SO_RCVTIMEO || name == SO_SNDTIMEO)) {
    if (!value || !len || *len < static_cast<socklen_t>(sizeof(timeval))) { errno = EINVAL; return -1; }
    int ms = 0, n = sizeof(ms);
    if (htw_getsockopt(fd, level, name, &ms, &n) != 0) return -1;
    timeval* tv = static_cast<timeval*>(value);
    tv->tv_sec = ms / 1000;
    tv->tv_usec = (ms % 1000) * 1000;
    *len = sizeof(timeval);
    return 0;
  }
  return htw_getsockopt(fd, level, name, value, len);
}

int close(int fd) { return htw_is_socket(fd) ? htw_close(fd) : _close(fd); }
int read(int fd, void* data, unsigned int len) {
  return htw_is_socket(fd) ? static_cast<int>(htw_recv(fd, data, len, 0, 0)) : _read(fd, data, len);
}
int write(int fd, const void* data, unsigned int len) {
  return htw_is_socket(fd) ? static_cast<int>(htw_send(fd, data, len, 0, 0)) : _write(fd, data, len);
}

int fcntl(int fd, int cmd, ...) {
  va_list args;
  va_start(args, cmd);
  const int arg = cmd == F_SETFL || cmd == F_SETFD ? va_arg(args, int) : 0;
  va_end(args);
  const bool sock = htw_is_socket(fd);
  switch (cmd) {
    case F_GETFL: return O_RDWR | (sock && htw_nonblocking(fd) ? O_NONBLOCK : 0);
    case F_SETFL: return sock ? htw_set_nonblocking(fd, (arg & O_NONBLOCK) != 0) : 0;
    case F_GETFD: return FD_CLOEXEC;
    case F_SETFD: return 0;
  }
  errno = EINVAL;
  return -1;
}

int ioctl(int fd, unsigned long request, ...) {
  va_list args;
  va_start(args, request);
  int* arg = va_arg(args, int*);
  va_end(args);
  if (!htw_is_socket(fd)) { errno = ENOTSOCK; return -1; }
  if (request == FIONREAD) {
    const int n = htw_available(fd);
    if (n < 0) return -1;
    *arg = n;
    return 0;
  }
  if (request == FIONBIO) return htw_set_nonblocking(fd, *arg != 0);
  errno = EINVAL;
  return -1;
}

int select(int nfds, fd_set* readable, fd_set* writable, fd_set* failed, struct timeval* timeout) {
  const int ms = timeout ? static_cast<int>(timeout->tv_sec * 1000 + (timeout->tv_usec + 999) / 1000) : -1;
  return htw_select(nfds, readable ? readable->bits : nullptr, writable ? writable->bits : nullptr,
                    failed ? failed->bits : nullptr, ms);
}

int poll(struct pollfd* fds, nfds_t n, int timeout_ms) {
  static_assert(sizeof(pollfd) == sizeof(htw_poll), "pollfd records");
  return htw_poll_fds(reinterpret_cast<htw_poll*>(fds), n, timeout_ms);
}

int inet_pton(int family, const char* text, void* out) {
  if (!text || !out) return 0;
  if (family == AF_INET) return parse_ipv4(text, static_cast<uint32_t*>(out));
  if (family == AF_INET6) return parse_ipv6(text, static_cast<uint8_t*>(out));
  errno = EAFNOSUPPORT;
  return -1;
}

const char* inet_ntop(int family, const void* addr, char* out, socklen_t size) {
  char text[INET6_ADDRSTRLEN];
  if (family == AF_INET) {
    const uint8_t* b = static_cast<const uint8_t*>(addr);
    snprintf(text, sizeof(text), "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
  } else if (family == AF_INET6) {
    const uint8_t* b = static_cast<const uint8_t*>(addr);
    uint16_t w[8];
    for (int i = 0; i < 8; ++i) w[i] = static_cast<uint16_t>(b[i * 2] << 8 | b[i * 2 + 1]);
    // The longest run of zero words (two or more) becomes "::".
    int best = -1, best_len = 0;
    for (int i = 0; i < 8;) {
      if (w[i]) { ++i; continue; }
      int j = i;
      while (j < 8 && !w[j]) ++j;
      if (j - i > best_len && j - i >= 2) { best = i; best_len = j - i; }
      i = j;
    }
    char* at = text;
    for (int i = 0; i < 8; ++i) {
      if (i == best) { at += sprintf(at, i == 0 ? "::" : ":"); i += best_len - 1; continue; }
      at += sprintf(at, "%x%s", w[i], i < 7 ? ":" : "");
    }
    if (best >= 0 && best + best_len == 8 && at[-1] == ':' && at[-2] != ':') *at++ = ':';
    *at = 0;
  } else {
    errno = EAFNOSUPPORT;
    return nullptr;
  }
  if (strlen(text) + 1 > static_cast<size_t>(size)) { errno = ENOSPC; return nullptr; }
  strcpy(out, text);
  return out;
}

in_addr_t inet_addr(const char* text) {
  uint32_t v;
  return text && parse_ipv4(text, &v) ? v : 0xffffffffu;  // INADDR_NONE
}
int inet_aton(const char* text, struct in_addr* out) {
  uint32_t v;
  if (!text || !parse_ipv4(text, &v)) return 0;
  if (out) out->s_addr = v;
  return 1;
}
char* inet_ntoa(struct in_addr addr) {
  static thread_local char text[INET_ADDRSTRLEN];
  inet_ntop(AF_INET, &addr, text, sizeof(text));
  return text;
}

int getaddrinfo(const char* host, const char* service, const struct addrinfo* hints, struct addrinfo** out) {
  if (!out) return EAI_FAIL;
  *out = nullptr;
  htw_address found[16];
  char canonical[256] = "";
  const int n = htw_getaddrinfo(host, service, hints ? hints->ai_flags : 0, hints ? hints->ai_family : AF_UNSPEC,
                                hints ? hints->ai_socktype : 0, hints ? hints->ai_protocol : 0, found, 16, canonical,
                                sizeof(canonical));
  if (n < 0) return n;
  addrinfo* first = nullptr;
  addrinfo** link = &first;
  for (int i = 0; i < n; ++i) {
    // One block per address: the record, then its socket address.
    addrinfo* ai = static_cast<addrinfo*>(calloc(1, sizeof(addrinfo) + sizeof(sockaddr_storage)));
    if (!ai) { freeaddrinfo(first); return EAI_MEMORY; }
    ai->ai_family = found[i].family;
    ai->ai_socktype = found[i].socktype;
    ai->ai_protocol = found[i].protocol;
    ai->ai_addrlen = found[i].addrlen;
    ai->ai_addr = reinterpret_cast<sockaddr*>(ai + 1);
    memcpy(ai->ai_addr, found[i].addr, static_cast<size_t>(found[i].addrlen));
    if (i == 0 && canonical[0]) ai->ai_canonname = strdup(canonical);
    *link = ai;
    link = &ai->ai_next;
  }
  *out = first;
  return n ? 0 : EAI_NONAME;
}

void freeaddrinfo(struct addrinfo* list) {
  while (list) {
    addrinfo* next = list->ai_next;
    free(list->ai_canonname);
    free(list);
    list = next;
  }
}

const char* gai_strerror(int code) {
  switch (code) {
    case EAI_BADFLAGS: return "Bad value for ai_flags";
    case EAI_NONAME: return "Name does not resolve";
    case EAI_AGAIN: return "Try again";
    case EAI_FAIL: return "Non-recoverable error";
    case EAI_FAMILY: return "Unrecognized address family or invalid length";
    case EAI_SOCKTYPE: return "Unrecognized socket type";
    case EAI_SERVICE: return "Unrecognized service";
    case EAI_MEMORY: return "Out of memory";
    case EAI_SYSTEM: return "System error";
  }
  return "Unknown error";
}

int getnameinfo(const struct sockaddr* addr, socklen_t len, char* host, socklen_t host_len, char* serv, socklen_t serv_len, int flags) {
  return htw_getnameinfo(addr, len, host, host_len, serv, serv_len, flags);
}

struct hostent* gethostbyname(const char* name) {
  static thread_local hostent entry;
  static thread_local char entry_name[256];
  static thread_local in_addr addresses[8];
  static thread_local char* list[9];
  static thread_local char* no_aliases[1];
  htw_address found[8];
  const int n = htw_getaddrinfo(name, nullptr, 0, AF_INET, SOCK_STREAM, 0, found, 8, nullptr, 0);
  if (n <= 0) { h_errno = 1; return nullptr; }
  for (int i = 0; i < n; ++i) {
    memcpy(&addresses[i], &reinterpret_cast<const sockaddr_in*>(found[i].addr)->sin_addr, sizeof(in_addr));
    list[i] = reinterpret_cast<char*>(&addresses[i]);
  }
  list[n] = nullptr;
  snprintf(entry_name, sizeof(entry_name), "%s", name);
  entry.h_name = entry_name;
  entry.h_aliases = no_aliases;
  entry.h_addrtype = AF_INET;
  entry.h_length = sizeof(in_addr);
  entry.h_addr_list = list;
  return &entry;
}

int gethostname(char* name, size_t len) { return htw_gethostname(name, static_cast<int>(len)); }

unsigned int if_nametoindex(const char*) { return 0; }

}  // extern "C"
