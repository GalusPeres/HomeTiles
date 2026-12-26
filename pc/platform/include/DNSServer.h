#pragma once
#include <Arduino.h>
enum class DNSReplyCode { NoError = 0 };
class DNSServer {
 public:
  bool start(uint16_t, const String&, const IPAddress&) { return false; }
  void processNextRequest() {}
  void setErrorReplyCode(DNSReplyCode) {}
  void stop() {}
};
