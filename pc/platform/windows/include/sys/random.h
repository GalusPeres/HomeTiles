#pragma once
// Random bytes from Windows' system generator (platform/windows/os_win.cpp).
#include <stddef.h>
#include <sys/types.h>

#define GRND_NONBLOCK 1
#define GRND_RANDOM 2
#ifdef __cplusplus
extern "C" {
#endif
ssize_t getrandom(void* out, size_t length, unsigned int flags);
#ifdef __cplusplus
}
#endif
