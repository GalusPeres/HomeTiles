#pragma once
#include <Arduino.h>
#define U_FLASH 0
#define UPDATE_SIZE_UNKNOWN 0xFFFFFFFF
#define UPDATE_ERROR_OK 0
class UpdateClass {
 public:
  bool begin(size_t = UPDATE_SIZE_UNKNOWN, int = U_FLASH) { return false; }
  size_t write(uint8_t*, size_t) { return 0; }
  bool end(bool = false) { return false; }
  void abort() {}
  bool isRunning() { return false; }
  void clearError() {}
  bool hasError() { return true; }
  uint8_t getError() { return 1; }
  const char* errorString() { return "No firmware partition on Linux"; }
  void printError(Print& out) { out.println(errorString()); }
  size_t size() { return 0; }
  size_t progress() { return 0; }
  size_t remaining() { return 0; }
};
inline UpdateClass Update;
