#include "src/ui/timers/voice_timers.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "src/audio/audio_out.h"
#include "src/audio/speaker.h"
#include "src/network/mqtt/mqtt_topics.h"
#include "src/network/network_manager.h"

namespace voice_timers {
namespace {

constexpr const char* kLogPrefix = "[Timers]";
constexpr size_t kMaxFinished = 4;
// Timers that already rang; a late or repeated timer_done for them is quiet.
constexpr size_t kMaxRecent = 8;
// A running timer at 0:00 with no timer_done this long after (a lost Bridge
// link) rings on the panel's own count.
constexpr uint32_t kLocalFinishGraceMs = 5000;
constexpr uint32_t kExpiryCheckMs = 1000;

// PSRAM: the list is small but never needs internal RAM.
struct State {
  voice_timer::TimerList list;
  uint32_t received_ms;
  voice_timer::Timer finished[kMaxFinished];
  uint8_t finished_count;
  char recent[kMaxRecent][voice_timer::kMaxIdChars + 1];
  uint8_t recent_next;
  // The user's own sounds the Bridge listed.
  char files[voice_timer::kMaxFiles][voice_timer::kFileBytes];
  uint8_t file_count;
  bool files_known;
};
State* g_state = nullptr;
uint32_t g_generation = 0;
uint32_t g_log_ms = 0;
// The Audio page asks for the own sounds when it opens: at most this often.
constexpr uint32_t kFilesRequestMs = 5000;
uint32_t g_files_request_ms = 0;
bool g_sound_ignored_logged = false;
uint32_t g_expiry_check_ms = 0;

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

bool publish(const char* payload, size_t length) {
  // A finger's request, never a stream: each one is logged (user 2026-12-08:
  // pause, +1 min and cancel did nothing on the device).
  if (!length) {
    Serial.printf("%s Request not built: invalid timer id or value\n", kLogPrefix);
    return false;
  }
  const char* topic = mqttTopics.topic(TopicKey::ASSIST_TIMER_STAT);
  if (!topic || !*topic || !networkManager.isMqttConnected()) {
    Serial.printf("%s Request not sent: no Bridge connection\n", kLogPrefix);
    return false;
  }
  const bool queued = networkManager.mqttEnqueuePublish(topic, payload, false);
  Serial.printf("%s Request %s: %s\n", kLogPrefix, queued ? "sent" : "not queued", payload);
  return queued;
}

bool rangBefore(const State* s, const char* id) {
  for (size_t i = 0; i < kMaxRecent; ++i) {
    if (s->recent[i][0] && strcmp(s->recent[i], id) == 0) return true;
  }
  return false;
}

void addFinished(State* s, const voice_timer::Timer& timer) {
  // A repeated message for the same timer rings once, also after its alert.
  if (rangBefore(s, timer.id)) return;
  memcpy(s->recent[s->recent_next], timer.id, sizeof(s->recent[0]));
  s->recent_next = static_cast<uint8_t>((s->recent_next + 1) % kMaxRecent);
  if (s->finished_count == kMaxFinished) {
    memmove(&s->finished[0], &s->finished[1], sizeof(s->finished[0]) * (kMaxFinished - 1));
    --s->finished_count;
  }
  s->finished[s->finished_count++] = timer;
}

void removeTimer(State* s, const char* id) {
  for (uint8_t i = 0; i < s->list.count; ++i) {
    if (strcmp(s->list.timers[i].id, id) != 0) continue;
    memmove(&s->list.timers[i], &s->list.timers[i + 1], sizeof(s->list.timers[0]) * (s->list.count - i - 1));
    --s->list.count;
    ++g_generation;
    return;
  }
}

}  // namespace

// Every board (user 2026-12-12): Home Assistant keeps the timers, the Bridge
// passes them on (the satellite, or its timer host on a board without a
// microphone), and the alarm plays on the Audio page's speakers
// (audio_out.h) or only shows its card.
bool supported() { return true; }

bool handleCommandPayload(const uint8_t* payload, size_t length) {
  if (!payload || length == 0 || length > voice_timer::kMaxPayloadBytes) return false;
  // The scanners need a NUL-terminated copy.
  char* text = static_cast<char*>(heap_caps_malloc(length + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!text) return false;
  memcpy(text, payload, length);
  text[length] = '\0';
  const voice_timer::Op op = voice_timer::opOf(text, length);
  State* s = op == voice_timer::Op::None ? nullptr : state();
  if (op != voice_timer::Op::None && !s) {
    heap_caps_free(text);
    return true;
  }
  switch (op) {
    case voice_timer::Op::None:
      break;
    case voice_timer::Op::Timers: {
      voice_timer::TimerList list;
      if (voice_timer::parseTimers(text, length, &list)) {
        voice_timer::sortSoonest(&list);
        s->list = list;
        s->received_ms = millis();
        ++g_generation;
        if (logDue()) Serial.printf("%s %u timer(s)\n", kLogPrefix, static_cast<unsigned>(list.count));
      } else if (logDue()) {
        Serial.printf("%s Timer list ignored: no list\n", kLogPrefix);
      }
      break;
    }
    case voice_timer::Op::Done: {
      voice_timer::Timer timer;
      if (voice_timer::parseDone(text, length, &timer)) {
        addFinished(s, timer);
        // It is no longer running.
        removeTimer(s, timer.id);
        Serial.printf("%s Timer %s finished\n", kLogPrefix, timer.id);
      } else if (logDue()) {
        Serial.printf("%s Finished timer ignored: invalid id\n", kLogPrefix);
      }
      break;
    }
    case voice_timer::Op::Sound:
      // A Bridge before 0.9.11b13: the Audio page keeps the sound now.
      if (!g_sound_ignored_logged) {
        g_sound_ignored_logged = true;
        Serial.printf("%s Timer sound from Home Assistant ignored: set on the Audio page\n", kLogPrefix);
      }
      break;
    case voice_timer::Op::Files: {
      uint8_t count = 0;
      if (voice_timer::parseFiles(text, length, s->files, &count)) {
        if (!s->files_known || count != s->file_count) {
          Serial.printf("%s %u own sound(s) on the Bridge\n", kLogPrefix, static_cast<unsigned>(count));
        }
        s->file_count = count;
        s->files_known = true;
      } else if (logDue()) {
        Serial.printf("%s Own sound list ignored: no list\n", kLogPrefix);
      }
      break;
    }
  }
  heap_caps_free(text);
  return op != voice_timer::Op::None;
}

uint32_t generation() { return g_generation; }

uint8_t count() { return g_state ? g_state->list.count : 0; }

bool timerAt(uint8_t index, voice_timer::Timer* out, uint32_t* left_s) {
  if (!g_state || index >= g_state->list.count) return false;
  const voice_timer::Timer& timer = g_state->list.timers[index];
  if (out) *out = timer;
  if (left_s) *left_s = voice_timer::secondsLeft(timer, millis() - g_state->received_ms);
  return true;
}

bool nextTimer(voice_timer::Timer* out, uint32_t* left_s) { return timerAt(0, out, left_s); }

void checkExpired() {
  const uint32_t now = millis();
  if (!g_state || g_state->list.count == 0 || now - g_expiry_check_ms < kExpiryCheckMs) return;
  g_expiry_check_ms = now;
  const uint32_t elapsed_ms = now - g_state->received_ms;
  for (uint8_t i = g_state->list.count; i-- > 0;) {
    const voice_timer::Timer timer = g_state->list.timers[i];
    if (!timer.active || elapsed_ms < timer.left_s * 1000u + kLocalFinishGraceMs) continue;
    Serial.printf("%s Timer %s finished on the panel's count: no message from the Bridge\n", kLogPrefix, timer.id);
    addFinished(g_state, timer);
    removeTimer(g_state, timer.id);
  }
}

bool takeFinished(voice_timer::Timer* out) {
  if (!g_state || g_state->finished_count == 0) return false;
  if (out) *out = g_state->finished[0];
  memmove(&g_state->finished[0], &g_state->finished[1], sizeof(g_state->finished[0]) * (kMaxFinished - 1));
  --g_state->finished_count;
  return true;
}

bool hasFinished() { return g_state && g_state->finished_count > 0; }

uint8_t sound() {
  const audio_out::Settings& settings = audio_out::get();
  if (settings.timer_sound != voice_timer::kSoundBridge) {
    return settings.timer_sound < voice_timer::kSoundCount ? settings.timer_sound : voice_timer::kDefaultSound;
  }
  for (uint8_t i = 0; i < fileCount(); ++i) {
    if (strcmp(g_state->files[i], settings.timer_file) == 0) return voice_timer::kSoundBridge;
  }
  return voice_timer::kDefaultSound;
}

const char* soundFile() { return sound() == voice_timer::kSoundBridge ? audio_out::get().timer_file : ""; }

uint8_t boostPercent() {
  const uint8_t boost = audio_out::get().timer_boost;
  if (boost < voice_timer::kMinBoostPercent) return voice_timer::kMinBoostPercent;
  return boost > voice_timer::kMaxBoostPercent ? voice_timer::kMaxBoostPercent : boost;
}

bool filesKnown() { return g_state && g_state->files_known; }

uint8_t fileCount() { return g_state && g_state->files_known ? g_state->file_count : 0; }

const char* fileAt(uint8_t index) { return index < fileCount() ? g_state->files[index] : ""; }

bool requestStart(uint32_t seconds, const char* name) {
  char payload[160];
  return publish(payload, voice_timer::buildStart(seconds, name, payload, sizeof(payload)));
}

bool requestAction(const char* op, const char* id) {
  char payload[96];
  return publish(payload, voice_timer::buildAction(op, id, payload, sizeof(payload)));
}

bool requestPlaySound(const char* id) {
  char payload[256];
  return publish(payload, voice_timer::buildPlaySound(id, soundFile(), boostPercent(), payload, sizeof(payload)));
}

void requestFiles() {
  const uint32_t now = millis();
  if (g_files_request_ms && now - g_files_request_ms < kFilesRequestMs) return;
  const char* topic = mqttTopics.topic(TopicKey::ASSIST_TIMER_STAT);
  if (!topic || !*topic || !networkManager.isMqttConnected()) return;
  char payload[48];
  const size_t length = voice_timer::buildFilesRequest(payload, sizeof(payload));
  // Not a finger's request: no log line each time the page opens.
  if (length && networkManager.mqttEnqueuePublish(topic, payload, false)) g_files_request_ms = now;
}

bool requestAdd(const char* id, uint32_t seconds) {
  char payload[96];
  return publish(payload, voice_timer::buildAdd(id, seconds, payload, sizeof(payload)));
}

}  // namespace voice_timers
