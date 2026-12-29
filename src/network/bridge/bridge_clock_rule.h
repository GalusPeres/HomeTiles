#pragma once

#include <stdint.h>

#include "src/core/json_scan.h"

// When the panel asks Home Assistant for the time, and what it takes for an
// answer (bridge_clock.h). Pure, for the host tests.
namespace bridge_clock {

// `{"utc_ms":1767031234567}`: a moment of this century, else nothing. Read
// digit by digit, a float has not enough of them.
inline bool parse(const char* json, int length, int64_t& utc_ms) {
  const int at = hometiles_json::valueOffset(json, length, "utc_ms");
  if (at < 0) return false;
  int64_t value = 0;
  int digits = 0;
  for (int i = at; i < length && json[i] >= '0' && json[i] <= '9'; ++i) {
    if (++digits > 14) return false;
    value = value * 10 + (json[i] - '0');
  }
  if (value < 1735689600000LL || value > 4102444800000LL) return false;  // 2025 to 2100
  utc_ms = value;
  return true;
}

// Decides when to ask. A time server that answers always wins: the Bridge is asked
// for the first time 5 s after the Bridge is there, then only while no server
// has answered for three hours (they are asked every hour).
class Asker {
 public:
  static constexpr uint32_t kFirstMs = 5000;
  static constexpr uint32_t kServerSilentMs = 3UL * 3600UL * 1000UL;
  static constexpr uint32_t kAgainMs = 3600UL * 1000UL;

  void server_answered(uint32_t now) {
    server_ms_ = now;
    server_known_ = true;
  }

  bool due(uint32_t now, bool connected) {
    if (!connected) {
      connected_ = false;
      return false;
    }
    if (!connected_) {
      connected_ = true;
      next_ms_ = now + kFirstMs;
      unanswered_ = 0;
    }
    if (server_known_ && now - server_ms_ < kServerSilentMs) return false;
    server_known_ = false;
    if (static_cast<int32_t>(now - next_ms_) < 0) return false;
    // A Bridge without the time (before v0.9.14b11) never answers: asked a few
    // times, then once an hour like one that does.
    static constexpr uint32_t kRetryMs[] = {10000, 30000, 120000};
    next_ms_ = now + (unanswered_ < 3 ? kRetryMs[unanswered_] : kAgainMs);
    if (unanswered_ < 3) ++unanswered_;
    return true;
  }
  // An answer came: the next question in an hour.
  void settle(uint32_t now) {
    unanswered_ = 3;
    next_ms_ = now + kAgainMs;
  }

 private:
  uint32_t server_ms_ = 0;
  uint32_t next_ms_ = 0;
  uint8_t unanswered_ = 0;
  bool server_known_ = false;
  bool connected_ = false;
};

}  // namespace bridge_clock
