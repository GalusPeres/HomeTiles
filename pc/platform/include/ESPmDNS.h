#pragma once
// The panel does not announce itself yet; it is paired by its address.
#include <Arduino.h>
typedef struct { const char* key; const char* value; } mdns_txt_item_t;
static inline esp_err_t mdns_service_txt_set(const char*, const char*, mdns_txt_item_t*, uint8_t) { return ESP_OK; }
class MDNSResponder {
 public:
  // True, or HomeTiles tries again on every pass of its loop.
  bool begin(const char*) { return true; }
  void end() {}
  bool addService(const char*, const char*, uint16_t) { return true; }
};
inline MDNSResponder MDNS;
