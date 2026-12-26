// Small functions the ESP32's C library and its HTTP parser bring along.
#include <dirent.h>
#include <stdlib.h>
#include <string.h>

#include "http_parser.h"

extern "C" {

char* utoa(unsigned value, char* out, int base) {
  char digits[33];
  int n = 0;
  if (base < 2 || base > 36) { out[0] = 0; return out; }
  do { const unsigned d = value % static_cast<unsigned>(base); digits[n++] = static_cast<char>(d < 10 ? '0' + d : 'a' + d - 10); value /= static_cast<unsigned>(base); } while (value);
  char* at = out;
  while (n) *at++ = digits[--n];
  *at = 0;
  return out;
}

char* itoa(int value, char* out, int base) {
  if (base == 10 && value < 0) { out[0] = '-'; utoa(0u - static_cast<unsigned>(value), out + 1, base); return out; }
  return utoa(static_cast<unsigned>(value), out, base);
}

const char* http_method_str(enum http_method m) {
  switch (m) {
#define XX(num, name, string) case HTTP_##name: return #string;
    HTTP_METHOD_MAP(XX)
#undef XX
  }
  return "<unknown>";
}

// LVGL's driver for an SD card through the Arduino library: there is no card.
void lv_fs_arduino_sd_init(void) {}

#if !defined(__EMSCRIPTEN__) && !defined(_WIN32)
// The ESP32's file systems never list "." and "..". HomeTiles walks folders
// expecting that, and went into "." again and again (the Web Admin's picture
// list held every file three times). Linked with --wrap=readdir.
struct dirent* __real_readdir(DIR* dir);
struct dirent* __wrap_readdir(DIR* dir) {
  for (;;) {
    struct dirent* entry = __real_readdir(dir);
    if (!entry || (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0)) return entry;
  }
}
#endif

}  // extern "C"
