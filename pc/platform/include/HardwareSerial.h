#pragma once
#include "Stream.h"
// The firmware's log: standard output, one line at a time.
class HardwareSerial : public Stream {
 public:
  void begin(unsigned long) {}
  void end() {}
  void setTxBufferSize(size_t) {}
  void setRxBufferSize(size_t) {}
  void setTxTimeoutMs(uint32_t) {}
  void setDebugOutput(bool) {}
  int available() override;
  int read() override;
  int peek() override { return -1; }
  int availableForWrite() { return 4096; }
  void flush() override;
  size_t write(uint8_t c) override;
  size_t write(const uint8_t* data, size_t size) override;
  using Print::write;
  operator bool() const { return true; }
};
extern HardwareSerial Serial;
