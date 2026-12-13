#include "src/audio/audio_out.h"

#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "src/audio/speaker.h"
#include "src/audio/timer_chime.h"
#include "src/devices/device.h"
#include "src/network/mqtt/mqtt_topics.h"
#include "src/network/network_manager.h"
#include "src/ui/timers/voice_timers.h"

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
  s->panel_roles = kAllRoles;
  s->wake_chime = timer_chime::kDefaultWakeChime;
  s->duck = kDefaultDuck;
  s->timer_sound = voice_timer::kDefaultSound;
  s->timer_boost = voice_timer::kDefaultBoostPercent;
}

// The wake word's sound as the speaker has it: the chime and the panel's
// volume, applied once they change.
uint8_t g_applied_wake_chime = 0xFE;
uint8_t g_applied_wake_volume = 0xFF;
// The wake words already answered with the sound on the Assist media players.
uint32_t g_wake_words_seen = 0;

// A wake sound: off (-1) or a timer chime.
bool valid_wake_chime(long chime) { return chime == -1 || (chime >= 0 && chime < timer_chime::kChimeCount); }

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

void append_roles_json(String& out, const char* prefix, uint8_t roles) {
  out += ",\"";
  out += prefix;
  out += "notify\":";
  out += (roles & kRoleNotify) ? "true" : "false";
  out += ",\"";
  out += prefix;
  out += "assist\":";
  out += (roles & kRoleAssist) ? "true" : "false";
  out += ",\"";
  out += prefix;
  out += "lower\":";
  out += (roles & kRoleDuck) ? "true" : "false";
  out += ",\"";
  out += prefix;
  out += "wake\":";
  out += (roles & kRoleWake) ? "true" : "false";
}

// The stored part: the panel's switches and the media players. The panel's
// volume is the speaker's own (speaker.h).
void append_settings_json(String& out, const Settings& s) {
  out += "{\"panel\":";
  out += s.panel ? "true" : "false";
  append_roles_json(out, "panel_", s.panel_roles);
  out += ",\"wake_chime\":";
  out += timer_chime::spec(s.wake_chime) ? String(s.wake_chime) : String("-1");
  out += ",\"duck_percent\":";
  out += String(s.duck);
  out += ",\"timer_sound\":";
  append_json_string(out, voice_timer::kSoundIds[s.timer_sound < voice_timer::kSoundCount ? s.timer_sound
                                                                                         : voice_timer::kDefaultSound]);
  out += ",\"timer_file\":";
  append_json_string(out, s.timer_file);
  out += ",\"timer_boost\":";
  out += String(s.timer_boost);
  out += ",\"speakers\":[";
  for (uint8_t i = 0; i < s.count; ++i) {
    if (i) out += ',';
    out += "{\"entity\":";
    append_json_string(out, s.speakers[i].entity);
    out += ",\"name\":";
    append_json_string(out, s.speakers[i].name);
    out += ",\"volume\":";
    out += String(s.speakers[i].volume);
    append_roles_json(out, "", s.speakers[i].roles);
    out += '}';
  }
  out += "]}";
}

// The four switches; a missing one is on (lists from before the switches
// played everything everywhere), a missing wake switch follows Assist (lists
// from before it, user 2026-12-13). False for a value that is not a boolean.
bool read_roles(JsonVariantConst object, const char* prefix, uint8_t* roles) {
  static const struct {
    const char* name;
    uint8_t bit;
  } kRoles[] = {{"notify", kRoleNotify}, {"assist", kRoleAssist}, {"lower", kRoleDuck}, {"wake", kRoleWake}};
  uint8_t out = kAllRoles;
  for (const auto& role : kRoles) {
    const String key = String(prefix) + role.name;
    JsonVariantConst value = object[key];
    if (value.isNull()) continue;
    if (!value.is<bool>()) return false;
    if (!value.as<bool>()) out &= static_cast<uint8_t>(~role.bit);
  }
  if (object[String(prefix) + "wake"].isNull() && !(out & kRoleAssist)) out &= static_cast<uint8_t>(~kRoleWake);
  *roles = out;
  return true;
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
  if (!read_roles(object, "panel_", &out->panel_roles)) {
    *error = "panel roles";
    return false;
  }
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
    // A sound that is gone (the short beep of b819) is off; the rest of the
    // list stays.
    if (!read_int(object["wake_chime"], -1, 0xFF, &chime) || !valid_wake_chime(chime)) chime = -1;
    // A timer chime chosen before the wake sounds existed becomes the
    // default wake sound (user 2026-12-13: the long chimes delayed listening).
    if (chime >= 0 && !timer_chime::isWakeChime(static_cast<uint8_t>(chime))) chime = timer_chime::kDefaultWakeChime;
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
  // The timer's sound and volume (user 2026-12-13); a list without them
  // keeps the defaults, an unknown sound is the default one.
  if (!object["timer_sound"].isNull()) {
    const char* id = object["timer_sound"].is<const char*>() ? object["timer_sound"].as<const char*>() : "";
    const int sound = voice_timer::soundIndex(id, strlen(id));
    const char* file = object["timer_file"].is<const char*>() ? object["timer_file"].as<const char*>() : nullptr;
    if (sound == voice_timer::kSoundBridge && voice_timer::validFileName(file)) {
      out->timer_sound = voice_timer::kSoundBridge;
      strncpy(out->timer_file, file, sizeof(out->timer_file) - 1);
      out->timer_file[sizeof(out->timer_file) - 1] = '\0';
    } else if (sound >= 0 && sound != voice_timer::kSoundBridge) {
      out->timer_sound = static_cast<uint8_t>(sound);
    }
  }
  if (!object["timer_boost"].isNull()) {
    long boost = 0;
    if (!read_int(object["timer_boost"], voice_timer::kMinBoostPercent, voice_timer::kMaxBoostPercent, &boost)) {
      *error = "timer_boost";
      return false;
    }
    out->timer_boost = static_cast<uint8_t>(boost);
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
    if (!read_roles(entry, "", &speaker.roles)) {
      *error = "speaker roles";
      return false;
    }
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
  const size_t length = buildSpeakersRequest(panelAvailable() && s.panel, s.panel_roles, s.speakers, s.count, s.duck,
                                             request, sizeof(request));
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

// The media players' part of a chime, for the speakers with `role`; the
// Bridge also lowers the lowering speakers while it plays, so it goes out
// whenever the list has a media player.
bool send_chime(uint8_t chime, uint8_t repeats, float factor, uint8_t role, uint8_t boost = kNoBoost) {
  if (!get().count) return false;
  char request[kRequestBytes];
  const size_t length = buildChimeRequest(chime, repeats, percentOf(factor), timer_chime::kChimeCount, role, boost,
                                          request, sizeof(request));
  return length && enqueue(request);
}

bool any_media_with(uint8_t role) {
  const Settings& s = get();
  for (uint8_t i = 0; i < s.count; ++i) {
    if (s.speakers[i].roles & role) return true;
  }
  return false;
}

// The panel's own speaker plays a chime at its own volume times `factor`
// (a timer's boost may take it above 1), at most full volume; the panel's
// highest volume still applies (speaker.h).
bool play_on_panel(uint8_t chime, uint8_t repeats, float factor) {
  const float volume = speaker::volume() * (factor < 0.0f ? 0.0f : factor);
  return speaker::playChime(chime, repeats, volume > 1.0f ? 1.0f : volume);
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
  static Settings fallback = [] {
    Settings s;
    defaults(&s);
    s.wake_chime = speaker::kNoWakeChime;
    return s;
  }();
  const Settings* s = settings();
  return s ? *s : fallback;
}

bool panelAvailable() { return speaker::supported(); }

bool panelPlays() { return panelAvailable() && get().panel && (get().panel_roles & kRoleNotify); }

bool panelAssist() { return panelAvailable() && get().panel && (get().panel_roles & kRoleAssist); }

bool panelWake() { return panelAvailable() && get().panel && (get().panel_roles & kRoleWake); }

bool anyOutput() { return panelPlays() || any_media_with(kRoleNotify); }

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
  // The user's own timer sounds as the Bridge listed them; "timer_files_known"
  // false until it did (a Bridge before 0.9.11b13 never does).
  out += ",\"timer_files_known\":";
  out += voice_timers::filesKnown() ? "true" : "false";
  out += ",\"timer_files\":[";
  for (uint8_t i = 0; i < voice_timers::fileCount(); ++i) {
    if (i) out += ',';
    append_json_string(out, voice_timers::fileAt(i));
  }
  out += "]}";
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

bool playChime(uint8_t chime, uint8_t repeats, float factor, uint8_t boost) {
  if (boost < kNoBoost) boost = kNoBoost;
  if (boost > kMaxBoost) boost = kMaxBoost;
  bool played = false;
  if (panelPlays()) played = play_on_panel(chime, repeats, factor * boost / 100.0f);
  if (send_chime(chime, repeats, factor, kRoleNotify, boost) && any_media_with(kRoleNotify)) played = true;
  return played;
}

bool testTimer() {
  const uint8_t sound = voice_timers::sound();
  if (sound == voice_timer::kSoundOff) return false;
  if (sound == voice_timer::kSoundBridge) return voice_timers::requestPlaySound(voice_timer::kListenId);
  if (panelPlays()) speaker::stopChime();
  return playChime(sound, 1, 1.0f, voice_timers::boostPercent());
}

String summary(const i18n::Strings& tr) {
  String out;
  if (panelAvailable() && get().panel) out += tr.audio_panel_short;
  const Settings& s = get();
  for (uint8_t i = 0; i < s.count; ++i) {
    if (out.length()) out += " \xC2\xB7 ";
    out += s.speakers[i].name[0] ? s.speakers[i].name : s.speakers[i].entity;
  }
  if (!out.length()) out = tr.audio_none;
  return out;
}

bool testWakeChime(uint8_t chime) {
  if (!timer_chime::isWakeChime(chime)) return false;
  bool played = false;
  if (panelWake()) {
    speaker::stopChime();
    played = play_on_panel(chime, 1, 1.0f);
  }
  if (send_chime(chime, 1, 1.0f, kRoleWake) && any_media_with(kRoleWake)) played = true;
  return played;
}

bool testDuck() {
  bool played = false;
  if (panelPlays()) {
    speaker::stopChime();
    played = play_on_panel(kTestChime, 1, 1.0f);
  }
  if (get().count) {
    char request[kRequestBytes];
    if (buildDuckTestRequest(request, sizeof(request)) && enqueue(request)) played = true;
  }
  return played;
}

void service() {
  send_speakers_when_due();
  // The wake word's sound on the Assist speakers (user 2026-12-12: where the
  // list says, never secretly on the panel): the panel's own plays it right
  // after the word with the microphone closed, at the panel's volume; the
  // media players get it through the Bridge for every wake word.
  const uint8_t wake = get().wake_chime;
  const uint8_t chime = panelWake() && timer_chime::spec(wake) ? wake : speaker::kNoWakeChime;
  const uint8_t volume = percentOf(speaker::volume());
  if (chime != g_applied_wake_chime || volume != g_applied_wake_volume) {
    g_applied_wake_chime = chime;
    g_applied_wake_volume = volume;
    speaker::setWakeChime(chime, volume / 100.0f);
  }
  const uint32_t heard = speaker::wakeWordsHeard();
  if (heard != g_wake_words_seen) {
    g_wake_words_seen = heard;
    if (wake < timer_chime::kChimeCount && any_media_with(kRoleWake)) {
      const bool sent = send_chime(wake, 1, 1.0f, kRoleWake);
      Serial.printf("%s Wake chime %u %s the wake word speakers\n", kLogPrefix, static_cast<unsigned>(wake),
                    sent ? "sent to" : "not sent to");
    }
  }
}

}  // namespace audio_out
