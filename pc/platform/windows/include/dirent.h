#pragma once
// Folders on Windows as the ESP32's code reads them: with d_type, without "."
// and "..", names in UTF-8 (platform/windows/dirent_win.cpp). Replaces
// MinGW's dirent.h, which has no d_type.
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DT_UNKNOWN 0
#define DT_DIR 4
#define DT_REG 8

struct dirent {
  unsigned long d_ino;
  unsigned char d_type;
  char d_name[1024];
};
typedef struct ht_dir DIR;

DIR* ht_opendir(const char* path);
struct dirent* ht_readdir(DIR* dir);
int ht_closedir(DIR* dir);
void ht_rewinddir(DIR* dir);
long ht_telldir(DIR* dir);
void ht_seekdir(DIR* dir, long position);

#define opendir ht_opendir
#define readdir ht_readdir
#define closedir ht_closedir
#define rewinddir ht_rewinddir
#define telldir ht_telldir
#define seekdir ht_seekdir

#ifdef __cplusplus
}
#endif
