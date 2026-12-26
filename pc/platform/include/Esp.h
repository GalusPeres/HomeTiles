#pragma once
#include <stdint.h>
#include "WString.h"
class EspClass {
 public:
  [[noreturn]] void restart();
  uint32_t getHeapSize();
  uint32_t getFreeHeap();
  uint32_t getMinFreeHeap();
  uint32_t getMaxAllocHeap();
  uint32_t getPsramSize();
  uint32_t getFreePsram();
  uint32_t getMinFreePsram();
  uint32_t getMaxAllocPsram();
  uint32_t getFlashChipSize();
  uint32_t getSketchSize();
  uint32_t getFreeSketchSpace();
  uint32_t getCpuFreqMHz();
  uint32_t getCycleCount();
  uint64_t getEfuseMac();
  uint16_t getChipRevision() { return 0; }
  uint8_t getChipCores();
  const char* getChipModel();
  const char* getSdkVersion();
  String getSketchMD5() { return String(); }
};
extern EspClass ESP;
