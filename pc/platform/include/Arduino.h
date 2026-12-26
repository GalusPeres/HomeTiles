#pragma once
// The Arduino names the HomeTiles code uses, on Linux. The classes below come
// unchanged from arduino-esp32 4.0.0 (third_party/arduino-esp32).
#include <ctype.h>
#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "sdkconfig.h"
#include "esp32-hal.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "stdlib_noniso.h"

#define PI 3.1415926535897932384626433832795
#define HALF_PI 1.5707963267948966192313216916398
#define TWO_PI 6.283185307179586476925286766559
#define DEG_TO_RAD 0.017453292519943295769236907684886
#define RAD_TO_DEG 57.295779513082320876798154814105
#define LSBFIRST 0
#define MSBFIRST 1
#define RISING 0x01
#define FALLING 0x02
#define CHANGE 0x03
#define constrain(amt, low, high) ((amt) < (low) ? (low) : ((amt) > (high) ? (high) : (amt)))
#define radians(deg) ((deg) * DEG_TO_RAD)
#define degrees(rad) ((rad) * RAD_TO_DEG)
#define sq(x) ((x) * (x))
#define noInterrupts() ((void)0)
#define interrupts() ((void)0)
#define lowByte(w) ((uint8_t)((w) & 0xff))
#define highByte(w) ((uint8_t)((w) >> 8))
#define bitRead(value, bit) (((value) >> (bit)) & 0x01)
#define bit(b) (1UL << (b))

typedef bool boolean;
typedef uint8_t byte;

#ifdef __cplusplus
void setup(void);
void loop(void);
long random(long);
long random(long, long);
void randomSeed(unsigned long);
long map(long, long, long, long, long);

#include <algorithm>
#include <cmath>

#include "WCharacter.h"
#include "WString.h"
#include "Stream.h"
#include "Printable.h"
#include "Print.h"
#include "IPAddress.h"
#include "Client.h"
#include "Server.h"
#include "Udp.h"
#include "HardwareSerial.h"
#include "Esp.h"

// unsigned int and size_t are one type on the ESP32 and two here; the shared
// code compares String lengths with buffer sizes.
namespace std {
// One and the same type on 32-bit processors; in a browser they are as wide
// as each other and still two types.
#if __SIZEOF_SIZE_T__ > __SIZEOF_INT__ || defined(__EMSCRIPTEN__)
constexpr size_t min(unsigned int a, size_t b) { return a < b ? a : b; }
constexpr size_t min(size_t a, unsigned int b) { return a < b ? a : b; }
constexpr size_t max(unsigned int a, size_t b) { return a > b ? a : b; }
constexpr size_t max(size_t a, unsigned int b) { return a > b ? a : b; }
#endif
}  // namespace std

using std::abs;
using std::isinf;
using std::isnan;
using std::max;
using std::min;
using std::round;

// The main thread has the system's stack.
#define SET_LOOP_TASK_STACK_SIZE(size) static_assert((size) > 0)
extern "C" bool getLocalTime(struct tm* info, uint32_t ms = 5000);
extern "C" void configTime(long gmt_offset, int dst_offset, const char* s1, const char* s2 = nullptr, const char* s3 = nullptr);
extern "C" void configTzTime(const char* tz, const char* s1, const char* s2 = nullptr, const char* s3 = nullptr);
#endif
