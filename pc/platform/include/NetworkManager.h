#pragma once
#include <Arduino.h>
class NetworkManager {
 public:
  bool begin() { return true; }
  int hostByName(const char* host, IPAddress& result);
  const char* getHostname();
  static bool setHostname(const char*) { return true; }
  uint8_t* macAddress(uint8_t* mac);
  String macAddress();
};
extern NetworkManager Network;
