// SPDX-FileCopyrightText: 2026 HomeTiles contributors
// SPDX-License-Identifier: MIT

// Issue #181 (Guition JC1060P470C V3): ESP-IDF's wifi_start()
// (esp_wifi/src/wifi_default.c) gives up at WIFI_EVENT_STA_START when
// esp_wifi_get_mac() fails. With ESP-Hosted that happens when the C6's answer
// is lost. The lwIP interface is then never added and its input function stays
// NULL (esp_netif_new() only allocates it). WIFI_EVENT_STA_CONNECTED still
// brings that interface up through esp_netif_action_connected(), DHCP fails on
// MTU 0 ("dhcp client start failed"), and the first received frame jumps to
// NULL in wlanif_input(). That is the boot loop in the reporter's log.
//
// Every ESP32-P4 build links with -Wl,--wrap=esp_netif_action_connected
// (release workflow and tools/build-firmware-local.ps1). A station that never
// started is started here first, with its MAC asked again. Without a MAC it
// stays down and disconnects, so the next connection tries again. While the
// interface is down, wlanif_input() frees every received frame.
//
// The C6 version line lives here too. This file must not include Arduino.h
// (or WiFi.h): Arduino's esp32-hal-log.h turns ESP_LOGE into log_e, which a
// DebugLevel=none build compiles to nothing (b825 lost the line that way).

#include <sdkconfig.h>

#if defined(CONFIG_ESP_WIFI_REMOTE_ENABLED) && CONFIG_ESP_WIFI_REMOTE_ENABLED

#include "src/network/hosted_wifi_start_guard.h"

#include <esp32-hal-hosted.h>
#include <esp_err.h>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_netif_net_stack.h>
#include <esp_wifi.h>
#include <lwip/netif.h>

extern "C" void __real_esp_netif_action_connected(void* esp_netif,
                                                  esp_event_base_t base,
                                                  int32_t event_id,
                                                  void* data);

namespace {

// The console shows ERROR lines on every board (UART and USB-JTAG), also
// where Serial is on the other port.
constexpr const char* kTag = "HomeTiles";

// netif_add() sets the input function; a never-started interface has none.
bool stationInterfaceAdded(esp_netif_t* netif) {
  const struct netif* lwip =
      static_cast<const struct netif*>(esp_netif_get_netif_impl(netif));
  return lwip != nullptr && lwip->input != nullptr;
}

}  // namespace

extern "C" void __wrap_esp_netif_action_connected(void* esp_netif,
                                                  esp_event_base_t base,
                                                  int32_t event_id,
                                                  void* data) {
  esp_netif_t* netif = static_cast<esp_netif_t*>(esp_netif);
  if (netif != nullptr && base == WIFI_EVENT &&
      event_id == WIFI_EVENT_STA_CONNECTED && !stationInterfaceAdded(netif)) {
    uint8_t mac[6] = {};
    const esp_err_t mac_err = esp_wifi_get_mac(WIFI_IF_STA, mac);
    if (mac_err == ESP_OK) {
      // What wifi_start() skipped: the MAC, then the start that adds the
      // lwIP interface.
      esp_netif_set_mac(netif, mac);
      esp_netif_action_start(netif, base, WIFI_EVENT_STA_START, nullptr);
    }
    if (!stationInterfaceAdded(netif)) {
      ESP_LOGE(kTag,
               "Wi-Fi station connected but never started (no MAC from the C6: %s); "
               "staying down and reconnecting",
               esp_err_to_name(mac_err));
      esp_wifi_disconnect();
      return;
    }
    ESP_LOGE(kTag, "Wi-Fi station started late: its start had no MAC from the C6");
  }
  __real_esp_netif_action_connected(esp_netif, base, event_id, data);
}

void hometiles_log_coprocessor_version_once() {
  static bool logged = false;
  if (logged) return;
  logged = true;
  // The versions the core read at ESP-Hosted start (no new RPC).
  uint32_t host[3] = {};
  uint32_t c6[3] = {};
  hostedGetHostVersion(&host[0], &host[1], &host[2]);
  hostedGetSlaveVersion(&c6[0], &c6[1], &c6[2]);
  const bool reported = c6[0] || c6[1] || c6[2];
  ESP_LOGE(kTag, "ESP-Hosted host %lu.%lu.%lu, C6 firmware %lu.%lu.%lu%s",
           static_cast<unsigned long>(host[0]), static_cast<unsigned long>(host[1]),
           static_cast<unsigned long>(host[2]), static_cast<unsigned long>(c6[0]),
           static_cast<unsigned long>(c6[1]), static_cast<unsigned long>(c6[2]),
           reported ? "" : " (not reported)");
}

#endif
