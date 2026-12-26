// Winsock behind the POSIX socket functions (sockets_posix.cpp): a table from
// file numbers to SOCKET handles, Winsock's errors as errno, and the places
// where Windows answers differently from Linux:
// - a failed non-blocking connect shows in select()'s third set and in poll()
//   as an error; POSIX code waits for it as "writable" with SO_ERROR set,
// - an accepted socket would inherit "non-blocking" from its listener,
// - SO_REUSEADDR would let a second program take the same port: ignored.
#define FD_SETSIZE 2048
#include <winsock2.h>
#include <ws2tcpip.h>

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <mutex>
#include <vector>

#include "ht_winsock.h"

namespace {

struct Slot {
  SOCKET s = INVALID_SOCKET;
  bool nonblocking = false;
};

std::mutex g_mutex;
Slot g_slots[HTW_SOCKETS];
int g_next = 0;  // numbers go round, so a closed one is not handed out again at once

int to_errno(int wsa) {
  switch (wsa) {
    case WSAEWOULDBLOCK: return EAGAIN;
    case WSAEINPROGRESS: return EINPROGRESS;
    case WSAEALREADY: return EALREADY;
    case WSAENOTSOCK: return ENOTSOCK;
    case WSAEDESTADDRREQ: return EDESTADDRREQ;
    case WSAEMSGSIZE: return EMSGSIZE;
    case WSAEPROTOTYPE: return EPROTOTYPE;
    case WSAENOPROTOOPT: return ENOPROTOOPT;
    case WSAEPROTONOSUPPORT: return EPROTONOSUPPORT;
    case WSAEOPNOTSUPP: return EOPNOTSUPP;
    case WSAEAFNOSUPPORT: return EAFNOSUPPORT;
    case WSAEADDRINUSE: return EADDRINUSE;
    case WSAEADDRNOTAVAIL: return EADDRNOTAVAIL;
    case WSAENETDOWN: return ENETDOWN;
    case WSAENETUNREACH: return ENETUNREACH;
    case WSAENETRESET: return ENETRESET;
    case WSAECONNABORTED: return ECONNABORTED;
    case WSAECONNRESET: return ECONNRESET;
    case WSAENOBUFS: return ENOBUFS;
    case WSAEISCONN: return EISCONN;
    case WSAENOTCONN: return ENOTCONN;
    case WSAESHUTDOWN: return EPIPE;
    case WSAETIMEDOUT: return ETIMEDOUT;
    case WSAECONNREFUSED: return ECONNREFUSED;
    case WSAEHOSTDOWN:
    case WSAEHOSTUNREACH: return EHOSTUNREACH;
    case WSAEINTR: return EINTR;
    case WSAEINVAL: return EINVAL;
    case WSAEBADF: return EBADF;
    case WSAEACCES: return EACCES;
    case WSAEFAULT: return EFAULT;
    case WSAEMFILE: return EMFILE;
    case 0: return 0;
  }
  return EIO;
}

int fail_wsa() { errno = to_errno(WSAGetLastError()); return -1; }
int fail(int e) { errno = e; return -1; }

SOCKET lookup(int fd) {
  if (fd < HTW_FIRST_SOCKET || fd >= HTW_FIRST_SOCKET + HTW_SOCKETS) return INVALID_SOCKET;
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_slots[fd - HTW_FIRST_SOCKET].s;
}

int add(SOCKET s, bool nonblocking) {
  std::lock_guard<std::mutex> lock(g_mutex);
  for (int tried = 0; tried < HTW_SOCKETS; ++tried) {
    const int i = (g_next + tried) % HTW_SOCKETS;
    if (g_slots[i].s != INVALID_SOCKET) continue;
    g_slots[i] = Slot{s, nonblocking};
    g_next = (i + 1) % HTW_SOCKETS;
    return HTW_FIRST_SOCKET + i;
  }
  return -1;
}

int set_mode(int fd, SOCKET s, bool nonblocking) {
  u_long on = nonblocking ? 1 : 0;
  if (ioctlsocket(s, FIONBIO, &on) != 0) return fail_wsa();
  std::lock_guard<std::mutex> lock(g_mutex);
  g_slots[fd - HTW_FIRST_SOCKET].nonblocking = nonblocking;
  return 0;
}

// For MSG_DONTWAIT: is the socket ready now? Then the call does not wait.
bool ready_now(SOCKET s, bool for_writing) {
  fd_set set;
  FD_ZERO(&set);
  FD_SET(s, &set);
  timeval none{0, 0};
  return select(0, for_writing ? nullptr : &set, for_writing ? &set : nullptr, nullptr, &none) > 0;
}

int to_ms_wait(int timeout_ms) { return timeout_ms < 0 ? -1 : timeout_ms; }

}  // namespace

extern "C" {

void htw_startup(void) {
  static std::once_flag once;
  std::call_once(once, [] {
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) fprintf(stderr, "[Windows] Winsock did not start\n");
  });
}

int htw_is_socket(int fd) { return lookup(fd) != INVALID_SOCKET; }

int htw_socket(int domain, int type, int protocol, int nonblocking) {
  htw_startup();
  SOCKET s = WSASocketW(domain, type, protocol, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
  if (s == INVALID_SOCKET) return fail_wsa();
  const int fd = add(s, false);
  if (fd < 0) { closesocket(s); return fail(EMFILE); }
  if (nonblocking && set_mode(fd, s, true) != 0) { htw_close(fd); return -1; }
  return fd;
}

int htw_bind(int fd, const void* addr, int len) {
  const SOCKET s = lookup(fd);
  if (s == INVALID_SOCKET) return fail(EBADF);
  return bind(s, static_cast<const sockaddr*>(addr), len) == 0 ? 0 : fail_wsa();
}

int htw_listen(int fd, int backlog) {
  const SOCKET s = lookup(fd);
  if (s == INVALID_SOCKET) return fail(EBADF);
  return listen(s, backlog) == 0 ? 0 : fail_wsa();
}

int htw_accept(int fd, void* addr, int* len, int nonblocking) {
  const SOCKET s = lookup(fd);
  if (s == INVALID_SOCKET) return fail(EBADF);
  const SOCKET c = accept(s, static_cast<sockaddr*>(addr), len);
  if (c == INVALID_SOCKET) return fail_wsa();
  const int out = add(c, false);
  if (out < 0) { closesocket(c); return fail(EMFILE); }
  // Like Linux: blocking unless asked, whatever the listener is.
  if (set_mode(out, c, nonblocking != 0) != 0) { htw_close(out); return -1; }
  return out;
}

int htw_connect(int fd, const void* addr, int len) {
  const SOCKET s = lookup(fd);
  if (s == INVALID_SOCKET) return fail(EBADF);
  if (connect(s, static_cast<const sockaddr*>(addr), len) == 0) return 0;
  const int wsa = WSAGetLastError();
  // POSIX: a non-blocking connect is under way.
  if (wsa == WSAEWOULDBLOCK) return fail(EINPROGRESS);
  return fail(to_errno(wsa));
}

long long htw_send(int fd, const void* data, size_t len, int flags, int dontwait) {
  const SOCKET s = lookup(fd);
  if (s == INVALID_SOCKET) return fail(EBADF);
  if (dontwait && !ready_now(s, true)) return fail(EAGAIN);
  const int n = send(s, static_cast<const char*>(data), len > 0x7fffffff ? 0x7fffffff : static_cast<int>(len), flags);
  return n == SOCKET_ERROR ? fail_wsa() : n;
}

long long htw_recv(int fd, void* data, size_t len, int flags, int dontwait) {
  const SOCKET s = lookup(fd);
  if (s == INVALID_SOCKET) return fail(EBADF);
  if (dontwait && !ready_now(s, false)) return fail(EAGAIN);
  const int n = recv(s, static_cast<char*>(data), len > 0x7fffffff ? 0x7fffffff : static_cast<int>(len), flags);
  if (n == SOCKET_ERROR) {
    // A datagram larger than the buffer: POSIX hands over the part that fits.
    if (WSAGetLastError() == WSAEMSGSIZE) return static_cast<long long>(len);
    return fail_wsa();
  }
  return n;
}

long long htw_sendto(int fd, const void* data, size_t len, int flags, int dontwait, const void* to, int to_len) {
  const SOCKET s = lookup(fd);
  if (s == INVALID_SOCKET) return fail(EBADF);
  if (dontwait && !ready_now(s, true)) return fail(EAGAIN);
  const int n = sendto(s, static_cast<const char*>(data), static_cast<int>(len), flags, static_cast<const sockaddr*>(to), to_len);
  return n == SOCKET_ERROR ? fail_wsa() : n;
}

long long htw_recvfrom(int fd, void* data, size_t len, int flags, int dontwait, void* from, int* from_len) {
  const SOCKET s = lookup(fd);
  if (s == INVALID_SOCKET) return fail(EBADF);
  if (dontwait && !ready_now(s, false)) return fail(EAGAIN);
  const int n = recvfrom(s, static_cast<char*>(data), static_cast<int>(len), flags, static_cast<sockaddr*>(from), from_len);
  if (n == SOCKET_ERROR) {
    if (WSAGetLastError() == WSAEMSGSIZE) return static_cast<long long>(len);
    return fail_wsa();
  }
  return n;
}

int htw_shutdown(int fd, int how) {
  const SOCKET s = lookup(fd);
  if (s == INVALID_SOCKET) return fail(EBADF);
  return shutdown(s, how) == 0 ? 0 : fail_wsa();
}

int htw_close(int fd) {
  SOCKET s;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (fd < HTW_FIRST_SOCKET || fd >= HTW_FIRST_SOCKET + HTW_SOCKETS) return fail(EBADF);
    Slot& slot = g_slots[fd - HTW_FIRST_SOCKET];
    s = slot.s;
    if (s == INVALID_SOCKET) return fail(EBADF);
    slot = Slot{};
  }
  return closesocket(s) == 0 ? 0 : fail_wsa();
}

int htw_setsockopt(int fd, int level, int name, const void* value, int len) {
  const SOCKET s = lookup(fd);
  if (s == INVALID_SOCKET) return fail(EBADF);
  if (level == SOL_SOCKET) {
    // On Windows a second program could take the port: never.
    if (name == SO_REUSEADDR || name == 0x7f01 /* SO_REUSEPORT */ || name == 0x7f02 /* SO_BINDTODEVICE */) return 0;
    if (name == SO_RCVTIMEO || name == SO_SNDTIMEO) {
      const DWORD ms = static_cast<DWORD>(*static_cast<const int*>(value));
      return setsockopt(s, level, name, reinterpret_cast<const char*>(&ms), sizeof(ms)) == 0 ? 0 : fail_wsa();
    }
    if (name == SO_LINGER) {
      const int* posix = static_cast<const int*>(value);
      const linger w{static_cast<u_short>(posix[0] != 0), static_cast<u_short>(posix[1] < 0 ? 0 : posix[1] > 65535 ? 65535 : posix[1])};
      return setsockopt(s, level, name, reinterpret_cast<const char*>(&w), sizeof(w)) == 0 ? 0 : fail_wsa();
    }
  }
  return setsockopt(s, level, name, static_cast<const char*>(value), len) == 0 ? 0 : fail_wsa();
}

int htw_getsockopt(int fd, int level, int name, void* value, int* len) {
  const SOCKET s = lookup(fd);
  if (s == INVALID_SOCKET) return fail(EBADF);
  if (level == SOL_SOCKET && name == SO_ERROR) {
    int wsa = 0, n = sizeof(wsa);
    if (getsockopt(s, level, name, reinterpret_cast<char*>(&wsa), &n) != 0) return fail_wsa();
    *static_cast<int*>(value) = to_errno(wsa);
    *len = sizeof(int);
    return 0;
  }
  if (level == SOL_SOCKET && (name == SO_RCVTIMEO || name == SO_SNDTIMEO)) {
    DWORD ms = 0;
    int n = sizeof(ms);
    if (getsockopt(s, level, name, reinterpret_cast<char*>(&ms), &n) != 0) return fail_wsa();
    *static_cast<int*>(value) = static_cast<int>(ms);
    return 0;
  }
  if (level == SOL_SOCKET && name == SO_LINGER) {
    linger w{};
    int n = sizeof(w);
    if (getsockopt(s, level, name, reinterpret_cast<char*>(&w), &n) != 0) return fail_wsa();
    int* posix = static_cast<int*>(value);
    posix[0] = w.l_onoff;
    posix[1] = w.l_linger;
    *len = 2 * sizeof(int);
    return 0;
  }
  return getsockopt(s, level, name, static_cast<char*>(value), len) == 0 ? 0 : fail_wsa();
}

int htw_getpeername(int fd, void* addr, int* len) {
  const SOCKET s = lookup(fd);
  if (s == INVALID_SOCKET) return fail(EBADF);
  return getpeername(s, static_cast<sockaddr*>(addr), len) == 0 ? 0 : fail_wsa();
}

int htw_getsockname(int fd, void* addr, int* len) {
  const SOCKET s = lookup(fd);
  if (s == INVALID_SOCKET) return fail(EBADF);
  return getsockname(s, static_cast<sockaddr*>(addr), len) == 0 ? 0 : fail_wsa();
}

int htw_set_nonblocking(int fd, int on) {
  const SOCKET s = lookup(fd);
  if (s == INVALID_SOCKET) return fail(EBADF);
  return set_mode(fd, s, on != 0);
}

int htw_nonblocking(int fd) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (fd < HTW_FIRST_SOCKET || fd >= HTW_FIRST_SOCKET + HTW_SOCKETS) return 0;
  return g_slots[fd - HTW_FIRST_SOCKET].nonblocking;
}

int htw_available(int fd) {
  const SOCKET s = lookup(fd);
  if (s == INVALID_SOCKET) return fail(EBADF);
  u_long n = 0;
  if (ioctlsocket(s, FIONREAD, &n) != 0) return fail_wsa();
  return n > 0x7fffffff ? 0x7fffffff : static_cast<int>(n);
}

int htw_select(int nfds, uint64_t* readable, uint64_t* writable, uint64_t* failed, int timeout_ms) {
  // Winsock's sets hold handles; a POSIX "writable" also means "the connect
  // failed", which Winsock reports in the third set.
  struct Wanted { int fd; SOCKET s; bool r, w, e; };
  std::vector<Wanted> wanted;
  const int limit = nfds < FD_SETSIZE ? nfds : FD_SETSIZE;
  auto bit = [](const uint64_t* set, int fd) { return set && ((set[fd / 64] >> (fd % 64)) & 1); };
  for (int fd = HTW_FIRST_SOCKET; fd < limit; ++fd) {
    const bool r = bit(readable, fd), w = bit(writable, fd), e = bit(failed, fd);
    if (!r && !w && !e) continue;
    const SOCKET s = lookup(fd);
    if (s == INVALID_SOCKET) return fail(EBADF);
    wanted.push_back({fd, s, r, w, e});
  }
  const int words = (limit + 63) / 64;
  for (uint64_t* set : {readable, writable, failed}) if (set) for (int i = 0; i < words; ++i) set[i] = 0;
  if (wanted.empty()) {
    // select() as a pause.
    if (timeout_ms != 0) Sleep(timeout_ms < 0 ? INFINITE : static_cast<DWORD>(timeout_ms));
    return 0;
  }
  fd_set r_set, w_set, e_set;
  FD_ZERO(&r_set);
  FD_ZERO(&w_set);
  FD_ZERO(&e_set);
  for (const Wanted& x : wanted) {
    if (x.r) FD_SET(x.s, &r_set);
    if (x.w) FD_SET(x.s, &w_set);
    if (x.w || x.e) FD_SET(x.s, &e_set);
  }
  timeval tv{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
  const int n = select(0, &r_set, &w_set, &e_set, to_ms_wait(timeout_ms) < 0 ? nullptr : &tv);
  if (n == SOCKET_ERROR) return fail_wsa();
  int count = 0;
  auto mark = [](uint64_t* set, int fd) { set[fd / 64] |= uint64_t{1} << (fd % 64); };
  for (const Wanted& x : wanted) {
    const bool failed_now = FD_ISSET(x.s, &e_set);
    if (x.r && FD_ISSET(x.s, &r_set)) { mark(readable, x.fd); ++count; }
    if (x.w && (FD_ISSET(x.s, &w_set) || failed_now)) { mark(writable, x.fd); ++count; }
    if (x.e && failed_now) { mark(failed, x.fd); ++count; }
  }
  return count;
}

int htw_poll_fds(struct htw_poll* fds, unsigned long n, int timeout_ms) {
  std::vector<WSAPOLLFD> list(n);
  bool any = false;
  for (unsigned long i = 0; i < n; ++i) {
    fds[i].revents = 0;
    list[i].fd = fds[i].fd < 0 ? INVALID_SOCKET : lookup(fds[i].fd);
    list[i].events = 0;
    list[i].revents = 0;
    if (fds[i].fd >= 0 && list[i].fd == INVALID_SOCKET) { fds[i].revents = HTW_POLLNVAL; continue; }
    if (list[i].fd == INVALID_SOCKET) continue;
    any = true;
    if (fds[i].events & HTW_POLLIN) list[i].events |= POLLRDNORM;
    if (fds[i].events & HTW_POLLPRI) list[i].events |= POLLRDBAND;
    if (fds[i].events & HTW_POLLOUT) list[i].events |= POLLWRNORM;
  }
  int ready = 0;
  for (unsigned long i = 0; i < n; ++i) if (fds[i].revents) ++ready;
  if (ready) return ready;
  if (!any) {
    if (timeout_ms != 0) Sleep(timeout_ms < 0 ? INFINITE : static_cast<DWORD>(timeout_ms));
    return 0;
  }
  // WSAPoll takes no closed slots: those with nothing to wait for stay out.
  std::vector<WSAPOLLFD> active;
  std::vector<unsigned long> index;
  for (unsigned long i = 0; i < n; ++i) if (list[i].fd != INVALID_SOCKET) { active.push_back(list[i]); index.push_back(i); }
  const int got = WSAPoll(active.data(), static_cast<ULONG>(active.size()), timeout_ms);
  if (got == SOCKET_ERROR) return fail_wsa();
  for (size_t k = 0; k < active.size(); ++k) {
    const short r = active[k].revents;
    short& out = fds[index[k]].revents;
    if (r & (POLLRDNORM | POLLRDBAND)) out |= HTW_POLLIN;
    if (r & POLLWRNORM) out |= HTW_POLLOUT;
    if (r & POLLERR) out |= HTW_POLLERR;
    if (r & POLLHUP) out |= HTW_POLLHUP;
    if (r & POLLNVAL) out |= HTW_POLLNVAL;
    if (out) ++ready;
  }
  return ready;
}

int htw_getaddrinfo(const char* host, const char* service, int flags, int family, int socktype, int protocol,
                    struct htw_address* out, int max, char* canonical, int canonical_size) {
  htw_startup();
  ADDRINFOA hints{};
  hints.ai_flags = flags;
  hints.ai_family = family;
  hints.ai_socktype = socktype;
  hints.ai_protocol = protocol;
  ADDRINFOA* list = nullptr;
  const int err = getaddrinfo(host, service, &hints, &list);
  if (err != 0) {
    switch (err) {
      case WSATRY_AGAIN: return HTW_EAI_AGAIN;
      case WSAEINVAL: return HTW_EAI_BADFLAGS;
      case WSANO_RECOVERY: return HTW_EAI_FAIL;
      case WSAEAFNOSUPPORT: return HTW_EAI_FAMILY;
      case WSA_NOT_ENOUGH_MEMORY: return HTW_EAI_MEMORY;
      case WSATYPE_NOT_FOUND: return HTW_EAI_SERVICE;
      case WSAESOCKTNOSUPPORT: return HTW_EAI_SOCKTYPE;
      case WSAHOST_NOT_FOUND:
      case WSANO_DATA: return HTW_EAI_NONAME;
    }
    return HTW_EAI_FAIL;
  }
  int n = 0;
  for (ADDRINFOA* a = list; a && n < max; a = a->ai_next) {
    if (!a->ai_addr || a->ai_addrlen > sizeof(out[n].addr)) continue;
    out[n].family = a->ai_family;
    out[n].socktype = a->ai_socktype;
    out[n].protocol = a->ai_protocol;
    out[n].addrlen = static_cast<int>(a->ai_addrlen);
    memcpy(out[n].addr, a->ai_addr, a->ai_addrlen);
    ++n;
  }
  if (canonical && canonical_size > 0) {
    canonical[0] = 0;
    if (list && list->ai_canonname) snprintf(canonical, static_cast<size_t>(canonical_size), "%s", list->ai_canonname);
  }
  freeaddrinfo(list);
  return n;
}

int htw_getnameinfo(const void* addr, int len, char* host, int host_len, char* serv, int serv_len, int flags) {
  htw_startup();
  const int err = getnameinfo(static_cast<const sockaddr*>(addr), len, host, static_cast<DWORD>(host_len), serv,
                              static_cast<DWORD>(serv_len), flags);
  if (err == 0) return 0;
  return err == WSAHOST_NOT_FOUND ? HTW_EAI_NONAME : err == WSATRY_AGAIN ? HTW_EAI_AGAIN : HTW_EAI_FAIL;
}

int htw_gethostname(char* name, int len) {
  htw_startup();
  return gethostname(name, len) == 0 ? 0 : fail_wsa();
}

}  // extern "C"
