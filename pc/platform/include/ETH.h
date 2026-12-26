#pragma once
// The panel's wired network is whatever the operating system is connected
// with. Addresses are set there, not here, so config() is refused.
#include <Arduino.h>
#include "ht_network.h"
enum { ETH_PHY_IP101 = 1 };
enum { EMAC_CLK_EXT_IN = 0 };
class ETHClass {
 public:
  bool begin(int, int, int, int, int, int) { return true; }
  bool config(IPAddress, IPAddress, IPAddress, IPAddress = IPAddress()) { return false; }
  void setRoutePrio(int) {}
  bool connected() { return ht_network_state().ip != 0; }
  bool hasIP() { return ht_network_state().ip != 0; }
  IPAddress localIP() { return IPAddress(ht_network_state().ip); }
  IPAddress gatewayIP() { return IPAddress(ht_network_state().gateway); }
  IPAddress dnsIP() { return IPAddress(ht_network_state().dns); }
};
inline ETHClass ETH;
