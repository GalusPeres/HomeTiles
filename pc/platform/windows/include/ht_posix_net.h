#pragma once
// POSIX sockets on Windows for HomeTiles' and the Arduino parts' code: the
// names and structures of a Unix system, with Winsock's numbers wherever a
// value passes through unchanged (options, families, flags). A socket is a
// small file number here, like on Linux and the ESP32; the functions are in
// platform/windows/sockets_posix.cpp. winsock2.h itself never meets this code:
// its socket() returns a SOCKET handle, not such a number.
#include <stddef.h>
#include <stdint.h>
#include <sys/time.h>
#include <sys/types.h>

// Each function has a name of its own for the linker (ht_socket, ...):
// Winsock's import library, which mbedTLS needs, has the plain names too.
#define HT_POSIX(name) __asm__("ht_" #name)

#ifdef __cplusplus
extern "C" {
#endif

typedef int socklen_t;
typedef unsigned short sa_family_t;
typedef uint16_t in_port_t;
typedef uint32_t in_addr_t;

struct sockaddr { sa_family_t sa_family; char sa_data[14]; };
struct sockaddr_storage { sa_family_t ss_family; char ss_pad1_[6]; int64_t ss_align_; char ss_pad2_[112]; };
struct in_addr { in_addr_t s_addr; };
struct sockaddr_in { sa_family_t sin_family; in_port_t sin_port; struct in_addr sin_addr; char sin_zero[8]; };
struct in6_addr { union { uint8_t u6_addr8[16]; uint16_t u6_addr16[8]; uint32_t u6_addr32[4]; } in6_u; };
#define s6_addr in6_u.u6_addr8
#define s6_addr16 in6_u.u6_addr16
#define s6_addr32 in6_u.u6_addr32
struct sockaddr_in6 { sa_family_t sin6_family; in_port_t sin6_port; uint32_t sin6_flowinfo; struct in6_addr sin6_addr; uint32_t sin6_scope_id; };
struct linger { int l_onoff; int l_linger; };
struct ip_mreq { struct in_addr imr_multiaddr; struct in_addr imr_interface; };
extern const struct in6_addr in6addr_any;
extern const struct in6_addr in6addr_loopback;
#define IN6ADDR_ANY_INIT {{{0}}}

#define AF_UNSPEC 0
#define AF_INET 2
#define AF_INET6 23
#define PF_UNSPEC AF_UNSPEC
#define PF_INET AF_INET
#define PF_INET6 AF_INET6
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOCK_RAW 3
// Flags of socket() and accept4(); taken off before Windows sees the type.
#define SOCK_NONBLOCK 0x800
#define SOCK_CLOEXEC 0x80000

#define IPPROTO_IP 0
#define IPPROTO_ICMP 1
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
#define IPPROTO_IPV6 41

#define SOL_SOCKET 0xffff
#define SO_DEBUG 0x0001
#define SO_ACCEPTCONN 0x0002
#define SO_REUSEADDR 0x0004
#define SO_KEEPALIVE 0x0008
#define SO_DONTROUTE 0x0010
#define SO_BROADCAST 0x0020
#define SO_LINGER 0x0080
#define SO_OOBINLINE 0x0100
#define SO_SNDBUF 0x1001
#define SO_RCVBUF 0x1002
#define SO_SNDLOWAT 0x1003
#define SO_RCVLOWAT 0x1004
#define SO_SNDTIMEO 0x1005
#define SO_RCVTIMEO 0x1006
#define SO_ERROR 0x1007
#define SO_TYPE 0x1008
// None on Windows: accepted and ignored.
#define SO_REUSEPORT 0x7f01
#define SO_BINDTODEVICE 0x7f02

#define TCP_NODELAY 0x0001
#define TCP_KEEPIDLE 3
#define TCP_KEEPCNT 16
#define TCP_KEEPINTVL 17

#define IP_TOS 3
#define IP_TTL 4
#define IP_MULTICAST_IF 9
#define IP_MULTICAST_TTL 10
#define IP_MULTICAST_LOOP 11
#define IP_ADD_MEMBERSHIP 12
#define IP_DROP_MEMBERSHIP 13
#define IPV6_V6ONLY 27

#define MSG_OOB 0x1
#define MSG_PEEK 0x2
#define MSG_DONTROUTE 0x4
#define MSG_WAITALL 0x8
// None on Windows: done here (DONTWAIT) or dropped (Windows sends no signals).
#define MSG_DONTWAIT 0x40000000
#define MSG_NOSIGNAL 0x20000000
#define MSG_MORE 0x10000000

#define SHUT_RD 0
#define SHUT_WR 1
#define SHUT_RDWR 2
#define SOMAXCONN 0x7fffffff

#define INADDR_ANY ((in_addr_t)0x00000000)
#define INADDR_LOOPBACK ((in_addr_t)0x7f000001)
#define INADDR_BROADCAST ((in_addr_t)0xffffffff)
// No INADDR_NONE: Arduino's IPAddress.h has an object of that name.
#define INET_ADDRSTRLEN 16
#define INET6_ADDRSTRLEN 46
#define IN_MULTICAST(a) ((((uint32_t)(a)) & 0xf0000000) == 0xe0000000)

static inline uint16_t htons(uint16_t v) { return __builtin_bswap16(v); }
static inline uint16_t ntohs(uint16_t v) { return __builtin_bswap16(v); }
static inline uint32_t htonl(uint32_t v) { return __builtin_bswap32(v); }
static inline uint32_t ntohl(uint32_t v) { return __builtin_bswap32(v); }

int socket(int domain, int type, int protocol) HT_POSIX(socket);
int bind(int fd, const struct sockaddr* addr, socklen_t len) HT_POSIX(bind);
int listen(int fd, int backlog) HT_POSIX(listen);
int accept(int fd, struct sockaddr* addr, socklen_t* len) HT_POSIX(accept);
int accept4(int fd, struct sockaddr* addr, socklen_t* len, int flags) HT_POSIX(accept4);
int connect(int fd, const struct sockaddr* addr, socklen_t len) HT_POSIX(connect);
ssize_t send(int fd, const void* data, size_t len, int flags) HT_POSIX(send);
ssize_t recv(int fd, void* data, size_t len, int flags) HT_POSIX(recv);
ssize_t sendto(int fd, const void* data, size_t len, int flags, const struct sockaddr* to, socklen_t to_len) HT_POSIX(sendto);
ssize_t recvfrom(int fd, void* data, size_t len, int flags, struct sockaddr* from, socklen_t* from_len) HT_POSIX(recvfrom);
int shutdown(int fd, int how) HT_POSIX(shutdown);
int setsockopt(int fd, int level, int name, const void* value, socklen_t len) HT_POSIX(setsockopt);
int getsockopt(int fd, int level, int name, void* value, socklen_t* len) HT_POSIX(getsockopt);
int getpeername(int fd, struct sockaddr* addr, socklen_t* len) HT_POSIX(getpeername);
int getsockname(int fd, struct sockaddr* addr, socklen_t* len) HT_POSIX(getsockname);

int inet_pton(int family, const char* text, void* out) HT_POSIX(inet_pton);
const char* inet_ntop(int family, const void* addr, char* out, socklen_t size) HT_POSIX(inet_ntop);
in_addr_t inet_addr(const char* text) HT_POSIX(inet_addr);
int inet_aton(const char* text, struct in_addr* out) HT_POSIX(inet_aton);
char* inet_ntoa(struct in_addr addr) HT_POSIX(inet_ntoa);

// select(): file numbers below FD_SETSIZE, as bits (not Winsock's list).
#define FD_SETSIZE 2048
typedef struct { uint64_t bits[FD_SETSIZE / 64]; } fd_set;
#define FD_ZERO(set) do { for (int ht_i_ = 0; ht_i_ < FD_SETSIZE / 64; ++ht_i_) (set)->bits[ht_i_] = 0; } while (0)
#define FD_SET(fd, set) ((set)->bits[(unsigned)(fd) / 64] |= (uint64_t)1 << ((unsigned)(fd) % 64))
#define FD_CLR(fd, set) ((set)->bits[(unsigned)(fd) / 64] &= ~((uint64_t)1 << ((unsigned)(fd) % 64)))
#define FD_ISSET(fd, set) (((set)->bits[(unsigned)(fd) / 64] >> ((unsigned)(fd) % 64)) & 1)
int select(int nfds, fd_set* readable, fd_set* writable, fd_set* failed, struct timeval* timeout) HT_POSIX(select);

#define POLLIN 0x001
#define POLLPRI 0x002
#define POLLOUT 0x004
#define POLLERR 0x008
#define POLLHUP 0x010
#define POLLNVAL 0x020
#define POLLRDNORM 0x040
#define POLLWRNORM POLLOUT
struct pollfd { int fd; short events; short revents; };
typedef unsigned long nfds_t;
int poll(struct pollfd* fds, nfds_t n, int timeout_ms) HT_POSIX(poll);

#define FIONREAD 0x4004667f
#define FIONBIO 0x8004667e
int ioctl(int fd, unsigned long request, ...) HT_POSIX(ioctl);

// netdb.h
struct addrinfo {
  int ai_flags;
  int ai_family;
  int ai_socktype;
  int ai_protocol;
  socklen_t ai_addrlen;
  struct sockaddr* ai_addr;
  char* ai_canonname;
  struct addrinfo* ai_next;
};
struct hostent {
  char* h_name;
  char** h_aliases;
  int h_addrtype;
  int h_length;
  char** h_addr_list;
};
#define h_addr h_addr_list[0]
#define AI_PASSIVE 0x01
#define AI_CANONNAME 0x02
#define AI_NUMERICHOST 0x04
#define AI_NUMERICSERV 0x08
#define AI_V4MAPPED 0x0800
#define AI_ADDRCONFIG 0x0400
#define AI_ALL 0x0100
#define NI_NUMERICHOST 0x02
#define NI_NUMERICSERV 0x08
#define NI_MAXHOST 1025
#define NI_MAXSERV 32
#define EAI_BADFLAGS -1
#define EAI_NONAME -2
#define EAI_AGAIN -3
#define EAI_FAIL -4
#define EAI_FAMILY -6
#define EAI_SOCKTYPE -7
#define EAI_SERVICE -8
#define EAI_MEMORY -10
#define EAI_SYSTEM -11
int getaddrinfo(const char* host, const char* service, const struct addrinfo* hints, struct addrinfo** out) HT_POSIX(getaddrinfo);
void freeaddrinfo(struct addrinfo* list) HT_POSIX(freeaddrinfo);
const char* gai_strerror(int code) HT_POSIX(gai_strerror);
int getnameinfo(const struct sockaddr* addr, socklen_t len, char* host, socklen_t host_len, char* serv, socklen_t serv_len, int flags) HT_POSIX(getnameinfo);
struct hostent* gethostbyname(const char* name) HT_POSIX(gethostbyname);
int gethostname(char* name, size_t len) HT_POSIX(gethostname);
extern int h_errno;

// net/if.h
#define IFNAMSIZ 16
#define IF_NAMESIZE IFNAMSIZ
unsigned int if_nametoindex(const char* name) HT_POSIX(if_nametoindex);

#ifdef __cplusplus
}  // extern "C"
#endif
