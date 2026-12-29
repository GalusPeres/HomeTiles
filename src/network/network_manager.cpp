#include "src/network/network_manager.h"
#include "src/network/secure/command_channel.h"
#include "src/network/link/link_config.h"
#include "src/core/security/ht_crypto.h"
#include "src/network/transport/network_transport.h"
#include "src/network/wifi_event_log_limit.h"
#include "src/network/hosted_wifi_start_guard.h"
#include "src/core/config/config_manager.h"
#include "src/core/tasks/idle_gives_way.h"
#include "src/network/mqtt/mqtt_handlers.h"
#include "src/network/mqtt/mqtt_topics.h"
#include "src/network/bridge/ha_bridge_config.h"
#include "src/web/server/web_admin.h"
#include "src/ui/ui_manager.h"
#include "src/ui/tabs/settings/tab_settings.h"
#include "src/devices/device.h"
#include "src/core/hardware/board_hal.h"
#include "src/core/diagnostics/crash_log.h"
#include "src/video/camera_stream.h"
#include "src/video/local_camera/local_camera.h"
#include "src/audio/speaker.h"
#include "src/ui/status/panel_messages.h"
#include <atomic>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <ESPmDNS.h>
#include <WiFi.h>

#if defined(CONFIG_IDF_TARGET_ESP32P4)
// Optional diagnostic hook exported by the HomeTiles ESP-Hosted SDIO object.
// Keep it weak so stock-core and non-P4 builds remain link-compatible.
extern "C" void hometiles_sdio_get_rx_diag(
    uint32_t* last_pkt_len_raw, uint32_t* rx_byte_count,
    uint32_t* last_interrupts, uint32_t* legal_fffff_hits,
    uint32_t* pending_drains, uint32_t* alloc_retries,
    uint32_t* bus_faults) __attribute__((weak));
#endif

// Shared instance.
HomeTilesNetworkManager networkManager;

static constexpr uint16_t kMqttBufferOta = 1024;
static constexpr uint16_t kMqttBufferNormal = 16 * 1024;
// When media tiles are configured, the normal buffer must fit Bridge
// media states with embedded 240 px covers: about 14 KB JPEG or 19 KB
// base64/JSON. PubSubClient discards them at 16 KB; covers then arrived
// only by chance during a 32 KB large-buffer window.
static constexpr uint16_t kMqttBufferMedia = 24 * 1024;
static constexpr uint16_t kMqttBufferLarge = 32 * 1024;
static constexpr uint32_t kMqttPostConnectQuietMs = 3000;
// The direct link needs no such pause: its own Bridge answers, and one message
// is one bounded frame. The tiles' live values came 3 to 6.5 s after the
// connection until then (71 subscriptions on the V2).
static constexpr uint32_t kLinkPostConnectQuietMs = 1000;
static constexpr uint32_t kWiredDhcpWaitMs = 10000;
// While Ethernet has carrier, delay Wi-Fi until this no-IP timeout.
// Starting Hosted consumes the DMA memory the Ethernet backend needs
// for data buffers; in the 2026-07-16 field test Ethernet never came up
// while Wi-Fi kept retrying an unresponsive C6. The timeout also lets
// Wi-Fi take over on networks without DHCP.
static constexpr uint32_t kWiredLinkWifiBlockMs = 60000;
// Consecutive STA start failures that mark ESP-Hosted unresponsive
// after RPC timeouts to the C6 coprocessor.
static constexpr uint8_t kWifiStartWedgeThreshold = 3;
// Healthy WiFi.begin()/mode calls return in milliseconds. An unresponsive
// C6 reaches the 5-second RPC timeout. A connection attempt longer than
// this threshold is evidence of a stuck transport even if the call
// formally reports success.
static constexpr uint32_t kWifiRpcSlowMs = 3000;
// ESP-Hosted caches WiFi.status(). If MQTT disconnects while that cache
// still reports WL_CONNECTED, probe a real RPC after a short grace period.
// Healthy Wi-Fi takes milliseconds; an unresponsive C6 costs one 5-second
// timeout before the safe recovery path takes over.
static constexpr uint32_t kWifiHealthProbeDelayMs = 15000;
static constexpr uint32_t kWifiHealthProbeIntervalMs = 60000;
// Minimum uptime before an automatic transport-recovery restart.
// Avoid a tight reboot loop if the C6 remains faulty.
static constexpr uint32_t kWedgeRestartMinUptimeMs = 2 * 60 * 1000;
static constexpr uint8_t kMqttOutboundDrainNormal = 12;
static constexpr uint8_t kMqttOutboundDrainStorm = 1;
static constexpr size_t kMqttMinDmaLargestBeforeTx = 8 * 1024;
// Contiguous emergency reserve for ESP-Hosted. Hold it while healthy and
// release it under DMA pressure so SDIO RX/TX immediately has an
// unfragmented block, without depending on small free regions eventually
// coalescing.
static constexpr size_t kMqttDmaReserveBytes = 12 * 1024;
static constexpr size_t kMqttDmaReserveRearmLargest =
    kMqttDmaReserveBytes + kMqttMinDmaLargestBeforeTx + 4 * 1024;
static constexpr uint32_t kMqttDmaReserveRearmStableMs = 5000;
// A large request must not wait indefinitely at the DMA threshold.
// If releasing the reserve does not restore enough heap, rebuild only
// the Wi-Fi/SDIO transport in a controlled recovery.
static constexpr uint32_t kMqttDmaRecoveryWaitMs = 5000;
static constexpr uint32_t kMqttDmaRecoveryCooldownMs = 30000;
// Subscribe/unsubscribe can immediately trigger retained packets. On P4,
// space these control packets so SDIO RX can forward each response to the
// MQTT inbound queue and release its DMA buffer.
static constexpr uint32_t kMqttSdioControlQuietMs = 50;
// Over the direct link. A page being built holds the loop for up to 0.5 s:
// its queue takes 64 messages.
static constexpr uint32_t kLinkSdioControlQuietMs = 20;

// A Wi-Fi join over ESP-Hosted (all-channel scan, association, 4-way
// handshake, DHCP) can take longer than the 5 s retry period on the P4, and
// with auto-reconnect off every retry is a new WiFi.begin() that aborts the
// attempt in progress (Waveshare 7B, issue #41: IP after 5.9 to 7.3 s; with
// 5 s the station left at each retry, reason 8 ASSOC_LEAVE, and never got an
// IP). Give each attempt this long before the next WiFi.begin().
static constexpr uint32_t kWifiJoinWindowMs = 30000;
static std::atomic<uint32_t> wifi_join_started_ms{0};

// A join the station gives up on before the window ends (access point not
// found while the router restarts, handshake refused) is retried after the
// usual 5 s instead. The event task records the failure; update() on the loop
// task moves wifi_retry_at.
//
// ASSOC_LEAVE is the station leaving on its own. The attempt aborted by the
// next WiFi.begin() leaves at once and does not count, as in the core's own
// reconnect (STA.cpp). Later it is a join that ended by itself: on the V2 the
// first one after every restart, 2.8 s after its start and just before it was
// associated (all 14 boot logs of 2026-12-23; the access point still knows
// the station from before the restart, the S3 leaves it before). Waiting for
// the window's end left the panel without a network for 28 s each time. The
// next attempt went through at once, so it comes after a second.
static constexpr uint32_t kWifiRetryAfterFailureMs = 5000;
static constexpr uint32_t kWifiRetryAfterLeaveMs = 1000;
static constexpr uint32_t kWifiAbortedLeaveMs = 1000;
static std::atomic<bool> wifi_join_window_open{false};
static std::atomic<uint32_t> wifi_join_failed_ms{0};  // millis() | 1, 0 = none
static std::atomic<bool> wifi_join_left_once{false};   // since the last connection
static std::atomic<uint32_t> wifi_join_retry_wait_ms{kWifiRetryAfterFailureMs};

// One line per station event, with the disconnect reason: without it a
// failed join only shows "WiFi: Connecting to ..." every few seconds. A join
// that keeps failing repeats the same events, so each kind of line prints at
// most once a minute (wifi_event_log_limit.h); the failure itself is always
// recorded for update().
static wifi_event_log::Limiter wifi_event_log_limiter;

static void logWifiEvent(arduino_event_id_t event, arduino_event_info_t info) {
  const unsigned long since =
      static_cast<unsigned long>(millis() - wifi_join_started_ms.load());
  unsigned reason = 0;
  if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    reason = info.wifi_sta_disconnected.reason;
    const bool left = reason == WIFI_REASON_ASSOC_LEAVE;
    if ((!left || since >= kWifiAbortedLeaveMs) && wifi_join_window_open.load()) {
      const bool first_leave = left && !wifi_join_left_once.exchange(true);
      wifi_join_retry_wait_ms = first_leave ? kWifiRetryAfterLeaveMs : kWifiRetryAfterFailureMs;
      wifi_join_failed_ms = millis() | 1u;
    }
  }
  char line[160];
  switch (event) {
    case ARDUINO_EVENT_WIFI_STA_START:
      snprintf(line, sizeof(line), "station started");
      break;
    case ARDUINO_EVENT_WIFI_STA_STOP:
      snprintf(line, sizeof(line), "station stopped");
      break;
    case ARDUINO_EVENT_WIFI_SCAN_DONE:
      snprintf(line, sizeof(line), "scan done, %u networks (+%lu ms)",
               static_cast<unsigned>(info.wifi_scan_done.number), since);
      break;
    case ARDUINO_EVENT_WIFI_STA_CONNECTED:
      snprintf(line, sizeof(line), "associated, channel %u, auth mode %u (+%lu ms)",
               static_cast<unsigned>(info.wifi_sta_connected.channel),
               static_cast<unsigned>(info.wifi_sta_connected.authmode), since);
      break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
      snprintf(line, sizeof(line), "disconnected, reason %u (%s), RSSI %d (+%lu ms)",
               reason, WiFi.disconnectReasonName(static_cast<wifi_err_reason_t>(reason)),
               static_cast<int>(info.wifi_sta_disconnected.rssi), since);
      break;
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:
      snprintf(line, sizeof(line), "got IP %s (+%lu ms)",
               IPAddress(info.got_ip.ip_info.ip.addr).toString().c_str(), since);
      break;
    case ARDUINO_EVENT_WIFI_STA_LOST_IP:
      snprintf(line, sizeof(line), "lost IP");
      break;
    default:
      return;
  }
  uint32_t skipped = 0;
  if (!wifi_event_log_limiter.allow(
          wifi_event_log::key(static_cast<uint32_t>(event), reason), millis(), &skipped)) {
    return;
  }
  if (skipped) {
    Serial.printf("[WiFi] Event: %s, %lu more like it since the last one\n", line,
                  static_cast<unsigned long>(skipped));
  } else {
    Serial.printf("[WiFi] Event: %s\n", line);
  }
}

static void applyWifiAutoReconnectPolicy() {
#if defined(CONFIG_ESP_HOSTED_ENABLED) && CONFIG_ESP_HOSTED_ENABLED
  // ESP32-P4 uses ESP-Hosted control RPCs. HomeTiles owns normal reconnects;
  // this reduces repeated reconnect RPCs from the Arduino event task. Its
  // first retry is unconditional, so RPC serialization remains mandatory.
  WiFi.setAutoReconnect(false);
#else
  WiFi.setAutoReconnect(true);
#endif
}

// Keep the MQTT receive buffer small immediately after connecting. It
// now lives in PSRAM, but this quiet window still prevents large history
// or Bridge replies from competing with the retained-message burst for
// SDIO RX buffers.
static constexpr uint32_t kMqttStormWindowMs = 8000;
// The direct link has a fixed buffer and its Bridge answers history and energy
// at once: the shown graphs' requests go out in that window, one at a time.
// All of them waited it out, so every graph and energy tile stayed empty for
// 8 s after each connection (V2 and S3 logs 2026-12-23: "HA timeout" twice per
// graph, then every answer in the same moment).
static constexpr uint32_t kLinkRequestGapMs = 250;

static bool topicEndsWith(const char* topic, const char* end) {
  const size_t length = strlen(topic), tail = strlen(end);
  return length >= tail && strcmp(topic + length - tail, end) == 0;
}

// An answer of a few KB for a tile that is on the screen now; the panel's own
// announcement and the Bridge's configuration stay behind the burst.
static bool asksForGraph(const char* topic) {
  return topicEndsWith(topic, "/history/request") || topicEndsWith(topic, "/energy/request");
}

// ---------------------------------------------------------------------------
// Outbound-Command-Queues (Single-Owner MQTT)
//
// Counterpart to the inbound queue in mqtt_handlers.cpp: any task may
// enqueue, but only the worker dequeues commands and accesses mqtt_client.
// Normal publishes, large-response requests and SDIO control commands
// have separate queues. History, energy and Bridge requests must wait
// when DMA reserve is low without holding up scene, light or other small
// interactive commands. Allocate one block per command as
// [MqttOutboundCmd][topic\0][payload], preferring PSRAM, like mqttAllocInbound().
// ---------------------------------------------------------------------------
enum class MqttCmdKind : uint8_t { PUBLISH, SUBSCRIBE, UNSUBSCRIBE };

struct MqttOutboundCmd {
  MqttCmdKind kind;
  bool retain;
  uint32_t large_buffer_hold_ms;
  uint32_t editable_connection_generation;
  size_t payload_len;
  char* topic;       // Points into the same allocation.
  uint8_t* payload;  // Points into the same allocation; empty for SUBSCRIBE/UNSUBSCRIBE.
};

// 64 entries covered a mqttReloadDynamicSlots() burst, but the combined
// post-connect routes, discovery, settings, snapshot and reload can queue
// about 90 commands while the worker is inside a large readPacket().
// Use 128 entries to accommodate that burst.
static constexpr size_t kMqttPublishQueueDepth = 128;
static constexpr size_t kMqttLargePublishQueueDepth = 32;
static constexpr size_t kMqttControlQueueDepth = 128;
static std::atomic<uint32_t> g_editable_connection_generation{1};
static QueueHandle_t g_mqtt_publish_queue = nullptr;
static QueueHandle_t g_mqtt_large_publish_queue = nullptr;
static QueueHandle_t g_mqtt_control_queue = nullptr;
static uint32_t g_mqtt_outbound_dropped = 0;
static uint32_t g_mqtt_last_tx_guard_log_ms = 0;
static uint32_t g_mqtt_sdio_control_quiet_until = 0;
static void* g_mqtt_dma_reserve = nullptr;
static volatile bool g_mqtt_dma_reserve_held = false;
static uint32_t g_mqtt_dma_reserve_rearm_since = 0;
static uint32_t g_mqtt_dma_low_since = 0;
static uint32_t g_mqtt_dma_recovery_cooldown_until = 0;

static void initMqttDmaReserve() {
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  if (g_mqtt_dma_reserve || !networkTransport.isSdioWifiActive()) return;
  g_mqtt_dma_reserve = heap_caps_malloc(
      kMqttDmaReserveBytes,
      MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
  if (g_mqtt_dma_reserve) {
    g_mqtt_dma_reserve_held = true;
    Serial.printf("[%s] DMA reserve allocated: %u KB\n", networkManager.bridgeLogName(),
                  static_cast<unsigned>(kMqttDmaReserveBytes / 1024));
  } else {
    Serial.printf("[%s] WARNING: Could not allocate DMA reserve\n", networkManager.bridgeLogName());
  }
#endif
}

static void releaseMqttDmaReserve(const char* reason) {
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  if (!g_mqtt_dma_reserve) return;
  g_mqtt_dma_reserve_held = false;
  heap_caps_free(g_mqtt_dma_reserve);
  g_mqtt_dma_reserve = nullptr;
  g_mqtt_dma_reserve_rearm_since = 0;
  Serial.printf("[%s] DMA reserve released (%s), largest=%u KB\n", networkManager.bridgeLogName(),
                reason ? reason : "?",
                static_cast<unsigned>(
                    heap_caps_get_largest_free_block(
                        MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) /
                    1024));
#else
  (void)reason;
#endif
}

// Under pressure, release the guaranteed contiguous reserve first.
// Reallocate only after several seconds with substantially more than
// reserve plus minimum-block headroom, avoiding allocation/free churn.
static size_t serviceMqttDmaHeadroom(uint32_t now_ms) {
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  if (!networkTransport.isSdioWifiActive()) {
    g_mqtt_dma_reserve_rearm_since = 0;
    return static_cast<size_t>(-1);
  }

  size_t largest =
      heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
  if (largest < kMqttMinDmaLargestBeforeTx && g_mqtt_dma_reserve) {
    const size_t largest_before_release = largest;
    g_mqtt_dma_reserve_held = false;
    heap_caps_free(g_mqtt_dma_reserve);
    g_mqtt_dma_reserve = nullptr;
    g_mqtt_dma_reserve_rearm_since = 0;
    largest =
        heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    Serial.printf(
        "[MQTT] DMA reserve released: largest %u KB -> %u KB\n",
        static_cast<unsigned>(largest_before_release / 1024),
        static_cast<unsigned>(largest / 1024));
  }

  if (!g_mqtt_dma_reserve) {
    if (largest >= kMqttDmaReserveRearmLargest) {
      if (g_mqtt_dma_reserve_rearm_since == 0) {
        g_mqtt_dma_reserve_rearm_since = now_ms;
      } else if ((uint32_t)(now_ms - g_mqtt_dma_reserve_rearm_since) >=
                 kMqttDmaReserveRearmStableMs) {
        void* reserve = heap_caps_malloc(
            kMqttDmaReserveBytes,
            MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
        if (reserve) {
          g_mqtt_dma_reserve = reserve;
          g_mqtt_dma_reserve_held = true;
          largest = heap_caps_get_largest_free_block(
              MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
          Serial.printf("[%s] DMA reserve allocated again, largest=%u KB\n", networkManager.bridgeLogName(),
                        static_cast<unsigned>(largest / 1024));
        }
        g_mqtt_dma_reserve_rearm_since = 0;
      }
    } else {
      g_mqtt_dma_reserve_rearm_since = 0;
    }
  }
  return largest;
#else
  (void)now_ms;
  return static_cast<size_t>(-1);
#endif
}

// heap_caps_get_largest_free_block() walks the whole internal heap under the
// heap lock with interrupts masked on this core. The worker runs every 2 ms,
// and a flash write from the other core must wait for this core (IDF flash
// IPC); both interrupt watchdog crash dumps during Web Admin saves showed
// this walk. The per-pass pressure check therefore reuses a recent result;
// the gates in front of large transmissions still walk every time.
#if defined(CONFIG_IDF_TARGET_ESP32P4)
static constexpr uint32_t kMqttDmaPassCheckIntervalMs = 100;
static uint32_t g_mqtt_dma_pass_checked_ms = 0;
static size_t g_mqtt_dma_pass_largest = static_cast<size_t>(-1);

static size_t serviceMqttDmaHeadroomPerPass(uint32_t now_ms) {
  if (g_mqtt_dma_pass_checked_ms != 0 &&
      static_cast<uint32_t>(now_ms - g_mqtt_dma_pass_checked_ms) < kMqttDmaPassCheckIntervalMs) {
    return g_mqtt_dma_pass_largest;
  }
  g_mqtt_dma_pass_checked_ms = now_ms != 0 ? now_ms : 1;
  g_mqtt_dma_pass_largest = serviceMqttDmaHeadroom(now_ms);
  return g_mqtt_dma_pass_largest;
}
#endif

static MqttOutboundCmd* mqttAllocOutbound(MqttCmdKind kind,
                                          const char* topic,
                                          const uint8_t* payload,
                                          size_t payload_len,
                                          bool retain,
                                          uint32_t large_buffer_hold_ms) {
  if (!topic || !*topic) return nullptr;
  const size_t topic_len = strlen(topic);
  const size_t total = sizeof(MqttOutboundCmd) + topic_len + 1 + payload_len;
  uint8_t* block = static_cast<uint8_t*>(heap_caps_malloc(total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!block) block = static_cast<uint8_t*>(heap_caps_malloc(total, MALLOC_CAP_8BIT));
  if (!block) return nullptr;
  MqttOutboundCmd* cmd = reinterpret_cast<MqttOutboundCmd*>(block);
  cmd->kind = kind;
  cmd->retain = retain;
  cmd->editable_connection_generation = g_editable_connection_generation.load();
  cmd->large_buffer_hold_ms = large_buffer_hold_ms;
  cmd->payload_len = payload_len;
  cmd->topic = reinterpret_cast<char*>(block + sizeof(MqttOutboundCmd));
  cmd->payload = reinterpret_cast<uint8_t*>(cmd->topic + topic_len + 1);
  memcpy(cmd->topic, topic, topic_len);
  cmd->topic[topic_len] = '\0';
  if (payload_len) memcpy(cmd->payload, payload, payload_len);
  return cmd;
}

// Never block or process inline, which would access mqtt_client from
// the wrong task. Drop and log allocation or queue-capacity failures.
static bool enqueueOutboundCmd(MqttCmdKind kind,
                               const char* topic,
                               const uint8_t* payload,
                               size_t payload_len,
                               bool retain,
                               bool priority = false,
                               uint32_t large_buffer_hold_ms = 0) {
  // With an active Bridge pairing, panel commands travel sealed on the secure
  // topic instead (src/network/secure/command_channel.h). Everything else,
  // and every command without pairing, is published unchanged.
  command_channel::SealedPublish sealed;
  if (kind == MqttCmdKind::PUBLISH) {
    switch (command_channel::prepareOutbound(topic, payload, payload_len, &sealed)) {
      case command_channel::OutboundResult::Plain:
        break;
      case command_channel::OutboundResult::Sealed:
        topic = sealed.topic();
        payload = sealed.payload();
        payload_len = sealed.length();
        retain = false;
        break;
      case command_channel::OutboundResult::Held:
        return true;
      case command_channel::OutboundResult::Dropped:
        return false;
    }
  }
  const bool large_publish =
      kind == MqttCmdKind::PUBLISH && large_buffer_hold_ms > 0;
  QueueHandle_t queue = kind == MqttCmdKind::PUBLISH
                            ? (large_publish ? g_mqtt_large_publish_queue
                                             : g_mqtt_publish_queue)
                            : g_mqtt_control_queue;
  if (!queue) return false;
  MqttOutboundCmd* cmd = mqttAllocOutbound(
      kind, topic, payload, payload_len, retain, large_buffer_hold_ms);
  if (!cmd) {
    Serial.printf("[%s] Outbound allocation failed -> command dropped\n", networkManager.bridgeLogName());
    return false;
  }
  const BaseType_t queued = priority
                                ? xQueueSendToFront(queue, &cmd, 0)
                                : xQueueSend(queue, &cmd, 0);
  if (queued != pdTRUE) {
    heap_caps_free(cmd);
    ++g_mqtt_outbound_dropped;
    Serial.printf("[%s] Outbound %s queue full -> dropped (#%u)\n", networkManager.bridgeLogName(),
                  kind != MqttCmdKind::PUBLISH
                      ? "Control"
                      : (large_publish ? "Large-Publish" : "Publish"),
                  static_cast<unsigned>(g_mqtt_outbound_dropped));
    return false;
  }
  return true;
}

static void purgeOutboundQueue() {
  QueueHandle_t queues[] = {g_mqtt_publish_queue,
                            g_mqtt_large_publish_queue,
                            g_mqtt_control_queue};
  for (QueueHandle_t queue : queues) {
    if (!queue) continue;
    MqttOutboundCmd* cmd = nullptr;
    while (xQueueReceive(queue, &cmd, 0) == pdTRUE) {
      if (cmd) heap_caps_free(cmd);
    }
  }
}

// ---------------------------------------------------------------------------
// Single streamed publish (local camera JPEG)
//
// Payloads above the client buffer are written with beginPublish/write/
// endPublish by the worker, which stays the only owner of mqtt_client. The
// submitting task keeps ownership of the bytes and waits for the result; the
// slot is never queued twice. Claimed = being filled by the submitter,
// Pending = ready for the worker, Active = being written by the worker.
// ---------------------------------------------------------------------------
enum : uint8_t {
  kStreamIdle = 0,
  kStreamClaimed,
  kStreamPending,
  kStreamActive,
  kStreamSent,
  kStreamFailed,
};
static constexpr size_t kStreamTopicCapacity = 192;
static constexpr size_t kStreamChunkBytes = 2048;
// A stream that cannot start (DMA headroom, startup burst) within this time
// fails instead of holding the camera buffer indefinitely. A submitter
// deadline may end the wait earlier.
static constexpr uint32_t kStreamStartTimeoutMs = 8000;
// P4 SDIO: the DMA headroom is checked again before every 8 KiB of payload.
// A stream that makes no progress for this long is aborted; a partially sent
// PUBLISH cannot be resumed, so that closes the connection.
static constexpr size_t kStreamHeadroomCheckBytes = 8 * 1024;
static constexpr uint32_t kStreamStallLimitMs = 3000;
static constexpr uint32_t kStreamHeadroomSliceMs = 10;
static std::atomic<uint8_t> g_stream_state{kStreamIdle};
static char g_stream_topic[kStreamTopicCapacity] = {};
static const uint8_t* g_stream_data = nullptr;
static size_t g_stream_length = 0;
static uint32_t g_stream_submitted_ms = 0;
// Absolute millis() by which a Pending stream must have started; 0 = none.
static uint32_t g_stream_start_deadline_ms = 0;
static SemaphoreHandle_t g_stream_done = nullptr;
static uint32_t g_stream_sent_count = 0;
static uint32_t g_stream_failed_count = 0;
static uint32_t g_stream_last_log_ms = 0;

static bool streamLogDue(uint32_t now_ms) {
  if (g_stream_last_log_ms != 0 &&
      static_cast<uint32_t>(now_ms - g_stream_last_log_ms) < 60000) {
    return false;
  }
  g_stream_last_log_ms = now_ms == 0 ? 1 : now_ms;
  return true;
}

// Retained commands would replay a snapshot request after every reconnect.
// The flag is only visible inside the client callback, so filter there.
static bool dropRetainedLocalCameraCommand(BridgeTransportClient& client,
                                           const char* topic) {
  if (!client.lastPublishRetained() ||
      !(local_camera::isCommandTopic(topic) || speaker::isCommandTopic(topic) ||
        speaker::isAssistCommandTopic(topic) || panel_messages::isCommandTopic(topic))) {
    return false;
  }
  static uint32_t dropped = 0;
  ++dropped;
  if (dropped == 1 || (dropped % 20U) == 0U) {
    Serial.printf("[LocalCam] Ignored retained command (count=%u)\n",
                  static_cast<unsigned>(dropped));
  }
  return true;
}

// Use the full 48-bit MAC, not just its low 16 bits. Two panels from
// similar manufacturing batches were observed to collide in those bits:
// HA silently rejected one Zeroconf event as already configured because
// both panels reported the same device_id. Use the MAC as hexadecimal
// text without the former "tab5_lvgl_" prefix.
void buildDeviceId(char* buffer, size_t len) {
  if (!buffer || !len) return;
  uint64_t mac = ESP.getEfuseMac();
  snprintf(buffer, len, "%012llX", (unsigned long long)(mac & 0xFFFFFFFFFFFFULL));
}

static void logMdnsHeap(const char* tag) {
  const uint32_t dma_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
  const uint32_t dma_largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
  Serial.printf("[mDNS] %s | DMA free=%u KB | DMA largest=%u KB\n",
                tag, dma_free / 1024, dma_largest / 1024);
}

static void logNetworkHeap(const char* tag) {
  const uint32_t int_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  const uint32_t int_largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
  const uint32_t dma_free =
      heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
  const uint32_t dma_largest =
      heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
  const uint32_t psram_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  Serial.printf("[Network/Mem] %s | Int free=%u KB | Int largest=%u KB | "
                "DMA free=%u KB | DMA largest=%u KB | PSRAM free=%u KB\n",
                tag ? tag : "?",
                static_cast<unsigned>(int_free / 1024),
                static_cast<unsigned>(int_largest / 1024),
                static_cast<unsigned>(dma_free / 1024),
                static_cast<unsigned>(dma_largest / 1024),
                static_cast<unsigned>(psram_free / 1024));
}

static bool parseConfiguredIp(const char* value, IPAddress& out) {
  if (!value || !value[0]) return false;
  String text = value;
  text.trim();
  if (!text.length()) return false;
  return out.fromString(text);
}

static void applyWifiAddressing(const DeviceConfig& cfg) {
  if (!cfg.wifi_static_enabled) {
    WiFi.config(IPAddress(), IPAddress(), IPAddress());
    return;
  }

  IPAddress ip;
  IPAddress gateway;
  IPAddress subnet;
  IPAddress dns;

  const bool has_ip = parseConfiguredIp(cfg.wifi_static_ip, ip);
  const bool has_gateway = parseConfiguredIp(cfg.wifi_gateway, gateway);
  const bool has_subnet = parseConfiguredIp(cfg.wifi_subnet, subnet);
  const bool has_dns = parseConfiguredIp(cfg.wifi_dns, dns);

  if (has_ip || has_gateway || has_subnet || has_dns) {
    if (has_ip && has_gateway && has_subnet) {
      if (!has_dns) {
        dns = gateway;
      }
      if (WiFi.config(ip, gateway, subnet, dns)) {
        Serial.printf("WiFi: Static IP %s / GW %s / MASK %s / DNS %s\n",
                      ip.toString().c_str(),
                      gateway.toString().c_str(),
                      subnet.toString().c_str(),
                      dns.toString().c_str());
      } else {
        Serial.println("WiFi: Static IP configuration failed, fallback to DHCP");
        WiFi.config(IPAddress(), IPAddress(), IPAddress());
      }
    } else {
      Serial.println("WiFi: Incomplete static IP configuration, fallback to DHCP");
      WiFi.config(IPAddress(), IPAddress(), IPAddress());
    }
  } else {
    WiFi.config(IPAddress(), IPAddress(), IPAddress());
  }
}

bool HomeTilesNetworkManager::isWiredConnected() const {
  return networkTransport.isUsbEthernetConnected() ||
         networkTransport.isNativeEthernetConnected();
}

bool HomeTilesNetworkManager::isWiredLinkUp() const {
  return networkTransport.isUsbEthernetLinkUp() ||
         networkTransport.isNativeEthernetLinkUp();
}

bool HomeTilesNetworkManager::isWifiStationEnabled() const {
  return (static_cast<uint8_t>(WiFi.getMode()) &
          static_cast<uint8_t>(WIFI_MODE_STA)) != 0;
}

bool HomeTilesNetworkManager::ensureWifiStationStarted() {
  wifi_suspended_for_wired = false;
  applyWifiAutoReconnectPolicy();
#if defined(DEVICE_ESP32_S3_RGB_480)
  // Arduino-ESP32 defaults WiFi persistence to true. Set RAM storage before
  // the first WiFi.mode() call, otherwise esp_wifi_set_mode() can update NVS
  // after the S3 RGB scanout is already visible. The old call below happened
  // too late to protect that first transition.
  WiFi.persistent(false);
#endif
  if (!isWifiStationEnabled()) {
    // On these Guition P4 boards, the card is mounted on SDMMC slot 0 while
    // ESP-Hosted starts on slot 1. Mount the card again after that shared host
    // transition so the FAT driver uses the final runtime state.
#if defined(DEVICE_GUITION_JC1060P470C_FAMILY) || \
    defined(DEVICE_GUITION_JC8012P4A1)
    const bool sd_was_mounted = Device::suspendSDCardForNetworkTransition();
#endif
    const bool wifi_started = WiFi.mode(WIFI_STA);
#if defined(DEVICE_GUITION_JC1060P470C_FAMILY) || \
    defined(DEVICE_GUITION_JC8012P4A1)
    if (sd_was_mounted && !Device::resumeSDCardAfterNetworkTransition()) {
      Serial.println("[Network] SD remount after ESP-Hosted start failed");
    }
#endif
    if (!wifi_started) {
      networkTransport.setWifiDriverActive(false);
      Serial.println("WiFi: STA start failed");
      return false;
    }
    logNetworkHeap("after-WiFi.mode");
#if defined(CONFIG_ESP_HOSTED_ENABLED) && CONFIG_ESP_HOSTED_ENABLED
    hometiles_log_coprocessor_version_once();
#endif
  }

  networkTransport.setWifiDriverActive(true);
  applyWifiAutoReconnectPolicy();
  WiFi.persistent(false);
  return true;
}

void HomeTilesNetworkManager::stopWifiForWired() {
  if (wifi_suspended_for_wired ||
      !networkTransport.isWifiDriverActive()) {
    return;
  }
  // Block every transport-level WiFi status/IP query before the hosted driver
  // teardown starts. On ESP32-P4, an overlapping RPC can otherwise outlive
  // the queue/semaphore it is using.
  wifi_suspended_for_wired = true;
  networkTransport.setWifiDriverActive(false);

  // ESP-Hosted and the SD card use separate P4 SDMMC slots, but IDF 5.5
  // deinitializes the shared SDMMC host queue when Hosted is torn down.
  // Unmount first and remount immediately afterwards so no stale semaphore
  // remains inside the mounted FAT driver.
  const bool sd_was_mounted = Device::suspendSDCardForNetworkTransition();
  WiFi.setAutoReconnect(false);
  // WIFI_OFF performs one controlled mode query followed by the complete
  // Arduino/ESP-Hosted teardown. Avoid the former disconnect()+getMode()
  // sequence, which issued several RPCs exactly while DMA was being released.
  const bool stopped = WiFi.mode(WIFI_OFF);
  if (sd_was_mounted && !Device::resumeSDCardAfterNetworkTransition()) {
    Serial.println("[Network] WARNING: SD card not mounted after Wi-Fi stop");
  }
  networkTransport.setWifiDriverActive(!stopped);
  wifi_ps_state_known = false;

  if (stopped) {
    Serial.println("[Network] Wi-Fi/SDIO stopped: Ethernet is active");
  } else {
    Serial.println("[Network] Wi-Fi stop for Ethernet failed");
    wifi_suspended_for_wired = false;
  }
}

bool HomeTilesNetworkManager::recoverWifiFromDmaStarvation() {
  if (!mqtt_transport_recovery_requested) return false;

#if defined(CONFIG_IDF_TARGET_ESP32P4)
  if (!networkTransport.isSdioWifiActive() ||
      networkTransport.isEthernetMode()) {
    mqtt_transport_recovery_requested = false;
    mqtt_preserve_outbound_on_connect = false;
    return false;
  }

  Serial.println(
      "[Network] MQTT TX recovery: rebuilding Wi-Fi/SDIO in a controlled manner");
  if (webAdminServer.isRunning()) webAdminServer.stop();
  stopMdns();
  was_connected = false;

  // As with switching exclusively to Ethernet, unmount SD first.
  // ESP-Hosted and SD use separate slots, but IDF teardown resets their
  // shared SDMMC host queue.
  const bool sd_was_mounted = Device::suspendSDCardForNetworkTransition();
  networkTransport.setWifiDriverActive(false);
  WiFi.setAutoReconnect(false);
  const bool stopped = WiFi.mode(WIFI_OFF);
  if (sd_was_mounted && !Device::resumeSDCardAfterNetworkTransition()) {
    Serial.println(
        "[Network] WARNING: SD card not mounted after Wi-Fi recovery");
  }

  wifi_ps_state_known = false;
  wifi_suspended_for_wired = false;
  mqtt_retry_at = 0;
  mqtt_connect_failures = 0;

  if (!stopped) {
    // The old driver is still active. Release the worker so normal connection
    // backoff remains available; the cooldown bounds another recovery attempt.
    networkTransport.setWifiDriverActive(true);
    mqtt_transport_recovery_requested = false;
    Serial.println("[Network] Wi-Fi/SDIO recovery: driver stop failed");
    return true;
  }

  // Let IDF teardown release all tasks and buffers. Retain the display
  // and its fast SRAM draw buffer.
  delay(100);
  wifi_retry_at = 0;
  connectWifi();
  mqtt_transport_recovery_requested = false;
  Serial.println("[Network] Wi-Fi/SDIO recovery: rebuild initiated");
  return true;
#else
  mqtt_transport_recovery_requested = false;
  mqtt_preserve_outbound_on_connect = false;
  return false;
#endif
}

// ========== Initialization ==========
void HomeTilesNetworkManager::init() {
  networkTransport.begin();
  networkTransport.update();
  transport_generation_seen = networkTransport.generation();
  Serial.println("🌐 Initializing Network Manager...");
  static bool wifi_event_log_registered = false;
  if (!wifi_event_log_registered) {
    WiFi.onEvent(logWifiEvent);
    wifi_event_log_registered = true;
  }

  if (!configManager.isConfigured()) {
    Serial.println("⚠️ No network configuration available");
    return;
  }

  const DeviceConfig& cfg = configManager.getConfig();

  wired_was_connected = isWiredConnected();
  wired_link_was_up = isWiredLinkUp();
  if (wired_link_was_up && !wired_was_connected) {
    wired_ip_wait_until = millis() + kWiredDhcpWaitMs;
  }
  if (networkTransport.isEthernetMode()) {
    // Fixed Ethernet mode never starts Wi-Fi/ESP-Hosted in this boot session.
    // Without a cable or adapter the device stays offline. The former Wi-Fi
    // fallback forced both stacks to compete for DMA RAM.
    Serial.printf("[Network] Ethernet mode: %s, Wi-Fi remains off\n",
                  wired_was_connected ? networkTransport.activeName()
                                      : "waiting for link/DHCP");
  } else {
    // Wi-Fi mode starts no Ethernet backend, so the former wait before
    // starting Wi-Fi is unnecessary.
    ensureWifiStationStarted();
    wifi_retry_at = 0;  // Attempt to connect immediately.
  }

  // Build Bridge/request topics once here: they depend only on the fixed
  // eFuse MAC. Rebuilding Strings on each worker reconnect would race
  // loop-task reads such as getBridgeApplyTopic(). init() runs before the
  // worker starts.
  char did[24];
  buildDeviceId(did, sizeof(did));
  String base = "tab5_lvgl/config/";
  base += did;
  bridge_apply_topic_ = base + "/bridge/apply";
  bridge_request_topic_ = base + "/bridge/request";
  history_request_topic_ = base + "/history/request";
  history_response_topic_ = base + "/history/response";
  weather_request_topic_ = base + "/weather/request";
  energy_request_topic_ = base + "/energy/request";
  energy_response_topic_ = base + "/energy/response";
  time_request_topic_ = base + "/time/request";
  time_response_topic_ = base + "/time/response";
  bridge_icons_topic_ = base + "/bridge/icons";

  // A stored Bridge address replaces MQTT (docs-dev/bridge-link.md).
  link_configured_ = link_config::configured();
  if (link_configured_) {
    const link_config::Settings& link = link_config::current();
    strncpy(link_host_, link.host, sizeof(link_host_) - 1);
    link_port_ = link.port;
    if (link.pair_requested) requestLinkPairing(true);
    mqtt_client.useLink(true);
  }
  mqtt_enabled = link_configured_ || configManager.hasMqttConfig();
  if (mqtt_enabled) {
    // MQTT setup precedes worker startup, so direct client access is safe.
    mqtt_client.setClient(net_client);
    if (link_configured_) {
      mqtt_client.setServer(link_host_, link_port_);
      Serial.printf("[Link] Direct Bridge link to %s:%u\n",
                    link_host_, static_cast<unsigned>(link_port_));
    } else {
      mqtt_client.setServer(cfg.mqtt_host, cfg.mqtt_port);
    }
    setMqttBufferSize(mqttNormalBufferSize(), "init");
    installMessageCallback();
  } else {
    Serial.println("[Network] No connection to Home Assistant set up; not connecting");
  }

  Serial.println("✓ Network Manager initialized");
}

// ========== Connect Wi-Fi ==========
void HomeTilesNetworkManager::connectWifi() {
  wifi_retry_at = millis() + 5000UL;  // Retry in 5s
  wifi_join_window_open = false;

  // Fixed Ethernet mode keeps Wi-Fi off regardless of retries, reconnects
  // or UI requests. Returning to Wi-Fi requires changing the network mode
  // and restarting.
  if (networkTransport.isEthernetMode()) return;

  // Do not retry a driver marked unresponsive. Calls into partially alive
  // Hosted state can block the loop for seconds on RPC timeouts; update()
  // handles the Ethernet or restart recovery path.
  if (wifi_wedge_latched) return;

  // Any connection attempt, including manual connection, changed credentials
  // or leaving AP mode, clears a previous manual disconnect.
  if (wifi_manual_disconnect) {
    wifi_manual_disconnect = false;
    applyWifiAutoReconnectPolicy();
  }

  networkTransport.update();
  if (isWiredConnected()) {
    stopWifiForWired();
    Serial.printf("WiFi: Not started, %s is active\n",
                  networkTransport.activeName());
    return;
  }
  if (isWiredLinkUp()) {
    // While wired carrier is present, reserve DMA RAM for Ethernet buffers
    // and DHCP startup. Wi-Fi may take over only after kWiredLinkWifiBlockMs
    // without an IP, for example on a network without DHCP, rather than after
    // the shorter DHCP window.
    const uint32_t link_since = wired_link_up_since;
    if (link_since == 0 ||
        (uint32_t)(millis() - link_since) < kWiredLinkWifiBlockMs) {
      Serial.println("WiFi: Not started, Ethernet link active");
      return;
    }
  }

  if (!configManager.isConfigured()) {
    Serial.println("WiFi: No configuration available");
    return;
  }

  const DeviceConfig& cfg = configManager.getConfig();
  if (cfg.wifi_ssid && cfg.wifi_ssid[0]) {
    const uint32_t attempt_started = millis();
    if (!ensureWifiStationStarted()) {
      // STA startup failure means an unresponsive C6 RPC or exhausted memory.
      // Use exponential backoff instead of spending about 5 seconds in a loop
      // RPC timeout every 5 seconds; recover after the failure threshold.
      if (wifi_start_failures < 255) ++wifi_start_failures;
      const uint32_t shift =
          wifi_start_failures < 4 ? wifi_start_failures : 4;
      wifi_retry_at = millis() + (5000UL << shift);  // 10s..80s
      if (wifi_start_failures >= kWifiStartWedgeThreshold) {
        handleWifiDriverWedge();
      }
      return;
    }
    Serial.printf("WiFi: Connecting to %s\n", cfg.wifi_ssid);
    applyWifiAddressing(cfg);
    // Join the strongest access point with this SSID. The Arduino default
    // (fast scan) joins the first one found, and the station never roams:
    // the Guition S3 stayed at -71 dBm on the far one of two UniFi APs while
    // the near one gave the P4 panels beside it -47 dBm. The full scan adds
    // about one to two seconds per connection attempt.
    wifi_join_started_ms = millis();
    wifi_join_failed_ms = 0;
    wifi_join_window_open = true;
    WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
    WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
    WiFi.begin(cfg.wifi_ssid, cfg.wifi_pass);
    wifi_retry_at = millis() + kWifiJoinWindowMs;

    // A slow call can signal a stuck transport even without a formal error.
    // Healthy calls take milliseconds; an unresponsive C6 reaches the
    // 5-second RPC timeout. Only the next fast successful attempt or a live
    // connection in update() clears the counter.
    const uint32_t attempt_ms = millis() - attempt_started;
    if (attempt_ms >= kWifiRpcSlowMs) {
      if (wifi_start_failures < 255) ++wifi_start_failures;
      Serial.printf(
          "WiFi: Connection attempt blocked for %lu ms (suspected RPC timeout %u/%u)\n",
          static_cast<unsigned long>(attempt_ms),
          static_cast<unsigned>(wifi_start_failures),
          static_cast<unsigned>(kWifiStartWedgeThreshold));
      const uint32_t shift =
          wifi_start_failures < 4 ? wifi_start_failures : 4;
      wifi_retry_at = millis() + (5000UL << shift);
      wifi_join_window_open = false;  // Keep the backoff.
      if (wifi_start_failures >= kWifiStartWedgeThreshold) {
        handleWifiDriverWedge();
      }
    } else {
      wifi_start_failures = 0;
    }
  }
}

bool HomeTilesNetworkManager::probeWifiDriverHealth(const char* context) {
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  if (wifi_wedge_latched ||
      networkTransport.isEthernetMode() ||
      !networkTransport.isWifiDriverActive()) {
    return !wifi_wedge_latched;
  }

  const uint32_t started = millis();
  (void)WiFi.getMode();
  const uint32_t elapsed = millis() - started;
  if (elapsed < kWifiRpcSlowMs) return true;

  wifi_start_failures = kWifiStartWedgeThreshold;
  Serial.printf(
      "[Network] Wi-Fi liveness probe blocked for %lu ms (%s): "
      "ESP-Hosted/C6 is not responding\n",
      static_cast<unsigned long>(elapsed),
      context && context[0] ? context : "without context");
  handleWifiDriverWedge(context);
  return false;
#else
  (void)context;
  return true;
#endif
}

void HomeTilesNetworkManager::handleWifiDriverWedge(const char* context) {
  if (wifi_wedge_latched) return;
  wifi_wedge_latched = true;

  const bool wired = isWiredLinkUp();
  String detail;
  detail.reserve(512);
  detail += "ESP-Hosted RPC timeout to C6";
  if (context && context[0]) {
    detail += " (";
    detail += context;
    detail += ')';
  }
  detail += '\n';
  detail += "Wedge indicators ";
  detail += wifi_start_failures;
  detail += '/';
  detail += kWifiStartWedgeThreshold;
  detail += '\n';
  detail += "Uptime ";
  detail += millis() / 1000;
  detail += " s | Ethernet link ";
  detail += wired ? "present" : "missing";
  detail += '\n';
  char mem[96];
  snprintf(mem, sizeof(mem), "mem int=%uKB largest=%uKB dma_largest=%uKB\n",
           static_cast<unsigned>(
               heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           static_cast<unsigned>(
               heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
           static_cast<unsigned>(heap_caps_get_largest_free_block(
                                     MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) /
                                 1024));
  detail += mem;
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  if (hometiles_sdio_get_rx_diag) {
    uint32_t last_raw = 0;
    uint32_t consumed = 0;
    uint32_t last_intr = 0;
    uint32_t legal_fffff = 0;
    uint32_t pending_drains = 0;
    uint32_t alloc_retries = 0;
    uint32_t bus_faults = 0;
    hometiles_sdio_get_rx_diag(
        &last_raw, &consumed, &last_intr, &legal_fffff,
        &pending_drains, &alloc_retries, &bus_faults);
    char sdio_diag[224];
    snprintf(
        sdio_diag, sizeof(sdio_diag),
        "sdio raw=0x%08lX consumed=%lu intr=0x%08lX "
        "legal_fffff=%lu pending_drains=%lu alloc_retries=%lu "
        "bus_faults=%lu\n",
        static_cast<unsigned long>(last_raw),
        static_cast<unsigned long>(consumed),
        static_cast<unsigned long>(last_intr),
        static_cast<unsigned long>(legal_fffff),
        static_cast<unsigned long>(pending_drains),
        static_cast<unsigned long>(alloc_retries),
        static_cast<unsigned long>(bus_faults));
    detail += sdio_diag;
    Serial.printf("[Network] %s", sdio_diag);
  } else {
    detail += "sdio diagnostics unavailable (stock/old hosted object)\n";
  }
#endif
  detail += camera_stream_is_active()
                ? "camera_stream=active\n"
                : "camera_stream=inactive\n";
  detail += local_camera::streamActive()
                ? "local_camera_stream=active\n"
                : "local_camera_stream=inactive\n";
  detail += wired
                ? "Continuing over Ethernet; Wi-Fi disabled until restart\n"
                : "Safe restart follows (also resets the C6)\n";
  CrashLog::appendNetworkWedgeReport(detail);

  Serial.printf("[Network] Wi-Fi driver is no longer responding - %s\n",
                wired ? "continuing over Ethernet (Wi-Fi off until restart)"
                      : "safe restart");
  if (!wired) {
    if (millis() >= kWedgeRestartMinUptimeMs) {
      Serial.flush();
      BoardHAL::prepareForRestart();
      delay(500);
      BoardHAL::restart();
    }
    // Too early for an automatic restart: keep the failure latched. update()
    // restarts after the minimum uptime if no link is available.
  }
}

// ========== Manual Wi-Fi disconnect from the Wi-Fi popup ==========
void HomeTilesNetworkManager::disconnectWifiManual() {
  wifi_manual_disconnect = true;
  if (networkTransport.activeKind() == NetworkTransportKind::Wifi &&
      isMqttConnected()) {
    disconnectMqtt();
  }
  WiFi.setAutoReconnect(false);
  if (isWifiStationEnabled()) WiFi.disconnect();
  Serial.println("WiFi: Manually disconnected (no automatic reconnect until connect/restart)");
}

// ========== Connect MQTT (worker only) ==========
void HomeTilesNetworkManager::connectMqtt() {
  if (!mqtt_enabled) return;
  mqtt_retry_at = millis() + 3000UL;  // Retry in 3s

  if (!networkTransport.isConnected()) return;
  if (mqtt_large_until == 0 && mqtt_client.getBufferSize() < mqttNormalBufferSize()) {
    setMqttBufferSize(mqttNormalBufferSize(), "connect");
  }

  if (!configManager.isConfigured()) {
    Serial.println("[Network] Not configured yet; not connecting");
    return;
  }

  const char* stat_topic = mqttTopics.topic(TopicKey::STAT_CONN);
  if (!stat_topic || !*stat_topic) {
    stat_topic = "tab5/stat/connected";
  }

  bool ok = false;
  if (mqtt_client.linkMode()) {
    if (!bridgeConnectionWanted()) {
      // Unpaired and no pairing requested: nothing to connect to yet.
      mqtt_retry_at = millis() + 1000UL;
      return;
    }
    ok = connectLink();
  } else {
    ok = connectMqttBroker(stat_topic);
  }

  if (!ok) {
    // Use exponential backoff for an unavailable broker or stuck Wi-Fi stack.
    // Repeated blocking connects every 3 seconds consumed worker/loop time
    // and internal RAM in the 2026-07-16 field test: continuous state=-2
    // failures drove the heap minimum down to 33 KB.
    if (mqtt_connect_failures < 255) ++mqtt_connect_failures;
    const uint32_t shift =
        mqtt_connect_failures < 5 ? mqtt_connect_failures : 5;
    mqtt_retry_at = millis() + (3000UL << shift);  // 6s..96s
    Serial.printf("%s: Connection failed, state=%d (retry in %lus)\n",
                  mqtt_client.linkMode() ? "[Link]" : "MQTT",
                  mqtt_client.state(),
                  static_cast<unsigned long>((3000UL << shift) / 1000));
    return;
  }

  mqtt_connect_failures = 0;
  if (mqtt_client.linkMode()) {
    Serial.printf("[Link] Connected to the Bridge%s\n",
                  link_pair_mode_flag ? " in pair mode" : "");
  } else {
    Serial.println("[MQTT] Connected to the broker");
  }
  mqtt_connected_at = millis();
  logNetworkHeap("after-connect");
  finishMqttConnect(stat_topic);
}

// Worker only: connects to the MQTT broker with the last will on stat_topic.
bool HomeTilesNetworkManager::connectMqttBroker(const char* stat_topic) {
  const DeviceConfig& cfg = configManager.getConfig();

  char client_id[CONFIG_MQTT_CLIENT_ID_MAX];
  if (cfg.mqtt_client_id[0]) {
    snprintf(client_id, sizeof(client_id), "%s", cfg.mqtt_client_id);
  } else {
    const unsigned long long mac = static_cast<unsigned long long>(ESP.getEfuseMac() & 0xFFFFFFFFFFFFULL);
    snprintf(client_id, sizeof(client_id), "Tab5_LVGL-%012llX", mac);
  }

  Serial.printf("[MQTT] Connecting to %s:%u as %s\n", cfg.mqtt_host, cfg.mqtt_port, client_id);

  if (cfg.mqtt_user && cfg.mqtt_user[0]) {
    return mqtt_client.mqtt().connect(client_id, cfg.mqtt_user, cfg.mqtt_pass,
                                      stat_topic, 0, true, "0");
  }
  return mqtt_client.mqtt().connect(client_id, nullptr, nullptr,
                                    stat_topic, 0, true, "0");
}

// Worker only: connects to the Bridge in session mode with the pairing key,
// or in pair mode while a pairing is requested (docs-dev/bridge-link.md).
bool HomeTilesNetworkManager::connectLink() {
  LinkCredentials credentials;
  portENTER_CRITICAL(&link_mux_);
  credentials = link_credentials_;
  link_changed_ = false;
  portEXIT_CRITICAL(&link_mux_);
  char did[24];
  buildDeviceId(did, sizeof(did));
  Serial.printf("[Link] Connecting to the Bridge at %s:%u (%s)\n", link_host_,
                static_cast<unsigned>(link_port_),
                credentials.has_key ? "encrypted session" : "pair mode");
  const bool ok = mqtt_client.link().connect(
      did, mqttTopics.deviceBase().c_str(), credentials.has_key ? credentials.key : nullptr,
      credentials.has_key ? credentials.key_id : nullptr);
  link_pair_mode_flag = ok && mqtt_client.link().pairMode();
  // The Bridge has no entry with this key any more (deleted in Home
  // Assistant). After three refusals in a row the loop task starts the panel
  // again like a new one, so Pair sets it up again. One refusal can be the
  // moment between pairing and the new entry.
  if (credentials.has_key && !ok && mqtt_client.link().state() == BridgeLinkClient::kRefused &&
      strcmp(mqtt_client.link().refuseReason(), "unknown") == 0) {
    if (++link_unknown_refusals_ >= 3) {
      link_unknown_refusals_ = 0;
      link_forgotten_flag_ = true;
    }
  } else if (ok) {
    link_unknown_refusals_ = 0;
  }
  ht_crypto::secureZero(&credentials, sizeof(credentials));
  return ok;
}

// Worker only, after init(): the socket and the message callback of the
// active client (MQTT or the link).
void HomeTilesNetworkManager::installMessageCallback() {
  mqtt_client.setClient(net_client);
  mqtt_client.setCallback([this](char* topic, uint8_t* payload, unsigned int length) {
    // Receive growth happens inside readPacket, before the queue validates
    // callback bounds. Publish its actual capacity before copying the data.
    mqtt_buffer_size = mqtt_client.getBufferSize();
    mqtt_receive_buffer_floor = mqtt_client.getReceiveBufferSize();
    if (dropRetainedLocalCameraCommand(mqtt_client, topic)) return;
    mqttCallback(topic, payload, length);
  });
  // Pictures above the normal message size (covers, the screensaver image)
  // come over the link as streams, collected in PSRAM.
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  constexpr size_t kStreamReceiveLimit = 512 * 1024;
#else
  constexpr size_t kStreamReceiveLimit = 256 * 1024;
#endif
  mqtt_client.setStreamReceive(kStreamReceiveLimit,
                               [](const char* topic, uint8_t* data, size_t length, bool) {
                                 mqttStreamCallback(topic, data, length);
                               });
}

// Worker only: moves the client to the link or away from it. Queued messages
// (an unpair, a pairing abort) leave over the old connection first.
void HomeTilesNetworkManager::applyLinkTransport(const LinkTransportRequest& request) {
  if (mqtt_client.connected()) {
    drainOutboundQueues(kMqttOutboundDrainNormal);
    // Leaving the broker for the link: the panel will not announce itself
    // there again, so its retained identity would offer it as a new panel.
    if (request.enable && !mqtt_client.linkMode()) clearMqttLeftovers();
    mqtt_client.disconnect();
  }
  purgeOutboundQueue();
  failPendingStreamPublish("transport change");
  mqtt_post_connect_pending = false;
  mqtt_post_connect_ready_at = 0;
  mqtt_large_until = 0;
  mqtt_connected_flag = false;
  link_pair_mode_flag = false;
  link_changed_ = false;
  link_unknown_refusals_ = 0;
  mqtt_receive_buffer_floor = 0;
  mqtt_retry_at = 0;
  mqtt_connect_failures = 0;
  if (request.enable) {
    memcpy(link_host_, request.host, sizeof(link_host_));
    link_host_[sizeof(link_host_) - 1] = '\0';
    link_port_ = request.port;
    mqtt_client.useLink(true);
    installMessageCallback();
    mqtt_client.setServer(link_host_, link_port_);
    mqtt_enabled = true;
    Serial.printf("[Link] Switched to the direct Bridge link at %s:%u\n", link_host_,
                  static_cast<unsigned>(link_port_));
    return;
  }
  mqtt_client.useLink(false);
  mqtt_enabled = configManager.hasMqttConfig();
  if (mqtt_enabled) {
    const DeviceConfig& cfg = configManager.getConfig();
    installMessageCallback();
    mqtt_client.setServer(cfg.mqtt_host, cfg.mqtt_port);
  }
  Serial.printf("[Link] Direct Bridge link removed%s\n",
                mqtt_enabled ? "; back to MQTT" : "; waiting for Pair");
}

// Worker only, while connected to the MQTT broker. Empty retained messages
// delete the announcement, the connection state and the address; a clean
// DISCONNECT then sends no last will. The Bridge also clears the
// announcement for panels that left without this (reset, new firmware).
void HomeTilesNetworkManager::clearMqttLeftovers() {
  const String announcement = bridgeConfigTopic();
  const char* topics[] = {announcement.c_str(), mqttTopics.topic(TopicKey::STAT_CONN),
                          mqttTopics.topic(TopicKey::STAT_IP)};
  uint8_t cleared = 0;
  for (const char* topic : topics) {
    if (topic && *topic && mqtt_client.publish(topic, "", true)) ++cleared;
  }
  Serial.printf("[Link] Cleared %u retained MQTT messages before leaving the broker\n",
                static_cast<unsigned>(cleared));
}

String HomeTilesNetworkManager::bridgeConfigTopic() const {
  char did[24];
  buildDeviceId(did, sizeof(did));
  String topic = "tab5_lvgl/config/";
  topic += did;
  topic += "/bridge";
  return topic;
}

// Worker only: shared steps after either transport connected.
void HomeTilesNetworkManager::finishMqttConnect(const char* stat_topic) {
  // Publish status and subscribe to reply topics directly. Client access
  // is safe because connectMqtt() runs only on the owning worker.
  mqtt_client.publish(stat_topic, "1", true);
  const char* ip_topic = mqttTopics.topic(TopicKey::STAT_IP);
  if (ip_topic && *ip_topic) {
    mqtt_client.publish(
        ip_topic, networkTransport.localIP().toString().c_str(), true);
  }
  if (!bridge_apply_topic_.isEmpty()) {
    if (mqtt_client.subscribe(bridge_apply_topic_.c_str())) {
      Serial.printf("[%s] Listening for bridge config on %s\n", networkManager.bridgeLogName(),
                    bridge_apply_topic_.c_str());
    } else {
      Serial.printf("[%s] ERROR subscribing to bridge config on %s\n", networkManager.bridgeLogName(),
                    bridge_apply_topic_.c_str());
    }
  }
  if (!history_response_topic_.isEmpty()) {
    mqtt_client.subscribe(history_response_topic_.c_str());
    Serial.printf("[%s] Listening for history responses on %s\n", networkManager.bridgeLogName(), history_response_topic_.c_str());
  }
  if (!energy_response_topic_.isEmpty()) {
    mqtt_client.subscribe(energy_response_topic_.c_str());
    Serial.printf("[%s] Listening for energy responses on %s\n", networkManager.bridgeLogName(), energy_response_topic_.c_str());
  }
  if (!time_response_topic_.isEmpty()) mqtt_client.subscribe(time_response_topic_.c_str());
  if (!bridge_icons_topic_.isEmpty()) {
    mqtt_client.subscribe(bridge_icons_topic_.c_str());
    Serial.printf("[%s] Listening for icon updates on %s\n", networkManager.bridgeLogName(), bridge_icons_topic_.c_str());
  }

  // Discard stale interactive commands after an ordinary disconnect.
  // During targeted DMA recovery, retain accepted requests: they have not
  // reached the broker and can run after reconnection using the reply
  // topics subscribed above.
  if (mqtt_preserve_outbound_on_connect) {
    mqtt_preserve_outbound_on_connect = false;
    Serial.printf("[%s] DMA recovery: pending requests preserved\n", networkManager.bridgeLogName());
  } else {
    purgeOutboundQueue();
  }

  ++g_editable_connection_generation;
  mqtt_connected_flag = true;

  // The loop task starts the application layer via mqttServicePostConnect():
  // subscriptions, discovery, device settings and snapshot code access
  // flash, LVGL and battery I2C, which must not run on the worker. Their
  // publishes/subscribes return here through the outbound queue.
  mqtt_post_connect_ready_at =
      mqtt_connected_at + (mqtt_client.resizableBuffer() ? kMqttPostConnectQuietMs : kLinkPostConnectQuietMs);
  mqtt_post_connect_pending = true;

  // Bridge requests are handled by the background refresh. The retained
  // device announcement is queued later by mqttServicePostConnect(); its
  // large-buffer lane waits until the startup RAM storm has passed.
}

// ========== Single-Owner MQTT: Worker ==========
void HomeTilesNetworkManager::beginMqttWorker() {
  // The worker's core, and the camera's (HomeTiles.ino).
  idle_gives_way::begin(ARDUINO_RUNNING_CORE == 0 ? 1 : 0);
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  Serial.println(
      "[Network] ESP-Hosted SDIO buffers: DMA-capable PSRAM preferred, "
      "internal DMA fallback active");
#endif
  if (!g_mqtt_publish_queue) {
    g_mqtt_publish_queue =
        xQueueCreate(kMqttPublishQueueDepth, sizeof(MqttOutboundCmd*));
    if (!g_mqtt_publish_queue) {
      Serial.printf("[%s] Could not create outbound publish queue\n", networkManager.bridgeLogName());
    }
  }
  if (!g_mqtt_large_publish_queue) {
    g_mqtt_large_publish_queue =
        xQueueCreate(kMqttLargePublishQueueDepth, sizeof(MqttOutboundCmd*));
    if (!g_mqtt_large_publish_queue) {
      Serial.println(
          "[MQTT] Could not create outbound large-publish queue");
    }
  }
  if (!g_mqtt_control_queue) {
    g_mqtt_control_queue =
        xQueueCreate(kMqttControlQueueDepth, sizeof(MqttOutboundCmd*));
    if (!g_mqtt_control_queue) {
      Serial.printf("[%s] Could not create outbound control queue\n", networkManager.bridgeLogName());
    }
  }
  if (!g_stream_done) {
    g_stream_done = xSemaphoreCreateBinary();
    if (!g_stream_done) {
      Serial.printf("[%s] Could not create stream-publish semaphore\n", networkManager.bridgeLogName());
    }
  }
  initMqttDmaReserve();
}

size_t HomeTilesNetworkManager::mqttDmaReserveBytes() const {
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  return g_mqtt_dma_reserve_held ? kMqttDmaReserveBytes : 0;
#else
  return 0;
#endif
}

// Worker task body: the only post-init owner of mqtt_client.
void HomeTilesNetworkManager::serviceMqttWorker() {
  idle_gives_way::rest();

  // A waiting stream must never outlive the connection it was meant for.
  if (g_stream_state.load() == kStreamPending &&
      (mqtt_reconfig_requested || mqtt_transport_recovery_requested ||
       !mqtt_enabled || mqtt_ota_prep_requested || mqtt_disconnect_requested ||
       mqtt_suspended || !networkTransport.isConnected() ||
       !mqtt_client.connected())) {
    failPendingStreamPublish("MQTT unavailable");
  }

  // Handle reconfiguration before the mqtt_enabled gate because it updates
  // that flag live: initial Admin configuration, a cleared host or a new
  // host. Other requests stay behind the gate because they apply only to
  // a previously enabled MQTT configuration.
  if (mqtt_reconfig_requested) {
    mqtt_reconfig_requested = false;
    if (mqtt_client.connected()) {
      const char* stat_topic = mqttTopics.topic(TopicKey::STAT_CONN);
      if (stat_topic && *stat_topic) {
        // Publish a clean "0" before disconnecting. PubSubClient sends a normal
        // MQTT DISCONNECT, which does not trigger the last will; without this
        // status update the Bridge would keep showing the device as connected.
        mqtt_client.publish(stat_topic, "0", true);
      }
      mqtt_client.disconnect();
      Serial.printf("[%s] Disconnect for reconfiguration\n", networkManager.bridgeLogName());
    }
    purgeOutboundQueue();
    mqtt_post_connect_pending = false;
    mqtt_post_connect_ready_at = 0;
    mqtt_large_until = 0;
    if (mqtt_buffer_size > mqttNormalBufferSize()) {
      setMqttBufferSize(mqttNormalBufferSize(), "reconfig");
    }
    mqtt_connected_flag = false;

    // With a direct link, MQTT settings saved in Web Admin are kept but not
    // used; the link only reconnects.
    mqtt_enabled = mqtt_client.linkMode() || configManager.hasMqttConfig();
    if (mqtt_enabled) {
      const DeviceConfig& cfg = configManager.getConfig();
      mqtt_client.setClient(net_client);
      if (mqtt_client.linkMode()) {
        mqtt_client.setServer(link_host_, link_port_);
      } else {
        mqtt_client.setServer(cfg.mqtt_host, cfg.mqtt_port);
      }
      installMessageCallback();
      mqtt_retry_at = 0;  // Connect immediately on the next iteration.
      mqtt_connect_failures = 0;  // Fresh transport, fresh backoff.
      Serial.printf("[%s] Reconfigure: new settings applied\n", networkManager.bridgeLogName());
    } else {
      Serial.printf("[%s] Reconfigure: no host configured, remaining disconnected\n", networkManager.bridgeLogName());
    }
    return;
  }

  if (mqtt_transport_recovery_requested) return;

  // The panel was set up for the direct link or left it (switchToLink(),
  // leaveLink()); handled before the gate because it changes mqtt_enabled.
  {
    LinkTransportRequest request;
    portENTER_CRITICAL(&link_mux_);
    request = link_request_;
    link_request_.pending = false;
    portEXIT_CRITICAL(&link_mux_);
    if (request.pending) {
      applyLinkTransport(request);
      return;
    }
  }

  if (!mqtt_enabled) return;

  // The pairing changed (paired, unpaired, or a pairing was requested or
  // ended): leave the current link session and connect again right away.
  if (link_changed_ && mqtt_client.linkMode()) {
    link_changed_ = false;
    if (mqtt_client.connected()) {
      // Send what is already queued first: an unpair or a pairing abort
      // must still reach the Bridge over the old session.
      drainOutboundQueues(kMqttOutboundDrainNormal);
      mqtt_client.disconnect();
      Serial.println("[Link] Reconnecting for the new pairing state");
    }
    purgeOutboundQueue();
    mqtt_post_connect_pending = false;
    mqtt_post_connect_ready_at = 0;
    mqtt_connected_flag = false;
    link_pair_mode_flag = false;
    mqtt_retry_at = 0;
    mqtt_connect_failures = 0;
    return;
  }

  // Process request flags even while suspended so restoreMqttBufferNormal()
  // can wake the worker after an aborted OTA.
  if (mqtt_ota_prep_requested) {
    mqtt_large_until = 0;
    if (mqtt_client.connected()) {
      mqtt_client.disconnect();
      Serial.printf("[OTA] %s disconnected for OTA\n", networkManager.bridgeLogName());
    }
    setMqttBufferSize(kMqttBufferOta, "ota");
    // This reserve protects MQTT publishes only. While OTA suspends the
    // worker, release the contiguous 12 KB for ESP-Hosted/HTTP RX. Normal
    // restoration allocates it again automatically.
    releaseMqttDmaReserve("ota");
    mqtt_connected_flag = false;
    mqtt_suspended = true;  // Do not reconnect or pump loop() during OTA.
    mqtt_ota_prep_requested = false;
    return;
  }
  if (mqtt_restore_normal_requested) {
    mqtt_restore_normal_requested = false;
    mqtt_large_until = 0;
    setMqttBufferSize(mqttNormalBufferSize(), "normal");
    mqtt_suspended = false;  // Resume after aborted OTA.
    return;
  }
  if (mqtt_disconnect_requested) {
    if (mqtt_client.connected()) {
      mqtt_client.disconnect();
      Serial.printf("[%s] Disconnect requested (hotspot mode)\n", networkManager.bridgeLogName());
    }
    purgeOutboundQueue();
    mqtt_post_connect_pending = false;
    mqtt_post_connect_ready_at = 0;
    mqtt_large_until = 0;
    if (mqtt_buffer_size > mqttNormalBufferSize()) {
      setMqttBufferSize(mqttNormalBufferSize(), "disconnect");
    }
    mqtt_connected_flag = false;
    mqtt_disconnect_requested = false;
    return;
  }
  if (mqtt_suspended) return;

  if (!networkTransport.isConnected()) {
    if (mqtt_connected_flag) mqtt_connected_flag = false;
    mqtt_post_connect_pending = false;
    mqtt_post_connect_ready_at = 0;
    return;
  }

  const uint32_t now_ms = millis();
  const uint32_t hold_until = mqtt_reconnect_hold_until;
  if (hold_until != 0 && (int32_t)(now_ms - hold_until) < 0) {
    if (mqtt_client.connected()) {
      mqtt_client.disconnect();
      Serial.printf("[%s] Disconnect during reconnect quiet period\n", networkManager.bridgeLogName());
    }
    if (mqtt_connected_flag) mqtt_connected_flag = false;
    mqtt_post_connect_pending = false;
    mqtt_post_connect_ready_at = 0;
    return;
  }
  if (hold_until != 0) {
    mqtt_reconnect_hold_until = 0;
  }

  serviceBufferHousekeeping(now_ms);

  if (!mqtt_client.connected()) {
    link_pair_mode_flag = false;
    if (mqtt_connected_flag) {
      mqtt_connected_flag = false;
      Serial.printf("[%s] Connection lost\n", networkManager.bridgeLogName());
    }
    if ((int32_t)(now_ms - mqtt_retry_at) >= 0) {
      connectMqtt();
    }
    return;
  }

  // Drain outgoing commands before pumping the socket. Large-buffer requests
  // travel with the publish command and become active immediately before
  // its transmission.
  const bool startup_storm =
      mqtt_connected_at != 0 && (uint32_t)(now_ms - mqtt_connected_at) < kMqttStormWindowMs;
  drainOutboundQueues(startup_storm ? kMqttOutboundDrainStorm
                                    : kMqttOutboundDrainNormal);
  // No-op unless a camera profile submitted a stream. A failed stream closes
  // the connection; loop() below then reports it like any other loss.
  serviceStreamPublish(now_ms);
  mqtt_client.loop();
  mqtt_buffer_size = mqtt_client.getBufferSize();
  mqtt_receive_buffer_floor = mqtt_client.getReceiveBufferSize();
  if (!mqtt_client.connected()) {
    Serial.printf("[%s] Connection lost in loop, state=%d\n", networkManager.bridgeLogName(),
                  mqtt_client.state());
    mqtt_connected_flag = false;
    link_pair_mode_flag = false;
  }
}

void HomeTilesNetworkManager::drainOutboundQueues(uint8_t max_commands) {
  if (max_commands == 0) return;

  const uint32_t now_ms = millis();
  size_t dma_largest = static_cast<size_t>(-1);
  bool control_quiet = false;
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  if (networkTransport.isSdioWifiActive()) {
    control_quiet =
        g_mqtt_sdio_control_quiet_until != 0 &&
        static_cast<int32_t>(now_ms - g_mqtt_sdio_control_quiet_until) < 0;
    if (!control_quiet) g_mqtt_sdio_control_quiet_until = 0;
    // Release the reserve under acute pressure even without a waiting large
    // request, giving the currently active SDIO RX path headroom within
    // kMqttDmaPassCheckIntervalMs.
    dma_largest = serviceMqttDmaHeadroomPerPass(now_ms);
  }
#endif

  auto log_dma_wait = [&](const char* lane, size_t largest) {
#if defined(CONFIG_IDF_TARGET_ESP32P4)
    if ((uint32_t)(now_ms - g_mqtt_last_tx_guard_log_ms) >= 2000) {
      g_mqtt_last_tx_guard_log_ms = now_ms;
      Serial.printf("[%s] %s waiting: DMA largest only %u KB\n", networkManager.bridgeLogName(),
                    lane,
                    static_cast<unsigned>(largest / 1024));
    }
#else
    (void)lane;
    (void)largest;
#endif
  };

  // Control commands retain priority and P4 sends them individually with
  // spacing. Publishes in their separate queue can continue during that
  // guard interval.
  MqttOutboundCmd* cmd = nullptr;
  const bool control_waiting =
      g_mqtt_control_queue &&
      xQueuePeek(g_mqtt_control_queue, &cmd, 0) == pdTRUE;
  if (control_waiting && !control_quiet) {
    if (xQueueReceive(g_mqtt_control_queue, &cmd, 0) == pdTRUE) {
      bool ok = false;
      const char* verb = "control";
      if (cmd) {
        if (cmd->kind == MqttCmdKind::SUBSCRIBE) {
          verb = "subscribe";
          ok = mqtt_client.subscribe(cmd->topic);
        } else if (cmd->kind == MqttCmdKind::UNSUBSCRIBE) {
          verb = "unsubscribe";
          ok = mqtt_client.unsubscribe(cmd->topic);
        }
        if (!ok) {
          Serial.printf("[%s] Worker: %s '%s' failed\n", networkManager.bridgeLogName(),
                        verb, cmd->topic);
        }
        heap_caps_free(cmd);
      }
#if defined(CONFIG_IDF_TARGET_ESP32P4)
      if (networkTransport.isSdioWifiActive()) {
        g_mqtt_sdio_control_quiet_until =
            millis() + (mqtt_client.resizableBuffer() ? kMqttSdioControlQuietMs : kLinkSdioControlQuietMs);
      }
#endif
      return;
    }
  }

  // After subscribe/unsubscribe, send at most one publish before calling
  // mqtt_client.loop() to receive an immediate retained response. Keep the
  // SDIO protection without stopping all publishes for the full 50 ms.
  const uint8_t publish_limit = control_quiet ? 1 : max_commands;
  const bool startup_storm =
      mqtt_connected_at != 0 &&
      (uint32_t)(millis() - mqtt_connected_at) < kMqttStormWindowMs;
  MqttOutboundCmd* large_peek = nullptr;
  static uint32_t link_request_ms = 0;
  const auto may_go_now = [&](const MqttOutboundCmd* waiting) {
    return !startup_storm ||
           (waiting && !mqtt_client.resizableBuffer() && asksForGraph(waiting->topic) &&
            static_cast<uint32_t>(now_ms - link_request_ms) >= kLinkRequestGapMs);
  };
  const bool large_waiting =
      g_mqtt_large_publish_queue &&
      xQueuePeek(g_mqtt_large_publish_queue, &large_peek, 0) == pdTRUE &&
      may_go_now(large_peek);
  // Outside the startup burst, reserve one slot for large requests in a
  // normal 12-command drain. Continuous small status publishes must not
  // starve history, energy or Bridge requests.
  const uint8_t normal_limit =
      large_waiting && publish_limit > 1 ? publish_limit - 1 : publish_limit;
  uint32_t drained = 0;
  if (g_mqtt_publish_queue) {
    while (drained < normal_limit &&
           xQueueReceive(g_mqtt_publish_queue, &cmd, 0) == pdTRUE) {
      if (!cmd) continue;

      const size_t topic_length = strlen(cmd->topic);
      if (topic_length >= 11 && strcmp(cmd->topic + topic_length - 11, "/cmnd/value") == 0 &&
          cmd->editable_connection_generation != g_editable_connection_generation.load()) {
        heap_caps_free(cmd);
        ++drained;
        continue;
      }

      // Small interactive publishes need no 32 KB receive buffer and remain
      // sendable with fragmented DMA RAM. Waiting history, energy or Bridge
      // requests must never block this queue.
      const bool ok = mqtt_client.publish(
          cmd->topic, cmd->payload, cmd->payload_len, cmd->retain);
      if (!ok) {
        Serial.printf("[%s] Worker: publish '%s' failed\n", networkManager.bridgeLogName(), cmd->topic);
      }
      heap_caps_free(cmd);

      // Large publish bursts must also give the idle task time to run.
      if ((++drained & 0x07) == 0) vTaskDelay(1);
    }
  }

  if (!large_waiting || drained >= publish_limit) {
    g_mqtt_dma_low_since = 0;
    return;
  }

  // Send large-response requests only after the retained-message burst (the
  // link's requests for graphs excepted, one per pass).
  // They wait in their own queue while normal interactive commands continue.
  while (drained < publish_limit &&
         xQueuePeek(g_mqtt_large_publish_queue, &cmd, 0) == pdTRUE &&
         may_go_now(cmd)) {
#if defined(CONFIG_IDF_TARGET_ESP32P4)
    // Check DMA headroom before enlarging the receive buffer. Insufficient
    // reserve stops only large requests; the normal queue has already been
    // serviced above and remains responsive.
    if (networkTransport.isSdioWifiActive()) {
      dma_largest = serviceMqttDmaHeadroom(now_ms);
      if (dma_largest < kMqttMinDmaLargestBeforeTx) {
        log_dma_wait("Large-Publish", dma_largest);
        if (g_mqtt_dma_low_since == 0) {
          g_mqtt_dma_low_since = now_ms;
        }
        const bool recovery_allowed =
            g_mqtt_dma_recovery_cooldown_until == 0 ||
            static_cast<int32_t>(
                now_ms - g_mqtt_dma_recovery_cooldown_until) >= 0;
        if (recovery_allowed &&
            (uint32_t)(now_ms - g_mqtt_dma_low_since) >=
                kMqttDmaRecoveryWaitMs) {
          // Never tear down ESP-Hosted while the camera task owns an active
          // HTTP socket. The teardown invalidates that socket underneath the
          // other core and caused an instruction-access panic. The camera
          // path has its own DMA guard and will close first if memory remains
          // scarce; normal MQTT publishes continue through their own lane.
          if (camera_stream_is_active()) {
            log_dma_wait("Recovery waiting for camera to stop", dma_largest);
            return;
          }
          // The built-in camera upload owns a socket on the same transport,
          // but unlike the display stream it never ends on low DMA by itself
          // while the Bridge keeps sending keepalives. Stop it explicitly and
          // wait until its sender has closed the socket.
          if (local_camera::streamActive()) {
            if (local_camera::stopStreamForTransportRecovery()) {
              Serial.printf(
                  "[MQTT] DMA starvation for %u ms: stopping the camera upload before recovery\n",
                  static_cast<unsigned>(now_ms - g_mqtt_dma_low_since));
            }
            log_dma_wait("Recovery waiting for camera upload to stop", dma_largest);
            return;
          }
          Serial.printf(
              "[MQTT] DMA starvation for %u ms: Wi-Fi/SDIO recovery\n",
              static_cast<unsigned>(now_ms - g_mqtt_dma_low_since));
          // Preserve single ownership: the worker closes its own client before
          // the loop task may tear down the driver.
          if (mqtt_client.connected()) mqtt_client.disconnect();
          mqtt_connected_flag = false;
          mqtt_post_connect_pending = false;
          mqtt_post_connect_ready_at = 0;
          mqtt_large_until = 0;
          mqtt_preserve_outbound_on_connect = true;
          g_mqtt_dma_low_since = 0;
          g_mqtt_dma_recovery_cooldown_until =
              now_ms + kMqttDmaRecoveryCooldownMs;
          mqtt_transport_recovery_requested = true;
        }
        return;
      }
    }
#endif
    g_mqtt_dma_low_since = 0;

    cmd = nullptr;
    if (xQueueReceive(g_mqtt_large_publish_queue, &cmd, 0) != pdTRUE) return;
    if (!cmd) continue;

    // Grow the buffer only now, when DMA reserve is sufficient and the
    // command is about to be sent.
    if (mqtt_buffer_size < kMqttBufferLarge &&
        !setMqttBufferSize(kMqttBufferLarge, "queued-publish")) {
      ++g_mqtt_outbound_dropped;
      Serial.printf(
          "[MQTT] Large publish dropped: buffer unavailable (#%u)\n",
          static_cast<unsigned>(g_mqtt_outbound_dropped));
      heap_caps_free(cmd);
      return;
    }

    link_request_ms = now_ms;
    mqtt_large_until = millis() + cmd->large_buffer_hold_ms;
    const bool ok = mqtt_client.publish(
        cmd->topic, cmd->payload, cmd->payload_len, cmd->retain);
    if (!ok) {
      Serial.printf("[%s] Worker: publish '%s' failed\n", networkManager.bridgeLogName(), cmd->topic);
    }
    heap_caps_free(cmd);

    if ((++drained & 0x07) == 0) vTaskDelay(1);
  }
}

// Keep the former update() receive-buffer grow/shrink policy on the
// worker because setBufferSize() accesses the client.
void HomeTilesNetworkManager::serviceBufferHousekeeping(uint32_t now_ms) {
  // The direct link's buffer is fixed: every resize attempt would only log
  // "65535 -> 65535" again on each worker pass.
  if (!mqtt_client.resizableBuffer()) return;
  const uint32_t large_until = mqtt_large_until;
  if (large_until == 0) {
    // Without an active large-response window, match the normal buffer to
    // the media configuration: adding/removing media tiles selects 24 KB
    // or the base size. Leave the 1 KB OTA buffer alone. Growth waits for
    // the startup burst to finish; shrinking is safe immediately.
    const uint16_t normal_size = mqttNormalBufferSize();
    if (mqtt_buffer_size != 0 && mqtt_buffer_size != kMqttBufferOta &&
        mqtt_buffer_size != normal_size &&
        (mqtt_buffer_size > normal_size ||
         mqtt_connected_at == 0 ||
         (uint32_t)(now_ms - mqtt_connected_at) >= kMqttStormWindowMs)) {
      setMqttBufferSize(normal_size, "media-config");
    }
    return;
  }
  if ((int32_t)(now_ms - large_until) >= 0) {
    mqtt_large_until = 0;
    setMqttBufferSize(mqttNormalBufferSize(), "normal");
  } else if (mqtt_buffer_size < kMqttBufferLarge &&
             (mqtt_connected_at == 0 ||
              (uint32_t)(now_ms - mqtt_connected_at) >= kMqttStormWindowMs)) {
    // Grow immediately outside the startup burst. Otherwise defer growth
    // until the window ends, as the former update() "large-deferred" path did.
    setMqttBufferSize(kMqttBufferLarge, "large");
  }
}

// No subscribe/unsubscribe waits for the worker: every subscription queued so
// far has been sent. The worker sends a dequeued subscription before it takes
// any later publish, so a publish queued now goes out after them.
bool HomeTilesNetworkManager::mqttControlIdle() const {
  return !g_mqtt_control_queue || uxQueueMessagesWaiting(g_mqtt_control_queue) == 0;
}

// ========== Single-owner MQTT: API for other tasks ==========
bool HomeTilesNetworkManager::mqttEnqueuePublish(const char* topic, const char* payload, bool retain) {
  const size_t len = payload ? strlen(payload) : 0;
  return enqueueOutboundCmd(MqttCmdKind::PUBLISH, topic,
                            reinterpret_cast<const uint8_t*>(payload), len, retain);
}

bool HomeTilesNetworkManager::mqttEnqueuePublish(const char* topic, const uint8_t* payload,
                                            size_t length, bool retain) {
  return enqueueOutboundCmd(MqttCmdKind::PUBLISH, topic, payload, length, retain);
}

bool HomeTilesNetworkManager::mqttEnqueuePublishPriority(const char* topic,
                                                    const char* payload,
                                                    bool retain) {
  const size_t len = payload ? strlen(payload) : 0;
  return enqueueOutboundCmd(MqttCmdKind::PUBLISH, topic,
                            reinterpret_cast<const uint8_t*>(payload), len,
                            retain, true);
}

bool HomeTilesNetworkManager::mqttEnqueuePublishWithLargeBuffer(
    const char* topic,
    const char* payload,
    bool retain,
    uint32_t hold_ms,
    bool priority) {
  const size_t len = payload ? strlen(payload) : 0;
  if (hold_ms == 0) hold_ms = 15000;
  return enqueueOutboundCmd(MqttCmdKind::PUBLISH, topic,
                            reinterpret_cast<const uint8_t*>(payload), len,
                            retain, priority, hold_ms);
}

bool HomeTilesNetworkManager::mqttEnqueueSubscribe(const char* topic) {
  return enqueueOutboundCmd(MqttCmdKind::SUBSCRIBE, topic, nullptr, 0, false);
}

bool HomeTilesNetworkManager::mqttEnqueueUnsubscribe(const char* topic) {
  return enqueueOutboundCmd(MqttCmdKind::UNSUBSCRIBE, topic, nullptr, 0, false);
}

bool HomeTilesNetworkManager::mqttStreamPublishSubmit(const char* topic,
                                                      const uint8_t* data,
                                                      size_t length,
                                                      uint32_t start_deadline_ms) {
  if (!g_stream_done || !topic || !*topic || !data || length == 0 ||
      !mqtt_connected_flag) {
    return false;
  }
  const size_t topic_length = strlen(topic);
  if (topic_length >= kStreamTopicCapacity) return false;
  uint8_t expected = kStreamIdle;
  if (!g_stream_state.compare_exchange_strong(expected, kStreamClaimed)) {
    return false;
  }
  memcpy(g_stream_topic, topic, topic_length + 1);
  g_stream_data = data;
  g_stream_length = length;
  g_stream_submitted_ms = millis();
  g_stream_start_deadline_ms = start_deadline_ms;
  xSemaphoreTake(g_stream_done, 0);  // Drop a stale completion signal.
  g_stream_state.store(kStreamPending);
  return true;
}

HomeTilesNetworkManager::StreamPublishResult
HomeTilesNetworkManager::mqttStreamPublishWait(uint32_t timeout_ms,
                                               bool withdraw_pending) {
  if (!g_stream_done) return StreamPublishResult::Failed;
  xSemaphoreTake(g_stream_done, pdMS_TO_TICKS(timeout_ms));
  for (;;) {
    uint8_t state = g_stream_state.load();
    if (state == kStreamSent || state == kStreamFailed) {
      g_stream_data = nullptr;
      g_stream_length = 0;
      g_stream_state.store(kStreamIdle);
      return state == kStreamSent ? StreamPublishResult::Sent
                                  : StreamPublishResult::Failed;
    }
    if (state == kStreamPending) {
      if (!withdraw_pending) return StreamPublishResult::Pending;
      // Not started in time: withdraw it so the caller may reuse the buffer.
      if (g_stream_state.compare_exchange_strong(state, kStreamIdle)) {
        g_stream_data = nullptr;
        g_stream_length = 0;
        return StreamPublishResult::Failed;
      }
      continue;  // The worker just took or finished it; evaluate again.
    }
    if (state == kStreamActive) return StreamPublishResult::Pending;
    return StreamPublishResult::Failed;  // Idle/Claimed: nothing submitted.
  }
}

bool HomeTilesNetworkManager::mqttStreamPublishCancel() {
  // Only a stream that has not started can be withdrawn. An Active stream is
  // already on the wire and cannot be cut short without closing the
  // connection, so the caller keeps waiting for it.
  uint8_t expected = kStreamPending;
  if (!g_stream_state.compare_exchange_strong(expected, kStreamIdle)) {
    return false;
  }
  g_stream_data = nullptr;
  g_stream_length = 0;
  return true;
}

void HomeTilesNetworkManager::failPendingStreamPublish(const char* reason) {
  uint8_t expected = kStreamPending;
  if (!g_stream_state.compare_exchange_strong(expected, kStreamFailed)) return;
  ++g_stream_failed_count;
  if (g_stream_done) xSemaphoreGive(g_stream_done);
  const uint32_t now_ms = millis();
  if (streamLogDue(now_ms)) {
    Serial.printf("[%s] Stream publish failed: %s (sent=%u failed=%u)\n", networkManager.bridgeLogName(),
                  reason ? reason : "?",
                  static_cast<unsigned>(g_stream_sent_count),
                  static_cast<unsigned>(g_stream_failed_count));
  }
}

// Worker only. Writes the whole payload in bounded chunks and yields between
// them; a partially written packet cannot be resynchronized, so any short
// write or a stalled upload closes the connection.
void HomeTilesNetworkManager::serviceStreamPublish(uint32_t now_ms) {
  if (g_stream_state.load() != kStreamPending) return;
  const bool past_deadline =
      g_stream_start_deadline_ms != 0 &&
      static_cast<int32_t>(now_ms - g_stream_start_deadline_ms) >= 0;
  if (past_deadline ||
      static_cast<uint32_t>(now_ms - g_stream_submitted_ms) >= kStreamStartTimeoutMs) {
    failPendingStreamPublish(past_deadline ? "request deadline" : "start timeout");
    return;
  }
  // Like the large-publish queue, stay behind the retained startup burst.
  if (mqtt_connected_at != 0 &&
      static_cast<uint32_t>(now_ms - mqtt_connected_at) < kMqttStormWindowMs) {
    return;
  }
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  if (networkTransport.isSdioWifiActive()) {
    // A subscribe/unsubscribe was just sent: let mqtt_client.loop() receive
    // its retained response before a long write occupies the worker.
    if (g_mqtt_sdio_control_quiet_until != 0 &&
        static_cast<int32_t>(now_ms - g_mqtt_sdio_control_quiet_until) < 0) {
      return;
    }
    if (serviceMqttDmaHeadroom(now_ms) < kMqttMinDmaLargestBeforeTx) return;
  }
#endif
  uint8_t expected = kStreamPending;
  if (!g_stream_state.compare_exchange_strong(expected, kStreamActive)) return;

  const uint32_t started_ms = millis();
  const uint8_t* data = g_stream_data;
  const size_t length = g_stream_length;
  bool ok = mqtt_client.beginPublish(
      g_stream_topic, static_cast<unsigned int>(length), false);
  const bool began = ok;
  const char* failure = began ? "short write" : "begin";
  size_t offset = 0;
  uint32_t chunks = 0;
  uint32_t progress_ms = started_ms;
  while (ok && offset < length) {
#if defined(CONFIG_IDF_TARGET_ESP32P4)
    // Re-check the DMA headroom at each 8 KiB boundary and wait for it in
    // short slices, but never longer than the no-progress limit.
    if (offset != 0 && (offset % kStreamHeadroomCheckBytes) == 0 &&
        networkTransport.isSdioWifiActive()) {
      while (serviceMqttDmaHeadroom(millis()) < kMqttMinDmaLargestBeforeTx) {
        if (static_cast<uint32_t>(millis() - progress_ms) >= kStreamStallLimitMs) {
          ok = false;
          failure = "DMA headroom stall";
          break;
        }
        vTaskDelay(pdMS_TO_TICKS(kStreamHeadroomSliceMs));
      }
      if (!ok) break;
    }
#endif
    const size_t chunk =
        length - offset < kStreamChunkBytes ? length - offset : kStreamChunkBytes;
    const size_t written = mqtt_client.write(data + offset, chunk);
    if (written != chunk) {
      ok = false;
      break;
    }
    offset += written;
    progress_ms = millis();
    if ((++chunks & 0x03U) == 0U) vTaskDelay(1);
  }
  if (ok) {
    mqtt_client.endPublish();
  } else if (began || mqtt_client.connected()) {
    // The broker would read the rest of the stream as a corrupt packet.
    mqtt_client.disconnect();
    mqtt_connected_flag = false;
  }

  if (ok) {
    ++g_stream_sent_count;
  } else {
    ++g_stream_failed_count;
  }
  const uint32_t finished_ms = millis();
  if (!ok || streamLogDue(finished_ms)) {
    Serial.printf(
        "[MQTT] Stream publish %s%s: %u/%u bytes in %u ms (sent=%u failed=%u)\n",
        ok ? "sent" : "FAILED, connection closed after ", ok ? "" : failure,
        static_cast<unsigned>(offset), static_cast<unsigned>(length),
        static_cast<unsigned>(finished_ms - started_ms),
        static_cast<unsigned>(g_stream_sent_count),
        static_cast<unsigned>(g_stream_failed_count));
  }
  g_stream_state.store(ok ? kStreamSent : kStreamFailed);
  if (g_stream_done) xSemaphoreGive(g_stream_done);
}

bool HomeTilesNetworkManager::consumeMqttPostConnectPending() {
  if (!mqtt_post_connect_pending) return false;
  if (!mqtt_connected_flag) {
    mqtt_post_connect_pending = false;
    mqtt_post_connect_ready_at = 0;
    return false;
  }
  const uint32_t ready_at = mqtt_post_connect_ready_at;
  if (ready_at != 0 && (int32_t)(millis() - ready_at) < 0) {
    return false;
  }
  mqtt_post_connect_pending = false;  // The loop task is the only consumer.
  mqtt_post_connect_ready_at = 0;
  return true;
}

void HomeTilesNetworkManager::disconnectMqtt() {
  if (!mqtt_enabled) return;
  mqtt_disconnect_requested = true;
  // The worker checks this flag about every 2 ms. Hotspot entry is rare
  // and can tolerate a short bounded wait.
  for (int i = 0; i < 100 && mqtt_disconnect_requested; ++i) {
    delay(5);
  }
  if (mqtt_disconnect_requested) {
    Serial.printf("[%s] WARNING: Worker did not acknowledge disconnect request\n", networkManager.bridgeLogName());
  }
}

void HomeTilesNetworkManager::requestMqttReconfigure() {
  // Do not copy disconnectMqtt()'s "if (!mqtt_enabled) return;" gate.
  // The worker must determine mqtt_enabled here, including the first
  // MQTT configuration when it was previously false.
  mqtt_reconfig_requested = true;
  for (int i = 0; i < 100 && mqtt_reconfig_requested; ++i) {
    delay(5);
  }
  if (mqtt_reconfig_requested) {
    Serial.printf("[%s] WARNING: Worker did not acknowledge reconfigure request\n", networkManager.bridgeLogName());
  }
}

void HomeTilesNetworkManager::prepareMqttForOta() {
  // Release the camera pipeline first; a snapshot upload in progress can still
  // finish or fail while MQTT is up.
  local_camera::shutdown("ota");
  speaker::shutdown("ota");
  if (!mqtt_enabled) return;
  mqtt_ota_prep_requested = true;
  for (int i = 0; i < 100 && mqtt_ota_prep_requested; ++i) {
    delay(5);
  }
  if (mqtt_ota_prep_requested) {
    Serial.println("[OTA] WARNING: Network worker did not acknowledge OTA preparation");
  }
}

void HomeTilesNetworkManager::deferMqttReconnect(uint32_t hold_ms) {
  if (!mqtt_enabled) return;
  if (hold_ms == 0) hold_ms = 6000;
  mqtt_reconnect_hold_until = millis() + hold_ms;
  mqtt_post_connect_pending = false;
  mqtt_post_connect_ready_at = 0;
  mqtt_large_until = 0;
  purgeOutboundQueue();
  Serial.printf("[%s] Reconnect paused for %u ms\n", networkManager.bridgeLogName(),
                static_cast<unsigned>(hold_ms));
}

// ========== MQTT status ==========
uint16_t HomeTilesNetworkManager::mqttNormalBufferSize() const {
  const uint16_t configured = mqtt_media_buffer_needed ? kMqttBufferMedia : kMqttBufferNormal;
  // Avoid reallocating for every repeated retained state larger than the base
  // buffer. The vendored parser caps this high-water mark at 65,535 bytes.
  return mqtt_receive_buffer_floor > configured ? mqtt_receive_buffer_floor : configured;
}

bool HomeTilesNetworkManager::setMqttBufferSize(uint16_t size, const char* reason) {
  if (size == 0) return false;
  const uint16_t before = mqtt_client.getBufferSize();
  if (before == size || !mqtt_client.resizableBuffer()) {
    mqtt_buffer_size = before;
    return true;
  }

  if (!mqtt_client.setBufferSize(size)) {
    Serial.printf("[%s] Buffer resize failed: %u -> %u bytes (%s)\n", networkManager.bridgeLogName(),
                  static_cast<unsigned>(before),
                  static_cast<unsigned>(size),
                  reason ? reason : "?");
    return false;
  }

  mqtt_buffer_size = mqtt_client.getBufferSize();
  Serial.printf("[%s] Buffer: %u -> %u bytes (%s, %s)\n", networkManager.bridgeLogName(),
                static_cast<unsigned>(before),
                static_cast<unsigned>(mqtt_buffer_size),
                reason ? reason : "?",
                mqtt_client.bufferInExternalRam() ? "PSRAM" : "internal");
  return true;
}

void HomeTilesNetworkManager::restoreMqttBufferNormal() {
  // Request a worker action instead of touching the client directly. The
  // worker restores the buffer and clears any OTA suspension; the caller
  // is restoreDisplayAfterOtaFailure().
  mqtt_restore_normal_requested = true;
}

// ========== Network status ==========
bool HomeTilesNetworkManager::isNetworkConnected() const {
  return networkTransport.isConnected();
}

bool HomeTilesNetworkManager::isWifiConnected() const {
  return networkTransport.isWifiConnected();
}

// ========== Send telemetry ==========
void HomeTilesNetworkManager::publishTelemetry() {
  if (!isMqttConnected()) return;

  uint32_t now = millis();
  if (now - last_telemetry > 30000UL) {  // 30 seconds
    last_telemetry = now;
    char buf[16];
    snprintf(buf, sizeof(buf), "%lu", (unsigned long)(now / 1000UL));
    const char* tele_topic = mqttTopics.topic(TopicKey::TELE_UP);
    if (tele_topic && *tele_topic) {
      mqttEnqueuePublish(tele_topic, buf, true);
    }
    mqttPublishHomeSnapshot();
  }
}

void HomeTilesNetworkManager::publishBridgeConfig() {
  if (!isMqttConnected()) return;
  if (!configManager.isConfigured()) return;

  const DeviceConfig& cfg = configManager.getConfig();
  char did[24];
  buildDeviceId(did, sizeof(did));
  String payload = haBridgeConfig.buildJsonPayload(did, cfg.mqtt_base_topic, cfg.ha_prefix);
  if (payload.isEmpty()) return;

  const String topic = bridgeConfigTopic();
  // With a Bridge pairing code the announcement carries a signature, so a
  // paired Bridge ignores forged announcements for this panel.
  char* signed_payload =
      command_channel::signAnnouncement(topic.c_str(), payload.c_str(), payload.length());
  const bool is_signed = signed_payload != nullptr;
  const char* publish_payload = is_signed ? signed_payload : payload.c_str();
  const size_t packet_estimate = strlen(publish_payload) + topic.length() + 16;
  if (packet_estimate > kMqttBufferLarge) {
    Serial.printf("[Network] Bridge config too large for the send buffer: %u > %u bytes\n",
                  static_cast<unsigned>(packet_estimate),
                  static_cast<unsigned>(kMqttBufferLarge));
  }
  mqttEnqueuePublishWithLargeBuffer(
      topic.c_str(), publish_payload, true, 15000);
  if (signed_payload) heap_caps_free(signed_payload);
  Serial.printf("[Network] Home Assistant Bridge configuration published%s\n",
                is_signed ? " (signed)" : "");
}

const char* HomeTilesNetworkManager::getBridgeApplyTopic() const {
  return bridge_apply_topic_.length() ? bridge_apply_topic_.c_str() : nullptr;
}

void HomeTilesNetworkManager::publishBridgeRequest(bool force) {
  if (!isMqttConnected()) return;
  if (bridge_request_topic_.isEmpty()) return;
  mqttEnqueuePublishWithLargeBuffer(
      bridge_request_topic_.c_str(), force ? "force" : "", false, 30000);
  Serial.printf("[Network] Home Assistant Bridge refresh requested%s\n",
                force ? " (forced)" : "");
}

const char* HomeTilesNetworkManager::getBridgeRequestTopic() const {
  return bridge_request_topic_.length() ? bridge_request_topic_.c_str() : nullptr;
}

const char* HomeTilesNetworkManager::getHistoryRequestTopic() const {
  return history_request_topic_.length() ? history_request_topic_.c_str() : nullptr;
}

const char* HomeTilesNetworkManager::getHistoryResponseTopic() const {
  return history_response_topic_.length() ? history_response_topic_.c_str() : nullptr;
}

const char* HomeTilesNetworkManager::getWeatherRequestTopic() const {
  return weather_request_topic_.length() ? weather_request_topic_.c_str() : nullptr;
}

const char* HomeTilesNetworkManager::getEnergyRequestTopic() const {
  return energy_request_topic_.length() ? energy_request_topic_.c_str() : nullptr;
}

const char* HomeTilesNetworkManager::getEnergyResponseTopic() const {
  return energy_response_topic_.length() ? energy_response_topic_.c_str() : nullptr;
}

const char* HomeTilesNetworkManager::getTimeRequestTopic() const {
  return time_request_topic_.length() ? time_request_topic_.c_str() : nullptr;
}

const char* HomeTilesNetworkManager::getTimeResponseTopic() const {
  return time_response_topic_.length() ? time_response_topic_.c_str() : nullptr;
}

const char* HomeTilesNetworkManager::getBridgeIconsTopic() const {
  return bridge_icons_topic_.length() ? bridge_icons_topic_.c_str() : nullptr;
}

// ========== mDNS-Advertising ==========
// Add Zeroconf discovery for the HA Bridge before MQTT credentials exist.
// Run only while MQTT is unconfigured, as update() enforces. Brief broker
// outages must not repeatedly restart mDNS: on P4, ESP-IDF does not always
// return all reserved internal/DMA blocks in each cycle. Start only after
// webAdminServer.start(); a blocked or failed MDNS.begin() must not delay
// the working Admin interface.
void HomeTilesNetworkManager::startMdns() {
  if (mdns_active) return;

  char did[24];
  buildDeviceId(did, sizeof(did));

  // device_id is hexadecimal text without underscores, so it can be used
  // as the mDNS hostname without RFC 952/1123 character replacement.
  char hostname[24];
  snprintf(hostname, sizeof(hostname), "%s", did);

  logMdnsHeap("before-begin");
  if (!MDNS.begin(hostname)) {
    Serial.println("[mDNS] begin() failed -- advertising skipped");
    return;
  }
  MDNS.addService("hometiles", "tcp", 80);
  if (!mdns_txt_seq_) mdns_txt_seq_ = esp_random() | 1u;
  if (!applyMdnsTxt()) {
    Serial.println("[mDNS] TXT records could not be set");
  }
  mdns_active = true;
  logMdnsHeap("after-begin");
}

// The whole TXT set in one call, so one announcement carries it. seq changes
// with every change (random start per boot): Home Assistant's mDNS cache keeps
// a replaced record for up to 10 s and ignores a record that equals one still
// in it, so pair on, off and on again within seconds showed no card, or kept
// a stale one. Bridges that do not know seq ignore it.
bool HomeTilesNetworkManager::applyMdnsTxt() {
  char did[24];
  buildDeviceId(did, sizeof(did));
  char seq[9];
  snprintf(seq, sizeof(seq), "%08lx", static_cast<unsigned long>(mdns_txt_seq_));
  const DeviceConfig& cfg = configManager.getConfig();
  mdns_txt_item_t txt[] = {
      {"txtvers", "1"},
      {"device_id", did},
      {"name", Device::displayName()},
      {"model", Device::profile().key},
      {"base_topic", cfg.mqtt_base_topic},
      {"ha_prefix", cfg.ha_prefix},
      // This firmware can be added without MQTT (docs-dev/bridge-link.md).
      {"link", "1"},
      {"seq", seq},
      // Pair was pressed: Home Assistant offers to add the panel (or to switch
      // an MQTT entry to the link) only while this entry is present. Last, so
      // it can be left out.
      {"pair", "1"},
  };
  const uint8_t count =
      static_cast<uint8_t>(sizeof(txt) / sizeof(txt[0]) - (pairing_advertised_ ? 0u : 1u));
  if (mdns_service_txt_set("_hometiles", "_tcp", txt, count) != ESP_OK) return false;
  mdns_pair_flag_ = pairing_advertised_;
  return true;
}

// Pair pressed, or its window ended: replace the TXT set in place; the mDNS
// component announces it at once, also while it still probes or announces.
// A restart (goodbye, probe, announce) took seconds, and a second change
// within them never reached Home Assistant (Unpair, then Pair at once); each
// cycle also costs P4 DMA memory (see startMdns()).
void HomeTilesNetworkManager::updateMdnsPairFlag() {
  ++mdns_txt_seq_;
  if (!applyMdnsTxt()) {
    // startMdns() advertises the current flag on the same update.
    Serial.println("[mDNS] Pair flag update failed; restarting the advertisement");
    stopMdns();
    return;
  }
  Serial.printf("[mDNS] Pair flag %s\n", pairing_advertised_ ? "announced" : "withdrawn");
}

// ========== Direct Bridge link ==========
void HomeTilesNetworkManager::setLinkPairing(const uint8_t* pairing_key, const char* key_id) {
  const bool has_key = pairing_key != nullptr && key_id != nullptr && strlen(key_id) == 16;
  portENTER_CRITICAL(&link_mux_);
  const bool changed =
      link_credentials_.has_key != has_key ||
      (has_key && memcmp(link_credentials_.key, pairing_key, sizeof(link_credentials_.key)) != 0);
  link_credentials_.has_key = has_key;
  if (has_key) {
    memcpy(link_credentials_.key, pairing_key, sizeof(link_credentials_.key));
    memcpy(link_credentials_.key_id, key_id, sizeof(link_credentials_.key_id) - 1);
    link_credentials_.key_id[sizeof(link_credentials_.key_id) - 1] = '\0';
  } else {
    ht_crypto::secureZero(link_credentials_.key, sizeof(link_credentials_.key));
    link_credentials_.key_id[0] = '\0';
  }
  if (changed && link_configured_) link_changed_ = true;
  portEXIT_CRITICAL(&link_mux_);
}

void HomeTilesNetworkManager::requestLinkPairing(bool requested) {
  portENTER_CRITICAL(&link_mux_);
  const bool changed = link_credentials_.pair_requested != requested;
  link_credentials_.pair_requested = requested;
  // Only an unpaired panel connects in pair mode; a paired one stays as it is.
  if (changed && link_configured_ && !link_credentials_.has_key) link_changed_ = true;
  portEXIT_CRITICAL(&link_mux_);
}

void HomeTilesNetworkManager::switchToLink(const char* host, uint16_t port) {
  if (!host || !*host || port == 0) return;
  portENTER_CRITICAL(&link_mux_);
  link_request_.pending = true;
  link_request_.enable = true;
  memset(link_request_.host, 0, sizeof(link_request_.host));
  strncpy(link_request_.host, host, sizeof(link_request_.host) - 1);
  link_request_.port = port;
  portEXIT_CRITICAL(&link_mux_);
  link_configured_ = true;
}

void HomeTilesNetworkManager::leaveLink() {
  portENTER_CRITICAL(&link_mux_);
  link_request_.pending = true;
  link_request_.enable = false;
  link_request_.port = 0;
  link_credentials_.pair_requested = false;
  portEXIT_CRITICAL(&link_mux_);
  link_configured_ = false;
}

bool HomeTilesNetworkManager::consumeLinkForgotten() {
  if (!link_forgotten_flag_) return false;
  link_forgotten_flag_ = false;
  return true;
}

bool HomeTilesNetworkManager::bridgeConnectionWanted() {
  if (!mqtt_client.linkMode()) return true;
  portENTER_CRITICAL(&link_mux_);
  const bool wanted = link_credentials_.has_key || link_credentials_.pair_requested;
  portEXIT_CRITICAL(&link_mux_);
  return wanted;
}

void HomeTilesNetworkManager::stopMdns() {
  if (!mdns_active) return;
  MDNS.end();
  mdns_active = false;
}

// ========== Update loop (loop task) ==========
void HomeTilesNetworkManager::update() {
  if (!configManager.isConfigured()) {
    return;
  }

  if (recoverWifiFromDmaStarvation()) {
    networkTransport.update();
    return;
  }

  networkTransport.update();
  uint32_t now_ms = millis();
  const bool wired_connected = isWiredConnected();
  const bool wired_link_up = isWiredLinkUp();

  // A failed C6 can leave ESP-Hosted cached at WL_CONNECTED while MQTT and
  // Web Admin are already unreachable, bypassing the Wi-Fi reconnect path.
  // After 15 seconds without MQTT, probe a real mode RPC. A broker outage
  // returns promptly and must not restart Wi-Fi; only a 5-second RPC
  // timeout is evidence of an unresponsive C6.
  const bool wifi_claims_connected = networkTransport.isWifiConnected();
  if (mqtt_enabled && !mqtt_suspended && !wifi_manual_disconnect &&
      wifi_claims_connected && !isMqttConnected() && !wifi_wedge_latched &&
      bridgeConnectionWanted()) {
    if (wifi_mqtt_offline_since == 0) {
      wifi_mqtt_offline_since = now_ms;
      wifi_health_probe_at = now_ms + kWifiHealthProbeDelayMs;
    } else if ((int32_t)(now_ms - wifi_health_probe_at) >= 0) {
      wifi_health_probe_at = now_ms + kWifiHealthProbeIntervalMs;
      if (!probeWifiDriverHealth("MQTT offline, cached WiFi link")) {
        return;
      }
    }
  } else {
    wifi_mqtt_offline_since = 0;
    wifi_health_probe_at = 0;
  }

  if (wired_link_up && !wired_link_was_up) {
    wired_ip_wait_until = now_ms + kWiredDhcpWaitMs;
    wired_link_up_since = now_ms;
    Serial.printf("[Network] Ethernet link is up; waiting up to %u ms for DHCP\n",
                  static_cast<unsigned>(kWiredDhcpWaitMs));
  } else if (!wired_link_up) {
    wired_ip_wait_until = 0;
    wired_link_up_since = 0;
  }
  wired_link_was_up = wired_link_up;

  // With Wi-Fi marked unresponsive, an Ethernet link can keep the device
  // online. If that link also disappears, a safe restart resets the C6
  // and restores a route to recovery. /crashlog.txt already holds the report.
  if (wifi_wedge_latched && !wired_link_up &&
      now_ms >= kWedgeRestartMinUptimeMs) {
    Serial.println(
        "[Network] Wi-Fi wedge without Ethernet link: safe restart");
    Serial.flush();
    BoardHAL::prepareForRestart();
    delay(500);
    BoardHAL::restart();
    return;
  }

  const bool wired_dhcp_pending =
      wired_link_up && !wired_connected && wired_ip_wait_until != 0 &&
      static_cast<int32_t>(now_ms - wired_ip_wait_until) < 0;
  if (wired_dhcp_pending && networkTransport.isWifiDriverActive()) {
    // Close WiFi-owned sockets before the ESP-hosted driver is torn down.
    // The USB backend delays Ethernet DHCP until this memory is available.
    if (isMqttConnected()) disconnectMqtt();
    if (webAdminServer.isRunning()) webAdminServer.stop();
    stopMdns();
    stopWifiForWired();
    networkTransport.update();
  }

  if (wired_connected) {
    wired_ip_wait_until = 0;
    stopWifiForWired();
  } else if (wired_was_connected) {
    // Fixed Ethernet mode has no Wi-Fi fallback. Stay offline until carrier
    // and DHCP return.
    Serial.println(
        "[Network] Ethernet disconnected; waiting for a new link (no Wi-Fi fallback)");
  }
  wired_was_connected = wired_connected;

  const uint32_t current_generation = networkTransport.generation();
  const bool transport_changed =
      current_generation != transport_generation_seen;
  if (transport_changed) {
    Serial.printf("[Network] Active transport: %s (generation=%u)\n",
                  networkTransport.activeName(),
                  static_cast<unsigned>(current_generation));
    // The first transport since boot has no socket to rebind. A reconfigure
    // there raced the worker's first connection and dropped it once (b300
    // boot log: Bridge connected, disconnected, connected again).
    const bool first_transport = transport_generation_seen == 0;
    transport_generation_seen = current_generation;

    // Recreate sockets after a default-route switch. Existing sockets can
    // otherwise stay bound to the interface that just disappeared.
    if (mqtt_enabled && !first_transport) {
      mqtt_reconfig_requested = true;
    }
    if (webAdminServer.isRunning()) {
      webAdminServer.stop();
    }
    stopMdns();
    // Treat a live route switch like a fresh connection edge so services
    // stopped above are immediately rebound to the new default interface.
    was_connected = false;
  }

  bool is_connected = networkTransport.isConnected();

  // Shared connectivity plus WiFi fallback management.
  if (!is_connected) {
    wifi_ps_state_known = false;

    // A join that failed before its window ended: next attempt 5 s after
    // the failure rather than at the end of the window, 1 s after the first
    // one that ended by itself.
    const uint32_t join_failed_ms = wifi_join_failed_ms.exchange(0);
    if (join_failed_ms != 0 && wifi_join_window_open.load()) {
      const uint32_t early = join_failed_ms + wifi_join_retry_wait_ms.load();
      if ((int32_t)(wifi_retry_at - early) > 0) wifi_retry_at = early;
    }

    // Retry a lost connection unless the user disconnected manually.
    // connectWifi() itself blocks attempts in fixed Ethernet mode.
    if (!wifi_manual_disconnect && !wired_dhcp_pending &&
        (int32_t)(now_ms - wifi_retry_at) >= 0) {
      connectWifi();
    }

    // Stop Web Admin when the connection is lost.
    if (was_connected && webAdminServer.isRunning()) {
      webAdminServer.stop();
    }
    if (was_connected) {
      stopMdns();
    }
  } else {
    // Connected.

    // A live Wi-Fi connection proves Hosted is responsive; earlier isolated
    // slow attempts reflected load rather than a stuck transport.
    if (networkTransport.isWifiConnected()) {
      wifi_start_failures = 0;
      wifi_join_window_open = false;  // A later drop is not a failed join.
      wifi_join_left_once = false;
    }

    if (!was_connected) {
      logNetworkHeap(networkTransport.activeName());
    }

    if (!was_connected && networkTransport.isWifiConnected()) {
      // Full power from the start of every Wi-Fi connection. The power
      // manager calls the setter only on an active/idle change, so the
      // driver default (modem sleep) stayed until the first idle change,
      // about 20 s after boot.
      setWifiPowerSaving(false);
      Serial.printf("[Network] Wi-Fi access point %s, channel %d, RSSI %d dBm\n",
                    WiFi.BSSIDstr().c_str(), static_cast<int>(WiFi.channel()),
                    static_cast<int>(WiFi.RSSI()));
    }

    // Start Web Admin on connection.
    if (!was_connected && !webAdminServer.isRunning()) {
      webAdminServer.start();
    }

    // mDNS serves initial pairing only. Once MQTT is configured, keep it off
    // even across broker reconnects to avoid begin/end cycles and DMA heap
    // fragmentation on every brief interruption.
    // A panel with a direct Bridge link needs no discovery either. Pair on
    // the panel announces it for two minutes (TXT pair=1), also with MQTT;
    // a running advertisement only changes that entry.
    const bool discoverable =
        pairing_advertised_ || (!configManager.hasMqttConfig() && !link_configured_);
    if (mdns_active && !discoverable) {
      stopMdns();
    } else if (mdns_active && mdns_pair_flag_ != pairing_advertised_) {
      updateMdnsPairFlag();
    }
    if (discoverable && webAdminServer.isRunning()) {
      startMdns();
    }

    // Trigger NTP synchronization on a new connection.
    if (!was_connected) {
      uiManager.scheduleNtpSync(0);
    }

    // serviceMqttWorker owns MQTT connection, socket and buffers. Telemetry
    // stays here because publishTelemetry() -> mqttPublishHomeSnapshot()
    // reads battery state of charge through I2C on the loop task. Actual
    // transmission goes through the outbound queue.
    if (mqtt_enabled && isMqttConnected()) {
      publishTelemetry();
    }
  }

  // Remember Wi-Fi status for the next iteration.
  was_connected = is_connected;
}

// ========== WiFi Power Management ==========
void HomeTilesNetworkManager::setWifiPowerSaving(bool enable) {
  if (!isWifiConnected()) {
    wifi_ps_state_known = false;
    return;
  }

  // Every panel keeps the radio awake at full power. On the ESP32-P4 (SDIO/
  // esp-hosted transport) modem sleep triggered transport TX asserts under
  // WebUI, MQTT or media-cover traffic. On the Guition S3 the idle saving
  // (modem sleep, 11 dBm, signal about -72 dBm) came with Web Admin pages
  // holding the loop for 2.5 s and link drops of 20 s and more (MQTT lost,
  // loop stalled up to 44 s). The saving dates from the battery Tab5 and
  // brought hardly any gain; display dimming and sleep stay unchanged.
  enable = false;

  if (wifi_ps_state_known && wifi_ps_enabled == enable) {
    return;
  }

  if (enable) {
    if (wifi_sleep_profile) {
      // Sleep profile: retain minimal connectivity for maximum power saving.
      WiFi.setSleep(WIFI_PS_MAX_MODEM);
      WiFi.setTxPower(WIFI_POWER_5dBm);
      Serial.println("🔋 WiFi Sleep Profile: Max Modem Sleep + 5dBm");
    } else {
      // Normal idle power-saving mode.
      WiFi.setSleep(WIFI_PS_MIN_MODEM);
      WiFi.setTxPower(WIFI_POWER_11dBm);
      Serial.println("🔋 WiFi Power Saving: Light Sleep + 11dBm");
    }
  } else {
    // Mains profile: full performance.
    WiFi.setSleep(WIFI_PS_NONE);       // No modem sleep.
    WiFi.setTxPower(WIFI_POWER_19_5dBm); // Maximum range.
    Serial.println("🔌 WiFi Full Power: No Sleep + 19.5dBm");
  }

  wifi_ps_state_known = true;
  wifi_ps_enabled = enable;
}

void HomeTilesNetworkManager::setSleepWifiProfile(bool enable) {
  if (wifi_sleep_profile == enable) return;
  wifi_sleep_profile = enable;
  // Apply a changed profile on the next setWifiPowerSaving() call.
  wifi_ps_state_known = false;
}
