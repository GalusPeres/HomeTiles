#pragma once
// HomeTiles never drives a Wi-Fi radio on Linux; its settings page and its
// hotspot get a driver that is always off. The browser build's panel is on
// Wi-Fi like most panels: joined to the demo's network with a good signal and
// the page's address (platform/src/network.cpp).
#include "Network.h"
#include "esp_wifi.h"
typedef enum { WL_NO_SHIELD = 255, WL_STOPPED = 254, WL_IDLE_STATUS = 0, WL_NO_SSID_AVAIL, WL_SCAN_COMPLETED, WL_CONNECTED, WL_CONNECT_FAILED, WL_CONNECTION_LOST, WL_DISCONNECTED } wl_status_t;
typedef wifi_mode_t WiFiMode_t;
#define WIFI_OFF WIFI_MODE_NULL
#define WIFI_STA WIFI_MODE_STA
#define WIFI_AP WIFI_MODE_AP
#define WIFI_AP_STA WIFI_MODE_APSTA
enum { WIFI_FAST_SCAN, WIFI_ALL_CHANNEL_SCAN };
enum { WIFI_CONNECT_AP_BY_SIGNAL, WIFI_CONNECT_AP_BY_SECURITY };
enum wifi_power_t { WIFI_POWER_5dBm = 20, WIFI_POWER_11dBm = 44, WIFI_POWER_19_5dBm = 78 };
typedef enum { WIFI_REASON_UNSPECIFIED = 1, WIFI_REASON_ASSOC_LEAVE = 8 } wifi_err_reason_t;
typedef enum { ARDUINO_EVENT_WIFI_STA_START, ARDUINO_EVENT_WIFI_STA_STOP, ARDUINO_EVENT_WIFI_SCAN_DONE, ARDUINO_EVENT_WIFI_STA_CONNECTED, ARDUINO_EVENT_WIFI_STA_DISCONNECTED, ARDUINO_EVENT_WIFI_STA_AUTHMODE_CHANGE, ARDUINO_EVENT_WIFI_STA_GOT_IP, ARDUINO_EVENT_WIFI_STA_GOT_IP6, ARDUINO_EVENT_WIFI_STA_LOST_IP } arduino_event_id_t;
typedef struct {
  struct { uint8_t reason; int8_t rssi; } wifi_sta_disconnected;
  struct { uint8_t number; } wifi_scan_done;
  struct { uint8_t channel; wifi_auth_mode_t authmode; } wifi_sta_connected;
  struct { struct { esp_ip4_addr_t ip; } ip_info; } got_ip;
} arduino_event_info_t;
#define WIFI_SCAN_RUNNING (-1)
#define WIFI_SCAN_FAILED (-2)
typedef NetworkClient WiFiClient;
typedef NetworkServer WiFiServer;
#ifndef __EMSCRIPTEN__
class WiFiClass {
 public:
  wl_status_t status() { return WL_STOPPED; }
  wl_status_t begin(const char*, const char* = nullptr) { return WL_STOPPED; }
  wl_status_t begin() { return WL_STOPPED; }
  bool mode(wifi_mode_t) { return true; }
  wifi_mode_t getMode() { return WIFI_MODE_NULL; }
  bool disconnect(bool = false, bool = false, unsigned long = 0) { return true; }
  bool reconnect() { return false; }
  bool isConnected() { return false; }
  bool setSleep(bool) { return true; }
  bool setSleep(wifi_ps_type_t) { return true; }
  bool getSleep() { return false; }
  bool setAutoReconnect(bool) { return true; }
  bool getAutoReconnect() { return false; }
  void persistent(bool) {}
  bool setHostname(const char*) { return true; }
  const char* getHostname() { return Network.getHostname(); }
  bool config(IPAddress, IPAddress, IPAddress, IPAddress = IPAddress(), IPAddress = IPAddress()) { return true; }
  IPAddress localIP() { return IPAddress(); }
  IPAddress gatewayIP() { return IPAddress(); }
  IPAddress subnetMask() { return IPAddress(); }
  IPAddress dnsIP(uint8_t = 0) { return IPAddress(); }
  int hostByName(const char* host, IPAddress& out) { return Network.hostByName(host, out); }
  String SSID() { return String(); }
  String SSID(uint8_t) { return String(); }
  String BSSIDstr() { return String(); }
  int8_t RSSI() { return 0; }
  int32_t RSSI(uint8_t) { return 0; }
  int32_t channel() { return 0; }
  wifi_auth_mode_t encryptionType(uint8_t) { return WIFI_AUTH_OPEN; }
  int16_t scanNetworks(bool = false, bool = false, bool = false, uint32_t = 300) { return WIFI_SCAN_FAILED; }
  int16_t scanComplete() { return WIFI_SCAN_FAILED; }
  void scanDelete() {}
  const char* disconnectReasonName(wifi_err_reason_t) { return "none"; }
  void setScanMethod(int) {}
  void setSortMethod(int) {}
  bool setTxPower(wifi_power_t) { return true; }
  template <typename Callback> int onEvent(Callback) { return 0; }
  bool softAP(const char*, const char* = nullptr, int = 1, int = 0, int = 4) { return false; }
  bool softAPConfig(IPAddress, IPAddress, IPAddress) { return true; }
  bool softAPdisconnect(bool = false) { return true; }
  IPAddress softAPIP() { return IPAddress(); }
  uint8_t softAPgetStationNum() { return 0; }
  uint8_t* macAddress(uint8_t* mac) { return Network.macAddress(mac); }
  String macAddress() { return Network.macAddress(); }
};
#else
#include <chrono>

#include "ht_network.h"

class WiFiClass {
 public:
  wl_status_t status() { return joined_ ? WL_CONNECTED : started() ? WL_DISCONNECTED : WL_STOPPED; }
  wl_status_t begin(const char* ssid, const char* = nullptr) {
    ssid_ = ssid ? ssid : "";
    joined_ = started() && ssid_.length() > 0;
    return status();
  }
  wl_status_t begin() { joined_ = started() && ssid_.length() > 0; return status(); }
  bool mode(wifi_mode_t m) { mode_ = m; if (!started()) joined_ = false; return true; }
  wifi_mode_t getMode() { return mode_; }
  bool disconnect(bool = false, bool = false, unsigned long = 0) { joined_ = false; return true; }
  bool reconnect() { joined_ = started() && ssid_.length() > 0; return joined_; }
  bool isConnected() { return joined_; }
  bool setSleep(bool) { return true; }
  bool setSleep(wifi_ps_type_t) { return true; }
  bool getSleep() { return false; }
  bool setAutoReconnect(bool) { return true; }
  bool getAutoReconnect() { return true; }
  void persistent(bool) {}
  bool setHostname(const char*) { return true; }
  const char* getHostname() { return Network.getHostname(); }
  bool config(IPAddress, IPAddress, IPAddress, IPAddress = IPAddress(), IPAddress = IPAddress()) { return true; }
  IPAddress localIP() { return joined_ ? IPAddress(ht_network_state().ip) : IPAddress(); }
  IPAddress gatewayIP() { return joined_ ? IPAddress(ht_network_state().gateway) : IPAddress(); }
  IPAddress subnetMask() { return joined_ ? IPAddress(255, 255, 255, 0) : IPAddress(); }
  IPAddress dnsIP(uint8_t = 0) { return joined_ ? IPAddress(ht_network_state().dns) : IPAddress(); }
  int hostByName(const char* host, IPAddress& out) { return Network.hostByName(host, out); }
  String SSID() { return joined_ ? ssid_ : String(); }
  String BSSIDstr() { return joined_ ? String("A4:2B:B0:3C:91:5E") : String(); }
  // A little movement, as a real signal has.
  int8_t RSSI() { return joined_ ? static_cast<int8_t>(-51 - static_cast<long long>(seconds() / 7) % 3) : 0; }
  int32_t channel() { return joined_ ? 6 : 0; }
  // A scan takes a moment and finds the demo's network and its neighbours.
  int16_t scanNetworks(bool async = false, bool = false, bool = false, uint32_t = 300) {
    scan_started_ = seconds();
    return async ? WIFI_SCAN_RUNNING : kFound;
  }
  int16_t scanComplete() {
    if (scan_started_ < 0) return WIFI_SCAN_FAILED;
    return seconds() - scan_started_ < 1.2 ? WIFI_SCAN_RUNNING : kFound;
  }
  void scanDelete() { scan_started_ = -1; }
  String SSID(uint8_t i) { return i < kFound ? String(i == 0 && ssid_.length() ? ssid_.c_str() : kNetworks[i].ssid) : String(); }
  int32_t RSSI(uint8_t i) { return i < kFound ? kNetworks[i].rssi : 0; }
  wifi_auth_mode_t encryptionType(uint8_t i) { return i < kFound ? kNetworks[i].auth : WIFI_AUTH_OPEN; }
  const char* disconnectReasonName(wifi_err_reason_t) { return "none"; }
  void setScanMethod(int) {}
  void setSortMethod(int) {}
  bool setTxPower(wifi_power_t) { return true; }
  template <typename Callback> int onEvent(Callback) { return 0; }
  bool softAP(const char*, const char* = nullptr, int = 1, int = 0, int = 4) { return false; }
  bool softAPConfig(IPAddress, IPAddress, IPAddress) { return true; }
  bool softAPdisconnect(bool = false) { return true; }
  IPAddress softAPIP() { return IPAddress(); }
  uint8_t softAPgetStationNum() { return 0; }
  uint8_t* macAddress(uint8_t* mac) { return Network.macAddress(mac); }
  String macAddress() { return Network.macAddress(); }

 private:
  struct Found { const char* ssid; int32_t rssi; wifi_auth_mode_t auth; };
  static constexpr int16_t kFound = 4;
  static constexpr Found kNetworks[kFound] = {
      {"Home", -48, WIFI_AUTH_WPA2_PSK},
      {"Home-Guest", -57, WIFI_AUTH_WPA2_PSK},
      {"Garden-Repeater", -66, WIFI_AUTH_WPA2_PSK},
      {"Neighbours", -81, WIFI_AUTH_WPA2_PSK},
  };
  static double seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  }
  bool started() const { return mode_ == WIFI_MODE_STA || mode_ == WIFI_MODE_APSTA; }
  wifi_mode_t mode_ = WIFI_MODE_NULL;
  String ssid_;
  bool joined_ = false;
  double scan_started_ = -1;
};
#endif
extern WiFiClass WiFi;
