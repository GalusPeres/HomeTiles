#pragma once
// Free room of a disk on Windows (platform/windows/os_win.cpp).
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
struct statvfs {
  unsigned long f_bsize, f_frsize;
  uint64_t f_blocks, f_bfree, f_bavail, f_files, f_ffree, f_favail;
  unsigned long f_fsid, f_flag, f_namemax;
};
int statvfs(const char* path, struct statvfs* out);
#ifdef __cplusplus
}
#endif
