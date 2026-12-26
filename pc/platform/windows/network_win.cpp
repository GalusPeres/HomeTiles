// The PC's address for HomeTiles' "native Ethernet": the adapter of the
// default route (the lowest metric with a gateway), its gateway and first DNS.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include <vector>

#include "ht_network.h"
#include "ht_winsock.h"

HtWiredState ht_win_network_state() {
  HtWiredState state;
  htw_startup();
  ULONG size = 16 * 1024;
  std::vector<unsigned char> buffer;
  ULONG result = ERROR_BUFFER_OVERFLOW;
  for (int tries = 0; tries < 3 && result == ERROR_BUFFER_OVERFLOW; ++tries) {
    buffer.resize(size);
    result = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_ANYCAST, nullptr,
                                  reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
  }
  if (result != NO_ERROR) return state;
  ULONG best_metric = ~0ul;
  for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); a; a = a->Next) {
    if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || !a->FirstUnicastAddress) continue;
    uint32_t ip = 0, gateway = 0, dns = 0;
    for (auto* u = a->FirstUnicastAddress; u && !ip; u = u->Next)
      if (u->Address.lpSockaddr->sa_family == AF_INET) ip = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr)->sin_addr.s_addr;
    for (auto* g = a->FirstGatewayAddress; g && !gateway; g = g->Next)
      if (g->Address.lpSockaddr->sa_family == AF_INET) gateway = reinterpret_cast<sockaddr_in*>(g->Address.lpSockaddr)->sin_addr.s_addr;
    for (auto* d = a->FirstDnsServerAddress; d && !dns; d = d->Next)
      if (d->Address.lpSockaddr->sa_family == AF_INET) dns = reinterpret_cast<sockaddr_in*>(d->Address.lpSockaddr)->sin_addr.s_addr;
    if (!ip) continue;
    // An adapter with a gateway before one without (VPNs and virtual switches
    // often have none), then the lowest metric.
    const ULONG metric = (gateway ? 0 : 0x80000000ul) | (a->Ipv4Metric & 0x7ffffffful);
    if (metric >= best_metric) continue;
    best_metric = metric;
    state.ip = ip;
    state.gateway = gateway;
    state.dns = dns;
  }
  return state;
}
