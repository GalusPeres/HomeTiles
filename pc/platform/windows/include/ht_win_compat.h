#pragma once
// Goes into every file of the Windows build (CMakeLists.txt): what HomeTiles,
// the Arduino parts and this port expect from a POSIX system and Windows'
// own C library (UCRT, through MinGW-w64) lacks or does differently. No
// windows.h here: its macros (min, max, ERROR, ...) stay in platform/windows.
// localtime_r() and gmtime_r() (time.h has them only with this).
#ifndef _POSIX_THREAD_SAFE_FUNCTIONS
#define _POSIX_THREAD_SAFE_FUNCTIONS 200112L
#endif
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>

typedef long suseconds_t;

// One "try again" code, like on Linux and the ESP32: code that checks only one
// of the two must see the sockets' answer (platform/windows/sockets_win.cpp).
#undef EWOULDBLOCK
#define EWOULDBLOCK EAGAIN

#ifndef CLOCK_BOOTTIME
#define CLOCK_BOOTTIME CLOCK_MONOTONIC
#endif

#ifdef __cplusplus
extern "C" {
#endif

// platform/windows/os_win.cpp. setenv("TZ") also reaches the time zone rules
// of platform/windows/tz_win.cpp, which localtime() and mktime() use.
int setenv(const char* name, const char* value, int overwrite);
int unsetenv(const char* name);
time_t timegm(struct tm* tm);
int settimeofday(const void* tv, const void* tz);
int fsync(int fd);
size_t strlcpy(char* to, const char* from, size_t size);
size_t strlcat(char* to, const char* from, size_t size);
char* strptime(const char* text, const char* format, struct tm* out);

#ifdef __cplusplus
}  // extern "C"

// Windows' mkdir takes no permissions; the ESP32's code passes them.
#include <io.h>
inline int mkdir(const char* path, int) { return mkdir(path); }
// BSD's name for strchr(), which Linux's C library also has.
inline char* index(const char* s, int c) { return const_cast<char*>(strchr(s, c)); }
#endif

#define lstat stat
