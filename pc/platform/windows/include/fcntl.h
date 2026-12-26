#pragma once
// Windows' fcntl.h plus fcntl() for sockets and files
// (platform/windows/sockets_posix.cpp).
#include_next <fcntl.h>

#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define FD_CLOEXEC 1
// Above every _O_ flag of Windows' C library.
#ifndef O_NONBLOCK
#define O_NONBLOCK 0x200000
#endif
#ifndef O_CLOEXEC
#define O_CLOEXEC _O_NOINHERIT
#endif
// Windows opens no folder as a file: such an open() fails, as it may.
#ifndef O_DIRECTORY
#define O_DIRECTORY 0x400000
#endif

#ifdef __cplusplus
extern "C" {
#endif
int fcntl(int fd, int cmd, ...);
#ifdef __cplusplus
}
#endif
