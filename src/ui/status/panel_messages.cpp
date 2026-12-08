#include "src/ui/status/panel_messages.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "src/network/mqtt/mqtt_topics.h"
#include "src/network/network_manager.h"

namespace panel_messages {
namespace {

using panel_message::Message;

constexpr const char* kLogPrefix = "[Messages]";

// PSRAM: the list never needs internal RAM.
struct State {
  Message list[panel_message::kMaxMessages];
  // Seen on the status card: the head shows only the others (head_stack.h).
  bool seen[panel_message::kMaxMessages];
  uint8_t count;
  // millis() when the list arrived: the ages count on from there.
  uint32_t received_ms;
  Message fresh;
  bool has_fresh;
};
State* g_state = nullptr;
uint32_t g_generation = 0;
uint32_t g_log_ms = 0;

State* state() {
  if (!g_state) {
    g_state = static_cast<State*>(heap_caps_calloc(1, sizeof(State), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!g_state) g_state = static_cast<State*>(calloc(1, sizeof(State)));
  }
  return g_state;
}

bool logDue() {
  const uint32_t now = millis();
  if (g_log_ms && now - g_log_ms < 10000) return false;
  g_log_ms = now;
  return true;
}

// One entry of the list; false when it is none.
bool readMessage(JsonVariantConst entry, Message* out) {
  if (!entry.is<JsonObjectConst>()) return false;
  const char* id = entry["id"].is<const char*>() ? entry["id"].as<const char*>() : nullptr;
  const char* text = entry["text"].is<const char*>() ? entry["text"].as<const char*>() : nullptr;
  if (!panel_message::validId(id) || !text || !*text) return false;
  memset(out, 0, sizeof(*out));
  panel_message::copyText(out->id, sizeof(out->id), id);
  panel_message::copyText(out->text, sizeof(out->text), text);
  const char* icon = entry["icon"].is<const char*>() ? entry["icon"].as<const char*>() : nullptr;
  if (panel_message::validIcon(icon)) panel_message::copyText(out->icon, sizeof(out->icon), icon);
  const char* color = entry["color"].is<const char*>() ? entry["color"].as<const char*>() : nullptr;
  out->has_color = panel_message::parseColor(color, &out->color);
  JsonVariantConst age = entry["age"];
  if (age.is<uint32_t>()) {
    out->age_s = age.as<uint32_t>();
    if (out->age_s > panel_message::kMaxAgeSeconds) out->age_s = panel_message::kMaxAgeSeconds;
  }
  return true;
}

uint32_t ageNow(const State* s, const Message& message) {
  const uint32_t age = message.age_s + (millis() - s->received_ms) / 1000u;
  return age > panel_message::kMaxAgeSeconds ? panel_message::kMaxAgeSeconds : age;
}

}  // namespace

const char* commandTopic() {
  const char* topic = mqttTopics.topic(TopicKey::MESSAGES_CMND);
  return topic && *topic ? topic : nullptr;
}

bool isCommandTopic(const char* topic) {
  const char* command = commandTopic();
  return command && topic && strcmp(topic, command) == 0;
}

bool handleMqttMessage(const char* topic, const uint8_t* payload, size_t length) {
  if (!isCommandTopic(topic)) return false;
  handleCommandPayload(payload, length);
  return true;
}

void handleCommandPayload(const uint8_t* payload, size_t length) {
  if (!payload || length == 0 || length > panel_message::kMaxPayloadBytes) {
    if (logDue()) Serial.printf("%s List ignored: %u bytes\n", kLogPrefix, static_cast<unsigned>(length));
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, payload, length) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
    if (logDue()) Serial.printf("%s List ignored: invalid JSON\n", kLogPrefix);
    return;
  }
  JsonVariantConst version = doc["v"];
  const char* op = doc["op"].is<const char*>() ? doc["op"].as<const char*>() : nullptr;
  if (!version.is<int>() || version.as<int>() != panel_message::kProtocolVersion || !op ||
      strcmp(op, "messages") != 0 || !doc["messages"].is<JsonArrayConst>()) {
    if (logDue()) Serial.printf("%s List ignored: unknown version or op\n", kLogPrefix);
    return;
  }
  State* s = state();
  if (!s) return;
  // A message that was seen stays seen in the new list.
  char seen_ids[panel_message::kMaxMessages][panel_message::kMaxIdChars + 1];
  uint8_t seen_count = 0;
  for (uint8_t i = 0; i < s->count; ++i) {
    if (s->seen[i]) memcpy(seen_ids[seen_count++], s->list[i].id, sizeof(seen_ids[0]));
  }
  s->count = 0;
  for (JsonVariantConst entry : doc["messages"].as<JsonArrayConst>()) {
    if (s->count >= panel_message::kMaxMessages) break;
    if (!readMessage(entry, &s->list[s->count])) continue;
    s->seen[s->count] = false;
    for (uint8_t k = 0; k < seen_count; ++k) {
      if (strcmp(seen_ids[k], s->list[s->count].id) == 0) s->seen[s->count] = true;
    }
    ++s->count;
  }
  s->received_ms = millis();
  ++g_generation;
  // The message that just arrived, for the banner.
  const char* fresh = doc["new"].is<const char*>() ? doc["new"].as<const char*>() : nullptr;
  if (fresh) {
    for (uint8_t i = 0; i < s->count; ++i) {
      if (strcmp(s->list[i].id, fresh) != 0) continue;
      s->fresh = s->list[i];
      s->has_fresh = true;
      break;
    }
  }
  if (logDue()) Serial.printf("%s %u message(s)\n", kLogPrefix, static_cast<unsigned>(s->count));
}

uint32_t generation() { return g_generation; }

uint8_t count() { return g_state ? g_state->count : 0; }

bool seen(uint8_t index) { return !g_state || index >= g_state->count || g_state->seen[index]; }

uint8_t unseenCount() {
  uint8_t unseen = 0;
  for (uint8_t i = 0; g_state && i < g_state->count; ++i) unseen += g_state->seen[i] ? 0 : 1;
  return unseen;
}

void markAllSeen() {
  if (!unseenCount()) return;
  for (uint8_t i = 0; i < g_state->count; ++i) g_state->seen[i] = true;
  ++g_generation;
}

bool at(uint8_t index, Message* out) {
  if (!g_state || index >= g_state->count || !out) return false;
  *out = g_state->list[index];
  out->age_s = ageNow(g_state, *out);
  return true;
}

bool takeNew(Message* out) {
  if (!g_state || !g_state->has_fresh) return false;
  g_state->has_fresh = false;
  if (out) *out = g_state->fresh;
  return true;
}

void dismiss(const char* id) {
  if (!g_state || !panel_message::validId(id)) return;
  char request[panel_message::kRequestBytes];
  const size_t length = panel_message::buildDismissRequest(id, request, sizeof(request));
  for (uint8_t i = 0; i < g_state->count; ++i) {
    if (strcmp(g_state->list[i].id, id) != 0) continue;
    memmove(&g_state->list[i], &g_state->list[i + 1], sizeof(g_state->list[0]) * (g_state->count - i - 1));
    memmove(&g_state->seen[i], &g_state->seen[i + 1], sizeof(g_state->seen[0]) * (g_state->count - i - 1));
    --g_state->count;
    ++g_generation;
    break;
  }
  const char* topic = mqttTopics.topic(TopicKey::MESSAGES_STAT);
  if (!length || !topic || !*topic || !networkManager.isMqttConnected()) {
    // Home Assistant still has it: it comes back with the next list.
    Serial.printf("%s Dismiss not sent: no Bridge connection\n", kLogPrefix);
    return;
  }
  networkManager.mqttEnqueuePublish(topic, request, false);
}

}  // namespace panel_messages
