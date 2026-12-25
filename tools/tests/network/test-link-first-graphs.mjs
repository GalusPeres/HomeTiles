// The first graphs after a connection: over the direct link their requests go
// out at once, one every 250 ms. They waited 8 s with every other large request
// until the burst of retained states was over, a rule from the MQTT days, and
// each graph asked and gave up twice meanwhile (V2 and S3 logs 2026-12-23). The
// real drain of the outbound queues runs here.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const source = readRepoFile('src/network/network_manager.cpp').replace(/\r\n/g, '\n');
const functions = cppFunctionDefinitions(source);
const fn = (name) => functions.find((f) => f.name === name)?.source ?? assert.fail(name);
const constant = (name) => source.match(new RegExp(`static constexpr \\w+ ${name} = [^;]+;`))?.[0] ?? assert.fail(name);

const out = compileAndRun({
  label: 'first graphs over the link',
  // Without a P4's DMA checks two of the function's names have no use here.
  harness: String.raw`
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <atomic>
static uint32_t now_clock = 0;
static uint32_t millis() { return now_clock; }
static void vTaskDelay(int) {}
constexpr int pdTRUE = 1;
enum class MqttCmdKind : uint8_t { PUBLISH, SUBSCRIBE, UNSUBSCRIBE };
struct MqttOutboundCmd { MqttCmdKind kind; bool retain; uint32_t large_buffer_hold_ms; uint32_t editable_connection_generation; size_t payload_len; char* topic; uint8_t* payload; };
using Queue = std::deque<MqttOutboundCmd*>;
using QueueHandle_t = Queue*;
static int xQueuePeek(Queue* q, MqttOutboundCmd** c, int) { if (q->empty()) return 0; *c = q->front(); return 1; }
static int xQueueReceive(Queue* q, MqttOutboundCmd** c, int) { if (q->empty()) return 0; *c = q->front(); q->pop_front(); return 1; }
static Queue normal, large, control;
static QueueHandle_t g_mqtt_publish_queue = &normal, g_mqtt_large_publish_queue = &large, g_mqtt_control_queue = &control;
static std::atomic<uint32_t> g_editable_connection_generation{1};
static uint32_t g_mqtt_dma_low_since = 0, g_mqtt_outbound_dropped = 0;
static void heap_caps_free(void* p) { auto* c = static_cast<MqttOutboundCmd*>(p); std::free(c->topic); delete c; }
struct { template <typename... A> void printf(const char*, A...) {} } Serial;
struct Client {
  bool link = true;
  std::string sent;
  bool resizableBuffer() const { return !link; }
  bool subscribe(const char* t) { return publish(t, nullptr, 0, false); }
  bool unsubscribe(const char* t) { return publish(t, nullptr, 0, false); }
  bool publish(const char* t, const uint8_t*, size_t, bool) { sent += std::string(" ") + std::to_string(now_clock) + ":" + t; return true; }
} mqtt_client;
constexpr int kMqttBufferLarge = 100;
struct HomeTilesNetworkManager {
  uint32_t mqtt_connected_at = 0, mqtt_large_until = 0;
  int mqtt_buffer_size = 100;
  bool setMqttBufferSize(int, const char*) { return true; }
  const char* bridgeLogName() { return "Link"; }
  void drainOutboundQueues(uint8_t max_commands);
} networkManager;
${constant('kMqttStormWindowMs')}
${constant('kLinkRequestGapMs')}
${fn('topicEndsWith')}
${fn('asksForGraph')}
${fn('HomeTilesNetworkManager::drainOutboundQueues')}
static void add(Queue& q, const char* topic, bool front = false) {
  auto* c = new MqttOutboundCmd{MqttCmdKind::PUBLISH, false, 1000, 1, 0, nullptr, nullptr};
  c->topic = static_cast<char*>(std::malloc(std::strlen(topic) + 1));
  std::strcpy(c->topic, topic);
  if (front) q.push_front(c); else q.push_back(c);
}
static void run(const char* name, bool link, uint32_t start) {
  mqtt_client.link = link;
  mqtt_client.sent.clear();
  networkManager.mqtt_connected_at = start;
  // At once two graphs, the energy bars; after 3 s the announcement and a state.
  for (uint32_t t = 0; t <= 9000; t += 10) {
    now_clock = start + t;
    if (t == 50) { add(large, "a/history/request", true); add(large, "b/history/request", true); add(large, "c/energy/request", true); }
    if (t == 3000) { add(large, "bridge/config"); add(normal, "state"); }
    if (t == 4000) add(large, "d/history/request", true);
    networkManager.drainOutboundQueues(t < kMqttStormWindowMs ? 1 : 12);
  }
  std::string text = mqtt_client.sent, shown;
  for (size_t i = 0; i < text.size();) {
    const size_t colon = text.find(':', i), end = text.find(' ', i + 1);
    shown += " " + std::to_string(static_cast<uint32_t>(std::stoul(text.substr(i + 1, colon - i - 1))) - start) + text.substr(colon, end == std::string::npos ? end : end - colon);
    if (end == std::string::npos) break;
    i = end;
  }
  std::printf("%s%s\n", name, shown.c_str());
}
int main() {
  run("link", true, 1000);
  run("mqtt", false, 100000);
}
`,
});
if (out !== null) {
  assert.deepEqual(out.trim().split('\n'), [
    'link 50:c/energy/request 300:b/history/request 550:a/history/request 3000:state 4000:d/history/request 8000:bridge/config',
    // A real MQTT broker's buffer grows for the answers: everything large waits as before.
    'mqtt 3000:state 8000:d/history/request 8000:c/energy/request 8000:b/history/request 8000:a/history/request 8000:bridge/config',
  ]);
}
// The live values: subscribed for 1 s after the connection instead of 3, on the
// P4 20 ms apart instead of 50, and only over the direct link.
assert.equal(constant('kLinkPostConnectQuietMs'), 'static constexpr uint32_t kLinkPostConnectQuietMs = 1000;');
assert.match(source, /mqtt_connected_at \+ \(mqtt_client\.resizableBuffer\(\) \? kMqttPostConnectQuietMs : kLinkPostConnectQuietMs\);/);
assert.match(source, /millis\(\) \+ \(mqtt_client\.resizableBuffer\(\) \? kMqttSdioControlQuietMs : kLinkSdioControlQuietMs\);/);
console.log('First graphs: asked for at once over the direct link, one every 250 ms');
