// The panel's network in a web page. A browser gives a page no TCP sockets, so
// every socket of HomeTiles ends at the page instead: the page's script is the
// other end of each connection (web/net.js). It answers the panel's outgoing
// connections (the MQTT broker of the demo home) and opens connections to the
// panel's own ports (the Web Admin on port 80).
//
// The linker sends the C library's socket calls here (--wrap in
// CMakeLists.txt); a descriptor that is not one of these sockets goes on to
// the C library unchanged. Descriptors stay below FD_SETSIZE so select() keeps
// working.
#include <arpa/inet.h>
#include <emscripten.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdarg.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <vector>

extern "C" {
int __real_close(int);
ssize_t __real_read(int, void*, size_t);
ssize_t __real_write(int, const void*, size_t);
int __real_fcntl(int, int, ...);
int __real_ioctl(int, int, ...);
int __real_select(int, fd_set*, fd_set*, fd_set*, struct timeval*);
int __real_poll(struct pollfd*, nfds_t, int);
}

namespace {

constexpr int kBase = 512, kCount = 256;
// The panel's own address, as platform/src/network.cpp reports it, and the
// address every connection from the page seems to come from.
constexpr const char* kPanelAddress = "192.168.1.50";
constexpr const char* kPageAddress = "192.168.1.2";

// Closing: the panel closed a connection whose last bytes the page has not
// taken yet; they stay until it does, like the data before a TCP FIN.
enum class Kind : uint8_t { Free, Fresh, Listening, Connecting, Connected, Refused, Datagram, Closing };

struct Sock {
  Kind kind = Kind::Free;
  uint16_t generation = 0;
  bool nonblocking = false;
  bool peer_closed = false;   // the page closed its end
  bool closed_told = false;   // the page knows the panel closed its end
  bool out_told = false;      // the page knows there are bytes to take
  int receive_timeout_ms = 0;
  uint32_t peer_ip = 0;
  uint16_t peer_port = 0, local_port = 0;
  std::vector<uint8_t> in;    // page -> panel, read from in_at
  size_t in_at = 0;
  std::vector<uint8_t> out;   // panel -> page
  std::deque<int> waiting;    // listening: connections nobody accepted yet
};

struct Event { int kind, id, a, b; };  // 1 connects to a:b, 2 has bytes, 3 closed

std::mutex g_mutex;
std::condition_variable g_changed;
Sock g_socks[kCount];
std::deque<Event> g_events;
std::atomic<bool> g_page_told{false};

bool mine(int fd) { return fd >= kBase && fd < kBase + kCount; }
Sock& at(int fd) { return g_socks[fd - kBase]; }
int id_of(int fd) { return (at(fd).generation << 10) | fd; }
Sock* by_id(int id) {
  const int fd = id & 1023;
  if (!mine(fd)) return nullptr;
  Sock& s = at(fd);
  return s.kind != Kind::Free && s.generation == (id >> 10) ? &s : nullptr;
}
size_t unread(const Sock& s) { return s.in.size() - s.in_at; }

// One call to the page however many events wait; it takes them all.
void tell_page() {
  if (g_page_told.exchange(true)) return;
  MAIN_THREAD_ASYNC_EM_ASM({ if (Module.htNet) Module.htNet(); });
}
void add_event(int kind, int fd, int a = 0, int b = 0) {
  g_events.push_back(Event{kind, id_of(fd), a, b});
  tell_page();
}

int fail(int error) { errno = error; return -1; }

int open_socket(Kind kind) {
  for (int i = 0; i < kCount; ++i) {
    Sock& s = g_socks[i];
    if (s.kind != Kind::Free) continue;
    const uint16_t generation = static_cast<uint16_t>(s.generation + 1);
    s = Sock{};
    s.generation = generation;
    s.kind = kind;
    return kBase + i;
  }
  return fail(EMFILE);
}

void fill(struct sockaddr* out, socklen_t* length, uint32_t ip, uint16_t port) {
  if (!out || !length) return;
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = ip;
  a.sin_port = htons(port);
  const socklen_t n = *length < sizeof(a) ? *length : static_cast<socklen_t>(sizeof(a));
  memcpy(out, &a, n);
  *length = sizeof(a);
}

bool readable(const Sock& s) {
  if (s.kind == Kind::Listening) return !s.waiting.empty();
  return unread(s) > 0 || s.peer_closed || s.kind == Kind::Refused;
}
bool writable(const Sock& s) { return s.kind == Kind::Connected || s.kind == Kind::Refused || s.kind == Kind::Datagram; }

template <class Ready>
bool wait_for(std::unique_lock<std::mutex>& lock, int timeout_ms, Ready ready) {
  if (timeout_ms < 0) { g_changed.wait(lock, ready); return true; }
  return g_changed.wait_for(lock, std::chrono::milliseconds(timeout_ms), ready);
}

ssize_t receive(int fd, void* to, size_t length, int flags) {
  std::unique_lock<std::mutex> lock(g_mutex);
  Sock& s = at(fd);
  if (s.kind == Kind::Datagram) return fail(EAGAIN);
  if (s.kind != Kind::Connected) return fail(ENOTCONN);
  if (unread(s) == 0 && !s.peer_closed) {
    if (s.nonblocking || (flags & MSG_DONTWAIT)) return fail(EAGAIN);
    const uint16_t generation = s.generation;
    const bool arrived = wait_for(lock, s.receive_timeout_ms > 0 ? s.receive_timeout_ms : -1, [&] {
      return s.generation != generation || s.kind != Kind::Connected || unread(s) > 0 || s.peer_closed;
    });
    if (s.generation != generation || s.kind != Kind::Connected) return fail(EBADF);
    if (!arrived) return fail(EAGAIN);
  }
  const size_t n = unread(s) < length ? unread(s) : length;
  if (n == 0) return 0;  // the page closed its end
  memcpy(to, s.in.data() + s.in_at, n);
  if (!(flags & MSG_PEEK)) {
    s.in_at += n;
    if (s.in_at == s.in.size()) { s.in.clear(); s.in_at = 0; }
  }
  return static_cast<ssize_t>(n);
}

ssize_t transmit(int fd, const void* from, size_t length) {
  std::lock_guard<std::mutex> lock(g_mutex);
  Sock& s = at(fd);
  if (s.kind == Kind::Datagram) return static_cast<ssize_t>(length);  // nobody listens
  if (s.kind != Kind::Connected) return fail(ENOTCONN);
  if (s.peer_closed) return fail(EPIPE);
  const uint8_t* bytes = static_cast<const uint8_t*>(from);
  s.out.insert(s.out.end(), bytes, bytes + length);
  if (!s.out_told) { s.out_told = true; add_event(2, fd); }
  return static_cast<ssize_t>(length);
}

}  // namespace

extern "C" {

int __wrap_socket(int, int type, int) {
  std::lock_guard<std::mutex> lock(g_mutex);
  const int fd = open_socket((type & 0xf) == SOCK_DGRAM ? Kind::Datagram : Kind::Fresh);
  if (fd >= 0 && (type & SOCK_NONBLOCK)) at(fd).nonblocking = true;
  return fd;
}

int __wrap_connect(int fd, const struct sockaddr* address, socklen_t length) {
  if (!mine(fd)) return fail(EBADF);
  std::unique_lock<std::mutex> lock(g_mutex);
  Sock& s = at(fd);
  if (s.kind == Kind::Datagram) return 0;
  if (s.kind != Kind::Fresh) return fail(s.kind == Kind::Connected ? EISCONN : EALREADY);
  if (!address || address->sa_family != AF_INET || length < sizeof(sockaddr_in)) return fail(EAFNOSUPPORT);
  const sockaddr_in* in = reinterpret_cast<const sockaddr_in*>(address);
  s.peer_ip = in->sin_addr.s_addr;
  s.peer_port = ntohs(in->sin_port);
  s.kind = Kind::Connecting;
  add_event(1, fd, static_cast<int>(s.peer_ip), s.peer_port);
  if (s.nonblocking) return fail(EINPROGRESS);
  const uint16_t generation = s.generation;
  wait_for(lock, 10000, [&] { return s.generation != generation || s.kind != Kind::Connecting; });
  if (s.generation != generation) return fail(EBADF);
  if (s.kind == Kind::Connected) return 0;
  if (s.kind == Kind::Connecting) s.kind = Kind::Refused;
  return fail(ECONNREFUSED);
}

int __wrap_bind(int fd, const struct sockaddr* address, socklen_t length) {
  if (!mine(fd)) return fail(EBADF);
  std::lock_guard<std::mutex> lock(g_mutex);
  if (address && length >= sizeof(sockaddr_in)) {
    // sockaddr_in and sockaddr_in6 keep the port in the same place.
    at(fd).local_port = ntohs(reinterpret_cast<const sockaddr_in*>(address)->sin_port);
  }
  return 0;
}

int __wrap_listen(int fd, int) {
  if (!mine(fd)) return fail(EBADF);
  std::lock_guard<std::mutex> lock(g_mutex);
  if (at(fd).kind != Kind::Fresh) return fail(EINVAL);
  at(fd).kind = Kind::Listening;
  return 0;
}

int __wrap_accept4(int fd, struct sockaddr* address, socklen_t* length, int) {
  if (!mine(fd)) return fail(EBADF);
  std::unique_lock<std::mutex> lock(g_mutex);
  Sock& s = at(fd);
  if (s.kind != Kind::Listening) return fail(EINVAL);
  if (s.waiting.empty()) {
    if (s.nonblocking) return fail(EWOULDBLOCK);
    const uint16_t generation = s.generation;
    g_changed.wait(lock, [&] { return s.generation != generation || s.kind != Kind::Listening || !s.waiting.empty(); });
    if (s.generation != generation || s.kind != Kind::Listening) return fail(EBADF);
  }
  const int taken = s.waiting.front();
  s.waiting.pop_front();
  fill(address, length, at(taken).peer_ip, at(taken).peer_port);
  return taken;
}
int __wrap_accept(int fd, struct sockaddr* address, socklen_t* length) { return __wrap_accept4(fd, address, length, 0); }

ssize_t __wrap_recv(int fd, void* to, size_t length, int flags) {
  return mine(fd) ? receive(fd, to, length, flags) : fail(ENOTSOCK);
}
ssize_t __wrap_recvfrom(int fd, void* to, size_t length, int flags, struct sockaddr*, socklen_t*) {
  return mine(fd) ? receive(fd, to, length, flags) : fail(ENOTSOCK);
}
ssize_t __wrap_send(int fd, const void* from, size_t length, int) {
  return mine(fd) ? transmit(fd, from, length) : fail(ENOTSOCK);
}
ssize_t __wrap_sendto(int fd, const void* from, size_t length, int, const struct sockaddr*, socklen_t) {
  return mine(fd) ? transmit(fd, from, length) : fail(ENOTSOCK);
}
ssize_t __wrap_read(int fd, void* to, size_t length) {
  return mine(fd) ? receive(fd, to, length, 0) : __real_read(fd, to, length);
}
ssize_t __wrap_write(int fd, const void* from, size_t length) {
  return mine(fd) ? transmit(fd, from, length) : __real_write(fd, from, length);
}

int __wrap_shutdown(int fd, int) {
  if (!mine(fd)) return fail(EBADF);
  std::lock_guard<std::mutex> lock(g_mutex);
  Sock& s = at(fd);
  if (s.kind == Kind::Connected && !s.closed_told) { s.closed_told = true; add_event(3, fd); }
  return 0;
}

int __wrap_close(int fd) {
  if (!mine(fd)) return __real_close(fd);
  std::lock_guard<std::mutex> lock(g_mutex);
  Sock& s = at(fd);
  if (s.kind == Kind::Free) return fail(EBADF);
  if ((s.kind == Kind::Connected || s.kind == Kind::Connecting) && !s.closed_told) add_event(3, fd);
  if (s.kind == Kind::Connected && !s.out.empty() && !s.peer_closed) {
    s.kind = Kind::Closing;
    s.closed_told = true;
    s.in.clear();
    s.in_at = 0;
    g_changed.notify_all();
    return 0;
  }
  for (const int waiting : s.waiting) {
    add_event(3, waiting);
    at(waiting).kind = Kind::Free;
  }
  const uint16_t generation = s.generation;
  s = Sock{};
  s.generation = generation;
  g_changed.notify_all();
  return 0;
}

int __wrap_setsockopt(int fd, int level, int option, const void* value, socklen_t length) {
  if (!mine(fd)) return fail(ENOTSOCK);
  std::lock_guard<std::mutex> lock(g_mutex);
  if (level == SOL_SOCKET && option == SO_RCVTIMEO && value && length >= sizeof(timeval)) {
    const timeval* tv = static_cast<const timeval*>(value);
    at(fd).receive_timeout_ms = static_cast<int>(tv->tv_sec * 1000 + tv->tv_usec / 1000);
  }
  return 0;
}

int __wrap_getsockopt(int fd, int level, int option, void* value, socklen_t* length) {
  if (!mine(fd)) return fail(ENOTSOCK);
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!value || !length) return fail(EINVAL);
  int answer = 0;
  if (level == SOL_SOCKET && option == SO_ERROR) answer = at(fd).kind == Kind::Refused ? ECONNREFUSED : 0;
  memset(value, 0, *length);
  memcpy(value, &answer, *length < sizeof(answer) ? *length : sizeof(answer));
  return 0;
}

int __wrap_getpeername(int fd, struct sockaddr* address, socklen_t* length) {
  if (!mine(fd)) return fail(ENOTSOCK);
  std::lock_guard<std::mutex> lock(g_mutex);
  if (at(fd).kind != Kind::Connected) return fail(ENOTCONN);
  fill(address, length, at(fd).peer_ip, at(fd).peer_port);
  return 0;
}

int __wrap_getsockname(int fd, struct sockaddr* address, socklen_t* length) {
  if (!mine(fd)) return fail(ENOTSOCK);
  std::lock_guard<std::mutex> lock(g_mutex);
  in_addr panel{};
  inet_pton(AF_INET, kPanelAddress, &panel);
  fill(address, length, panel.s_addr, at(fd).local_port ? at(fd).local_port : static_cast<uint16_t>(40000 + fd));
  return 0;
}

int __wrap_fcntl(int fd, int command, ...) {
  long argument = 0;
  if (command != F_GETFL && command != F_GETFD) {
    va_list list;
    va_start(list, command);
    argument = va_arg(list, long);
    va_end(list);
  }
  if (!mine(fd)) return __real_fcntl(fd, command, argument);
  std::lock_guard<std::mutex> lock(g_mutex);
  if (command == F_GETFL) return O_RDWR | (at(fd).nonblocking ? O_NONBLOCK : 0);
  if (command == F_SETFL) at(fd).nonblocking = (argument & O_NONBLOCK) != 0;
  return 0;
}

int __wrap_ioctl(int fd, int request, ...) {
  va_list list;
  va_start(list, request);
  void* argument = va_arg(list, void*);
  va_end(list);
  if (!mine(fd)) return __real_ioctl(fd, request, argument);
  std::lock_guard<std::mutex> lock(g_mutex);
  if (request == FIONREAD && argument) { *static_cast<int*>(argument) = static_cast<int>(unread(at(fd))); return 0; }
  if (request == FIONBIO && argument) { at(fd).nonblocking = *static_cast<int*>(argument) != 0; return 0; }
  return fail(EINVAL);
}

// Sets with only these sockets wait here; any other set is the C library's.
int __wrap_select(int count, fd_set* reads, fd_set* writes, fd_set* errors, struct timeval* timeout) {
  bool any = false;
  for (int fd = kBase; fd < count && fd < kBase + kCount && !any; ++fd) {
    any = (reads && FD_ISSET(fd, reads)) || (writes && FD_ISSET(fd, writes)) || (errors && FD_ISSET(fd, errors));
  }
  if (!any) return __real_select(count, reads, writes, errors, timeout);
  fd_set wanted_reads, wanted_writes;
  FD_ZERO(&wanted_reads);
  FD_ZERO(&wanted_writes);
  if (reads) wanted_reads = *reads;
  if (writes) wanted_writes = *writes;
  int ready = 0;
  const auto look = [&] {
    ready = 0;
    if (reads) FD_ZERO(reads);
    if (writes) FD_ZERO(writes);
    for (int fd = kBase; fd < count && fd < kBase + kCount; ++fd) {
      const Sock& s = at(fd);
      if (FD_ISSET(fd, &wanted_reads) && (s.kind == Kind::Free || readable(s))) { FD_SET(fd, reads); ++ready; }
      if (FD_ISSET(fd, &wanted_writes) && (s.kind == Kind::Free || writable(s))) { FD_SET(fd, writes); ++ready; }
    }
    return ready > 0;
  };
  if (errors) FD_ZERO(errors);
  std::unique_lock<std::mutex> lock(g_mutex);
  wait_for(lock, timeout ? static_cast<int>(timeout->tv_sec * 1000 + timeout->tv_usec / 1000) : -1, look);
  return ready;
}

int __wrap_poll(struct pollfd* list, nfds_t count, int timeout_ms) {
  bool any = false;
  for (nfds_t i = 0; i < count && !any; ++i) any = mine(list[i].fd);
  if (!any) return __real_poll(list, count, timeout_ms);
  int ready = 0;
  const auto look = [&] {
    ready = 0;
    for (nfds_t i = 0; i < count; ++i) {
      list[i].revents = 0;
      if (!mine(list[i].fd)) continue;
      const Sock& s = at(list[i].fd);
      if (s.kind == Kind::Free) list[i].revents = POLLNVAL;
      else {
        if ((list[i].events & POLLIN) && readable(s)) list[i].revents |= POLLIN;
        if ((list[i].events & POLLOUT) && writable(s)) list[i].revents |= POLLOUT;
        if (s.peer_closed) list[i].revents |= POLLHUP;
      }
      if (list[i].revents) ++ready;
    }
    return ready > 0;
  };
  std::unique_lock<std::mutex> lock(g_mutex);
  wait_for(lock, timeout_ms, look);
  return ready;
}

// ---- The page's side (web/net.js), called on the browser's main thread ----

// The next event: kind, id and two numbers; 0 when there is none.
EMSCRIPTEN_KEEPALIVE int ht_web_net_event(int* out) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_events.empty()) { g_page_told = false; return 0; }
  const Event e = g_events.front();
  g_events.pop_front();
  out[0] = e.kind;
  out[1] = e.id;
  out[2] = e.a;
  out[3] = e.b;
  return 1;
}

// The page takes or refuses a connection the panel opens.
EMSCRIPTEN_KEEPALIVE void ht_web_net_answer(int id, int accepted) {
  std::lock_guard<std::mutex> lock(g_mutex);
  Sock* s = by_id(id);
  if (!s || s->kind != Kind::Connecting) return;
  s->kind = accepted ? Kind::Connected : Kind::Refused;
  g_changed.notify_all();
}

// Bytes the panel sent, at most `room`; how many came.
EMSCRIPTEN_KEEPALIVE int ht_web_net_take(int id, uint8_t* to, int room) {
  std::lock_guard<std::mutex> lock(g_mutex);
  Sock* s = by_id(id);
  if (!s || room <= 0) return 0;
  const size_t n = s->out.size() < static_cast<size_t>(room) ? s->out.size() : static_cast<size_t>(room);
  memcpy(to, s->out.data(), n);
  s->out.erase(s->out.begin(), s->out.begin() + static_cast<ptrdiff_t>(n));
  if (s->out.empty()) s->out_told = false;
  if (s->out.empty() && s->kind == Kind::Closing) {
    const uint16_t generation = s->generation;
    *s = Sock{};
    s->generation = generation;
  }
  return static_cast<int>(n);
}

// Bytes for the panel.
EMSCRIPTEN_KEEPALIVE int ht_web_net_give(int id, const uint8_t* from, int length) {
  std::lock_guard<std::mutex> lock(g_mutex);
  Sock* s = by_id(id);
  if (!s || s->kind != Kind::Connected || length <= 0) return 0;
  s->in.insert(s->in.end(), from, from + length);
  g_changed.notify_all();
  return length;
}

// The page closes its end.
EMSCRIPTEN_KEEPALIVE void ht_web_net_close(int id) {
  std::lock_guard<std::mutex> lock(g_mutex);
  Sock* s = by_id(id);
  if (!s) return;
  if (s->kind == Kind::Closing) {
    const uint16_t generation = s->generation;
    *s = Sock{};
    s->generation = generation;
    return;
  }
  if (s->kind == Kind::Connecting) s->kind = Kind::Refused;
  s->peer_closed = true;
  g_changed.notify_all();
}

// The page connects to one of the panel's ports; 0 when nothing listens there.
EMSCRIPTEN_KEEPALIVE int ht_web_net_open(int port) {
  std::lock_guard<std::mutex> lock(g_mutex);
  for (int fd = kBase; fd < kBase + kCount; ++fd) {
    Sock& listener = at(fd);
    if (listener.kind != Kind::Listening || listener.local_port != port) continue;
    const int opened = open_socket(Kind::Connected);
    if (opened < 0) return 0;
    in_addr page{};
    inet_pton(AF_INET, kPageAddress, &page);
    at(opened).peer_ip = page.s_addr;
    at(opened).peer_port = static_cast<uint16_t>(50000 + (opened - kBase));
    at(opened).local_port = static_cast<uint16_t>(port);
    listener.waiting.push_back(opened);
    g_changed.notify_all();
    return id_of(opened);
  }
  return 0;
}

}  // extern "C"
