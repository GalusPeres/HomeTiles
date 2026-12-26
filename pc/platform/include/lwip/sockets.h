#pragma once
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
// Arduino has an object of this name.
#undef INADDR_NONE
// Functions, not macros: some Arduino classes have members called close().
static inline int lwip_socket(int d, int t, int p) { return socket(d, t | SOCK_CLOEXEC, p); }
static inline int lwip_connect(int s, const struct sockaddr* a, socklen_t n) { return connect(s, a, n); }
static inline int lwip_accept(int s, struct sockaddr* a, socklen_t* n) { return accept4(s, a, n, SOCK_CLOEXEC); }
static inline int lwip_close(int s) { return close(s); }
static inline int lwip_setsockopt(int s, int l, int o, const void* v, socklen_t n) { return setsockopt(s, l, o, v, n); }
static inline int lwip_getsockopt(int s, int l, int o, void* v, socklen_t* n) { return getsockopt(s, l, o, v, n); }
#define lwip_ioctl ioctl
#define closesocket lwip_close
