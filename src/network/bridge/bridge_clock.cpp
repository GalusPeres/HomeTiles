#include "src/network/bridge/bridge_clock.h"

#include <Arduino.h>
#include <atomic>
#include <sys/time.h>
#include <time.h>

#include "src/network/bridge/bridge_clock_rule.h"
#include "src/network/network_manager.h"

// Only a chip's own clock is set here; HomeTiles on a computer takes the
// computer's.
#if defined(ESP_PLATFORM)
#include <esp_sntp.h>
#define BRIDGE_CLOCK_SETS_TIME 1
#else
#define BRIDGE_CLOCK_SETS_TIME 0
#endif

namespace bridge_clock {
namespace {

// The time servers answer on the network stack's task, the Bridge on the
// network worker; the loop alone decides (Asker).
std::atomic<uint32_t> g_server_at{0};
std::atomic<bool> g_server_answered{false};
std::atomic<bool> g_bridge_answered{false};
Asker g_asker;

}  // namespace

void begin() {
#if BRIDGE_CLOCK_SETS_TIME
  static bool begun = false;
  if (begun) return;
  begun = true;
  sntp_set_time_sync_notification_cb([](struct timeval*) {
    g_server_at.store(millis());
    g_server_answered.store(true);
  });
#endif
}

void service() {
#if BRIDGE_CLOCK_SETS_TIME
  if (g_server_answered.exchange(false)) g_asker.server_answered(g_server_at.load());
  const uint32_t now = millis();
  if (g_bridge_answered.exchange(false)) g_asker.settle(now);
  if (!g_asker.due(now, networkManager.isMqttConnected())) return;
  const char* topic = networkManager.getTimeRequestTopic();
  if (topic) networkManager.mqttEnqueuePublish(topic, "{}", false);
#endif
}

void take(const char* json, size_t length) {
#if BRIDGE_CLOCK_SETS_TIME
  int64_t utc_ms = 0;
  if (!json || !parse(json, static_cast<int>(length), utc_ms)) return;
  struct timeval before {};
  gettimeofday(&before, nullptr);
  const struct timeval at = {static_cast<time_t>(utc_ms / 1000), static_cast<suseconds_t>((utc_ms % 1000) * 1000)};
  settimeofday(&at, nullptr);
  g_bridge_answered.store(true);
  const long long moved = static_cast<long long>(at.tv_sec) - static_cast<long long>(before.tv_sec);
  // The first time, and when the clock was off; not every hour.
  if (moved > 2 || moved < -2) {
    Serial.println("[Clock] No time server answers: the time is Home Assistant's now");
  }
#else
  (void)json;
  (void)length;
#endif
}

}  // namespace bridge_clock
