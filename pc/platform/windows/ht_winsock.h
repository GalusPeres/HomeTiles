#pragma once
// Between the POSIX socket functions (sockets_posix.cpp, which must not see
// winsock2.h) and Winsock (sockets_win.cpp, which must not see the POSIX
// headers). Only plain types cross: socket addresses have the same bytes on
// both sides, address lists and polls are passed as simple records.
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Socket file numbers: never those of Windows' C library, which start at 0.
enum { HTW_FIRST_SOCKET = 1000, HTW_SOCKETS = 1000 };

void htw_startup(void);
int htw_is_socket(int fd);
// Flags of POSIX socket(): nonblocking; the close-on-exec flag is dropped.
int htw_socket(int domain, int type, int protocol, int nonblocking);
int htw_bind(int fd, const void* addr, int len);
int htw_listen(int fd, int backlog);
int htw_accept(int fd, void* addr, int* len, int nonblocking);
int htw_connect(int fd, const void* addr, int len);
// flags: MSG_PEEK, MSG_WAITALL, MSG_OOB as Winsock has them; dontwait apart.
long long htw_send(int fd, const void* data, size_t len, int flags, int dontwait);
long long htw_recv(int fd, void* data, size_t len, int flags, int dontwait);
long long htw_sendto(int fd, const void* data, size_t len, int flags, int dontwait, const void* to, int to_len);
long long htw_recvfrom(int fd, void* data, size_t len, int flags, int dontwait, void* from, int* from_len);
int htw_shutdown(int fd, int how);
int htw_close(int fd);
// SO_RCVTIMEO and SO_SNDTIMEO in milliseconds here; linger as two ints.
int htw_setsockopt(int fd, int level, int name, const void* value, int len);
int htw_getsockopt(int fd, int level, int name, void* value, int* len);
int htw_getpeername(int fd, void* addr, int* len);
int htw_getsockname(int fd, void* addr, int* len);
int htw_set_nonblocking(int fd, int on);
int htw_nonblocking(int fd);
// FIONREAD: the bytes waiting.
int htw_available(int fd);
// Bit sets of file numbers (bits[fd / 64]); timeout_ms < 0 waits for ever.
int htw_select(int nfds, uint64_t* readable, uint64_t* writable, uint64_t* failed, int timeout_ms);
// events and revents as POSIX's POLLIN, POLLOUT, POLLERR, POLLHUP, POLLNVAL.
struct htw_poll { int fd; short events; short revents; };
int htw_poll_fds(struct htw_poll* fds, unsigned long n, int timeout_ms);

struct htw_address { int family, socktype, protocol, addrlen; unsigned char addr[28]; };
// Returns the number of addresses, or a negative EAI_ code of ht_posix_net.h.
int htw_getaddrinfo(const char* host, const char* service, int flags, int family, int socktype, int protocol,
                    struct htw_address* out, int max, char* canonical, int canonical_size);
int htw_getnameinfo(const void* addr, int len, char* host, int host_len, char* serv, int serv_len, int flags);
int htw_gethostname(char* name, int len);

// POSIX poll() bits, shared with ht_posix_net.h.
enum { HTW_POLLIN = 0x001, HTW_POLLPRI = 0x002, HTW_POLLOUT = 0x004, HTW_POLLERR = 0x008, HTW_POLLHUP = 0x010, HTW_POLLNVAL = 0x020 };
// ht_posix_net.h's EAI_ codes.
enum { HTW_EAI_BADFLAGS = -1, HTW_EAI_NONAME = -2, HTW_EAI_AGAIN = -3, HTW_EAI_FAIL = -4, HTW_EAI_FAMILY = -6,
       HTW_EAI_SOCKTYPE = -7, HTW_EAI_SERVICE = -8, HTW_EAI_MEMORY = -10, HTW_EAI_SYSTEM = -11 };

#ifdef __cplusplus
}
#endif
