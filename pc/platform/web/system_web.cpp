// Two Linux calls the browser's C library declares and does not have.
#include <emscripten/threading.h>
#include <pthread.h>
#include <sys/random.h>
#include <unistd.h>

#include <stddef.h>
#include <stdint.h>

extern "C" {

// The browser's random source, 256 bytes a call.
ssize_t getrandom(void* out, size_t length, unsigned) {
  uint8_t* at = static_cast<uint8_t*>(out);
  for (size_t left = length; left;) {
    const size_t n = left < 256 ? left : 256;
    if (getentropy(at, n) != 0) return -1;
    at += n;
    left -= n;
  }
  return static_cast<ssize_t>(length);
}

// Shown in the browser's developer tools.
int pthread_setname_np(pthread_t thread, const char* name) {
  emscripten_set_thread_name(thread, name);
  return 0;
}

}  // extern "C"
