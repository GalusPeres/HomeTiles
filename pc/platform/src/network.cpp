// Name lookup, the panel's identity and the wired state. The operating system
// owns every interface; HomeTiles sees one "native Ethernet" with its address.
#include <arpa/inet.h>
#ifndef _WIN32
#include <ifaddrs.h>
#endif
#include <net/if.h>
#include <netdb.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#undef INADDR_NONE  // Arduino has an object of this name
#include <Network.h>
#include <WiFi.h>

#include "esp_mac.h"
#include "ht_linux.h"
#include "ht_network.h"
#include "nvs_flash.h"

NetworkManager Network;
WiFiClass WiFi;

int NetworkManager::hostByName(const char* host, IPAddress& out) {
  if (!host || !*host) return 0;
  if (out.fromString(host)) return 1;
  addrinfo hints{};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* list = nullptr;
  if (getaddrinfo(host, nullptr, &hints, &list) != 0 || !list) return 0;
  out = IPAddress(reinterpret_cast<sockaddr_in*>(list->ai_addr)->sin_addr.s_addr);
  freeaddrinfo(list);
  return 1;
}

const char* NetworkManager::getHostname() {
  static char name[64];
  if (gethostname(name, sizeof(name) - 1) != 0) strcpy(name, "hometiles");
  return name;
}

uint8_t* NetworkManager::macAddress(uint8_t* mac) { esp_read_mac(mac, ESP_MAC_WIFI_STA); return mac; }
String NetworkManager::macAddress() {
  uint8_t m[6];
  macAddress(m);
  char text[18];
  snprintf(text, sizeof(text), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
  return String(text);
}

// The device id in Home Assistant comes from this address. A network card can
// change (a moved VM, another adapter), so the panel draws its own address once
// and keeps it with its data.
extern "C" esp_err_t esp_read_mac(uint8_t* out, esp_mac_type_t) {
  static uint8_t mac[6];
  static const bool ready = [] {
    nvs_flash_init();
    nvs_handle_t h;
    if (nvs_open("ht_linux", NVS_READWRITE, &h) != ESP_OK) return false;
    size_t size = sizeof(mac);
    if (nvs_get_blob(h, "mac", mac, &size) != ESP_OK || size != sizeof(mac)) {
      esp_fill_random(mac, sizeof(mac));
      mac[0] = static_cast<uint8_t>((mac[0] & 0xfc) | 0x02);  // locally administered, unicast
      nvs_set_blob(h, "mac", mac, sizeof(mac));
    }
    nvs_close(h);
    return true;
  }();
  memcpy(out, mac, sizeof(mac));
  return ready ? ESP_OK : ESP_FAIL;
}
extern "C" esp_err_t esp_efuse_mac_get_default(uint8_t* mac) { return esp_read_mac(mac, ESP_MAC_BASE); }

#ifdef _WIN32
// platform/windows/network_win.cpp
HtWiredState ht_win_network_state();
#endif

HtWiredState ht_network_state() {
#ifdef _WIN32
  return ht_win_network_state();
}
#else
  HtWiredState state;
#ifdef __EMSCRIPTEN__
  // A web page has no interfaces: the panel's network is the page itself
  // (platform/web/sockets_web.cpp), always up, with a made-up address.
  in_addr a{};
  inet_pton(AF_INET, "192.168.1.50", &a);
  state.ip = a.s_addr;
  inet_pton(AF_INET, "192.168.1.1", &a);
  state.gateway = state.dns = a.s_addr;
  return state;
#endif
  // The interface of the default route, else the first one with an address.
  char name[IFNAMSIZ] = "";
  if (FILE* f = fopen("/proc/net/route", "re")) {
    char line[256], iface[64];
    unsigned long dest, gateway;
    while (fgets(line, sizeof(line), f)) {
      if (sscanf(line, "%63s %lx %lx", iface, &dest, &gateway) == 3 && dest == 0 && gateway != 0) {
        strncpy(name, iface, sizeof(name) - 1);
        state.gateway = static_cast<uint32_t>(gateway);
        break;
      }
    }
    fclose(f);
  }
  ifaddrs* list = nullptr;
  if (getifaddrs(&list) == 0) {
    for (ifaddrs* a = list; a; a = a->ifa_next) {
      if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || (a->ifa_flags & IFF_LOOPBACK)) continue;
      if (!(a->ifa_flags & IFF_RUNNING) || (name[0] && strcmp(name, a->ifa_name) != 0)) continue;
      state.ip = reinterpret_cast<sockaddr_in*>(a->ifa_addr)->sin_addr.s_addr;
      break;
    }
    freeifaddrs(list);
  }
  if (FILE* f = fopen("/etc/resolv.conf", "re")) {
    char line[256], addr[64];
    while (fgets(line, sizeof(line), f)) {
      in_addr in;
      if (sscanf(line, "nameserver %63s", addr) == 1 && inet_pton(AF_INET, addr, &in) == 1) { state.dns = in.s_addr; break; }
    }
    fclose(f);
  }
  return state;
}
#endif  // _WIN32
