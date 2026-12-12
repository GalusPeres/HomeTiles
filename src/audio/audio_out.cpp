#include "src/audio/audio_out.h"

#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "src/audio/speaker.h"
#include "src/audio/timer_chime.h"
#include "src/devices/device.h"
#include "src/network/mqtt/mqtt_topics.h"
#include "src/network/network_manager.h"
#include "src/ui/status/message_settings.h"

namespace audio_out {
namespace {

constexpr const char* kLogPrefix = "[Audio]";
constexpr const char* kFile = "/_audio.json";
// The connect's own subscriptions go first.
constexpr uint32_t kAfterConnectMs = 1500;
// A full queue tries again a moment later.
constexpr uint32_t kRetryMs = 250;

Settings* g_settings = nullptr;
bool g_sync_pending = false;
uint32_t g_sync_due_ms = 0;
bool g_connected = false;

void defaults(Settings* s) {
  memset(s, 0, sizeof(*s));
  s->panel = true;
  s->wake_chime = speaker::kNoWakeChime;
  s->duck = kDefaultDuck;
}

// The wake word's sound as the speaker has it: the panel's chime (none
// while the panel is not on the list) and the message volume, applied once
// they change.
uint8_t g_applied_wake_chime = 0xFE;
uint8_t g_applied_wake_volume = 0xFF;
// The wake words already answered with a chime on the media players.
uint32_t g_wake_words_seen = 0;

Settings* settings() {
  if (!g_settings) {
    g_settings = static_cast<Settings*>(heap_caps_malloc(sizeof(Settings), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!g_settings) g_settings = static_cast<Settings*>(malloc(sizeof(Settings)));
    if (g_settings) defaults(g_settings);
  }
  return g_settings;
}

void append_json_string(String& out, const char* text) {
  out += '"';
  for (const char* p = text ? text : ""; *p; ++p) {
    const unsigned char c = static_cast<unsigned char>(*p);
    if (c == '"' || c == '\\') {
      out += '\\';
      out += static_cast<char>(c);
    } else if (c < 0x20) {
      char code[8];
      snprintf(code, sizeof(code), "\\u%04x", c);
      out += code;
    } else {
      out += static_cast<char>(c);
    }
  }
  out += '"';
}

// The stored part: the panel's switch and the media players. The panel's
// volume is the speaker's own (speaker.h).
void append_settings_json(String& out, const Settings& s) {
  out += "{\"panel\":";
  out += s.panel ? "true" : "false";
  out += ",\"wake_chime\":";
  out += s.wake_chime < timer_chime::kChimeCount ? String(s.wake_chime) : String("-1");
  out += ",\"duck_percent\":";
  out += String(s.duck);
  out += ",\"speakers\":[";
  for (uint8_t i = 0; i < s.count; ++i) {
    if (i) out += ',';
    out += "{\"entity\":";
    append_json_string(out, s.speakers[i].entity);
    out += ",\"name\":";
    append_json_string(out, s.speakers[i].name);
    out += ",\"volume\":";
    out += String(s.speakers[i].volume);
    out += '}';
  }
  out += "]}";
}

bool read_int(JsonVariantConst value, long min_value, long max_value, long* out) {
  if (!value.is<long>()) return false;
  const long number = value.as<long>();
  if (number < min_value || number > max_value) return false;
  *out = number;
  return true;
}

// The whole settings object into `out`; `panel_volume` and `panel_limit`
// are -1 without one.
bool read_settings(JsonObjectConst object, Settings* out, long* panel_volume, long* panel_limit,
                   const char** error) {
  defaults(out);
  if (panel_volume) *panel_volume = -1;
  if (panel_limit) *panel_limit = -1;
  if (!object["panel"].is<bool>()) {
    *error = "panel";
    return false;
  }
  out->panel = object["panel"].as<bool>();
  if (!object["panel_volume"].isNull()) {
    long volume = 0;
    if (!read_int(object["panel_volume"], 0, 100, &volume)) {
      *error = "panel_volume";
      return false;
    }
    if (panel_volume) *panel_volume = volume;
  }
  if (!object["panel_limit"].isNull()) {
    long limit = 0;
    if (!read_int(object["panel_limit"], speaker::kMinVolumeLimitPercent, 100, &limit)) {
      *error = "panel_limit";
      return false;
    }
    if (panel_limit) *panel_limit = limit;
  }
  if (!object["wake_chime"].isNull()) {
    long chime = 0;
    if (!read_int(object["wake_chime"], -1, timer_chime::kChimeCount - 1, &chime)) {
      *error = "wake_chime";
      return false;
    }
    out->wake_chime = chime < 0 ? speaker::kNoWakeChime : static_cast<uint8_t>(chime);
  }
  if (!object["duck_percent"].isNull()) {
    long duck = 0;
    if (!read_int(object["duck_percent"], 0, 100, &duck)) {
      *error = "duck_percent";
      return false;
    }
    out->duck = static_cast<uint8_t>(duck);
  }
  JsonArrayConst speakers = object["speakers"].as<JsonArrayConst>();
  if (speakers.isNull() || speakers.size() > kMaxSpeakers) {
    *error = "speakers";
    return false;
  }
  for (JsonVariantConst entry : speakers) {
    Speaker& speaker = out->speakers[out->count];
    const char* entity = entry["entity"].is<const char*>() ? entry["entity"].as<const char*>() : nullptr;
    long volume = 0;
    if (!validEntity(entity) || !read_int(entry["volume"], 0, 100, &volume)) {
      *error = "speaker";
      return false;
    }
    for (uint8_t i = 0; i < out->count; ++i) {
      if (strcmp(out->speakers[i].entity, entity) == 0) {
        *error = "duplicate speaker";
        return false;
      }
    }
    strncpy(speaker.entity, entity, sizeof(speaker.entity) - 1);
    speaker.entity[sizeof(speaker.entity) - 1] = '\0';
    const char* name = entry["name"].is<const char*>() ? entry["name"].as<const char*>() : nullptr;
    // Without a name the page shows the entity id.
    if (!copyName(name, speaker.name)) speaker.name[0] = '\0';
    speaker.volume = static_cast<uint8_t>(volume);
    ++out->count;
  }
  return true;
}

bool store(const Settings& s) {
  if (!Device::storageReady()) return false;
  String json;
  json.reserve(768);
  append_settings_json(json, s);
  fs::FS& fs = Device::storageFS();
  Device::storageWriteBegin();
  const String tmp = String(kFile) + ".tmp";
  bool ok = false;
  File file = fs.open(tmp, "w");
  if (file) {
    ok = file.print(json) == json.length();
    file.close();
  }
  if (ok) {
    // Some backends do not replace on rename: the old file goes first.
    if (fs.exists(kFile)) fs.remove(kFile);
    ok = fs.rename(tmp, kFile);
  }
  Device::storageWriteEnd();
  if (!ok) Serial.printf("%s Cannot write %s\n", kLogPrefix, kFile);
  return ok;
}

Settings* new_settings() {
  Settings* s = static_cast<Settings*>(heap_caps_malloc(sizeof(Settings), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!s) s = static_cast<Settings*>(malloc(sizeof(Settings)));
  return s;
}

bool enqueue(const char* request) {
  const char* topic = mqttTopics.topic(TopicKey::SOUND_STAT);
  if (!topic || !*topic || !networkManager.isMqttConnected()) return false;
  return networkManager.mqttEnqueuePublish(topic, request, false);
}

void send_speakers_when_due() {
  const bool connected = networkManager.isMqttConnected();
  if (connected && !g_connected) {
    g_sync_pending = true;
    g_sync_due_ms = millis() + kAfterConnectMs;
  }
  g_connected = connected;
  if (!connected || !g_sync_pending || static_cast<int32_t>(millis() - g_sync_due_ms) < 0) return;
  const Settings& s = get();
  char request[kRequestBytes];
  const size_t length = buildSpeakersRequest(panelPlays(), s.speakers, s.count, s.duck, request, sizeof(request));
  if (!length) {
    Serial.printf("%s Speaker list not sent: invalid\n", kLogPrefix);
    g_sync_pending = false;
    return;
  }
  if (!enqueue(request)) {
    g_sync_due_ms = millis() + kRetryMs;
    return;
  }
  g_sync_pending = false;
}

}  // namespace

void begin() {
  Settings* s = settings();
  if (!s || !Device::storageReady()) return;
  fs::FS& fs = Device::storageFS();
  // A reset between removing the old file and the rename leaves the new one.
  const String tmp = String(kFile) + ".tmp";
  if (!fs.exists(kFile) && fs.exists(tmp)) fs.rename(tmp, kFile);
  if (!fs.exists(kFile)) return;
  File file = fs.open(kFile, "r");
  if (!file) return;
  JsonDocument doc;
  const DeserializationError parse_error = deserializeJson(doc, file);
  file.close();
  Settings* loaded = new_settings();
  if (!loaded) return;
  const char* error = "invalid JSON";
  if (parse_error == DeserializationError::Ok && doc.is<JsonObjectConst>() &&
      read_settings(doc.as<JsonObjectConst>(), loaded, nullptr, nullptr, &error)) {
    *s = *loaded;
  } else {
    Serial.printf("%s %s ignored: %s\n", kLogPrefix, kFile, error);
  }
  free(loaded);
}

const Settings& get() {
  static Settings fallback = {true, 0, {}, speaker::kNoWakeChime, kDefaultDuck};
  const Settings* s = settings();
  return s ? *s : fallback;
}

bool panelAvailable() { return speaker::supported(); }

bool panelPlays() { return panelAvailable() && get().panel; }

bool anyOutput() { return panelPlays() || get().count > 0; }

void appendJson(String& out) {
  out += "{\"panel_available\":";
  out += panelAvailable() ? "true" : "false";
  out += ",\"panel_volume\":";
  out += String(static_cast<unsigned>(percentOf(speaker::volume())));
  // The highest volume (#182) and the board's own, 0 without a speaker.
  out += ",\"panel_limit\":";
  out += String(static_cast<unsigned>(speaker::volumeLimitPercent()));
  out += ",\"panel_limit_default\":";
  out += String(static_cast<unsigned>(speaker::defaultVolumeLimitPercent()));
  // The voice assistant's section, on boards with a microphone.
  out += ",\"assist\":";
  out += speaker::micCapability() ? "true" : "false";
  out += ",\"settings\":";
  append_settings_json(out, get());
  out += '}';
}

bool applyJson(const char* json, size_t length, const char** error) {
  const char* fallback_error = nullptr;
  if (!error) error = &fallback_error;
  *error = "invalid JSON";
  Settings* s = settings();
  if (!s || !json || !length) return false;
  JsonDocument doc;
  if (deserializeJson(doc, json, length) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) return false;
  Settings* next = new_settings();
  if (!next) return false;
  long panel_volume = -1;
  long panel_limit = -1;
  const bool valid = read_settings(doc.as<JsonObjectConst>(), next, &panel_volume, &panel_limit, error);
  bool stored = false;
  if (valid) {
    stored = store(*next);
    if (stored) {
      *s = *next;
      // The Bridge gets the new list at once.
      g_sync_pending = true;
      g_sync_due_ms = millis();
    } else {
      *error = "storage";
    }
  }
  free(next);
  if (stored && panel_volume >= 0 && panelAvailable()) speaker::setVolume(panel_volume / 100.0f);
  if (stored && panel_limit >= 0 && panelAvailable()) speaker::setVolumeLimitPercent(static_cast<uint8_t>(panel_limit));
  return stored;
}

bool test(const char* target, uint8_t volume) {
  if (!target || volume > 100) return false;
  if (strcmp(target, kPanelTarget) == 0) {
    if (!panelAvailable()) return false;
    speaker::stopChime();
    return speaker::playChime(kTestChime, 1, volume / 100.0f);
  }
  char request[kRequestBytes];
  if (!buildTestRequest(target, volume, request, sizeof(request))) return false;
  return enqueue(request);
}

// The media players' part of a chime: the Bridge plays it on each of them.
bool send_speaker_chime(uint8_t chime, uint8_t repeats, float volume) {
  if (!get().count) return false;
  char request[kRequestBytes];
  const size_t length =
      buildChimeRequest(chime, repeats, percentOf(volume), timer_chime::kChimeCount, request, sizeof(request));
  return length && enqueue(request);
}

bool playChime(uint8_t chime, uint8_t repeats, float volume) {
  bool played = false;
  if (panelPlays()) played = speaker::playChime(chime, repeats, volume);
  if (send_speaker_chime(chime, repeats, volume)) played = true;
  return played;
}

String summary(const i18n::Strings& tr) {
  String out;
  if (panelPlays()) out += tr.audio_panel_short;
  const Settings& s = get();
  for (uint8_t i = 0; i < s.count; ++i) {
    if (out.length()) out += " \xC2\xB7 ";
    out += s.speakers[i].name[0] ? s.speakers[i].name : s.speakers[i].entity;
  }
  if (!out.length()) out = tr.audio_none;
  return out;
}

bool testWakeChime(uint8_t chime) {
  if (chime >= timer_chime::kChimeCount) return false;
  if (panelPlays()) speaker::stopChime();
  return playChime(chime, 1, message_settings::get().volume / 100.0f);
}

void service() {
  send_speakers_when_due();
  // The wake word's sound at the message volume (message_settings.h), like
  // every sound only on the list's speakers: the panel's own part plays in
  // the speaker worker right after the word, the media players' part goes
  // to the Bridge here.
  const uint8_t chime = get().wake_chime;
  const uint8_t volume = message_settings::get().volume;
  const uint8_t panel_chime = panelPlays() ? chime : speaker::kNoWakeChime;
  if (panel_chime != g_applied_wake_chime || volume != g_applied_wake_volume) {
    g_applied_wake_chime = panel_chime;
    g_applied_wake_volume = volume;
    speaker::setWakeChime(panel_chime, volume / 100.0f);
  }
  const uint32_t heard = speaker::wakeWordsHeard();
  if (heard != g_wake_words_seen) {
    g_wake_words_seen = heard;
    if (chime < timer_chime::kChimeCount) send_speaker_chime(chime, 1, volume / 100.0f);
  }
}

}  // namespace audio_out
