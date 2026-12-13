#include "src/web/server/web_admin.h"

#include "src/audio/audio_out.h"
#include "src/ui/timers/voice_timers.h"
#include "src/web/server/handlers/web_admin_handler_utils.h"

namespace {

void send_state(WebServer& server) {
  String json;
  json.reserve(1024);
  json += "{\"success\":true,\"audio\":";
  audio_out::appendJson(json);
  json += '}';
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", json);
}

}  // namespace

// The Audio page (audio_out.h). GET returns its state; POST with a JSON body
// stores the whole settings object (audio_out::applyJson) and returns the
// state again.
void WebAdminServer::handleAudio() {
  webAdminMarkActivity();
  if (server.method() == HTTP_POST) {
    const String body = server.arg("plain");
    const char* error = nullptr;
    if (!audio_out::applyJson(body.c_str(), body.length(), &error)) {
      Serial.printf("[Audio] Settings rejected: %s\n", error ? error : "unknown");
      web_admin_handlers::sendJsonError(server, 400, "Invalid audio settings");
      return;
    }
  } else {
    // The page opened: the Bridge lists the user's own timer sounds again
    // (the page asks once more a moment later).
    voice_timers::requestFiles();
  }
  send_state(server);
}

// POST target=<panel|media_player.x>&volume=<0-100>: the Listen button's
// test chime once on that speaker.
void WebAdminServer::handleAudioTest() {
  webAdminMarkActivity();
  const String target = server.arg("target");
  // The voice assistant's Listen: target=wake&chime=<id>.
  if (target == "wake") {
    String chime_text = server.arg("chime");
    chime_text.trim();
    // A wake sound id (timer_chime.h).
    bool digits = chime_text.length() > 0 && chime_text.length() <= 3;
    for (size_t i = 0; digits && i < chime_text.length(); ++i) digits = isDigit(chime_text[i]);
    const long chime = digits && chime_text.toInt() <= 0xFF ? chime_text.toInt() : -1;
    if (chime < 0 || !audio_out::testWakeChime(static_cast<uint8_t>(chime))) {
      web_admin_handlers::sendJsonError(server, 409, "Speaker is not available");
      return;
    }
    send_state(server);
    return;
  }
  // The Timer row's Listen: target=timer_sound, the stored timer sound once
  // (the bare word timer is an icon name to tools/generate-icon-files.mjs).
  if (target == "timer_sound") {
    if (!audio_out::testTimer()) {
      web_admin_handlers::sendJsonError(server, 409, "Speaker is not available");
      return;
    }
    send_state(server);
    return;
  }
  // The lowering's Test: target=lower.
  if (target == "lower") {
    if (!audio_out::testDuck()) {
      web_admin_handlers::sendJsonError(server, 409, "Speaker is not available");
      return;
    }
    send_state(server);
    return;
  }
  String volume_text = server.arg("volume");
  volume_text.trim();
  bool digits = volume_text.length() > 0 && volume_text.length() <= 3;
  for (size_t i = 0; digits && i < volume_text.length(); ++i) digits = isDigit(volume_text[i]);
  const long volume = digits ? volume_text.toInt() : -1;
  if (!target.length() || volume < 0 || volume > 100) {
    web_admin_handlers::sendJsonError(server, 400, "Invalid audio test");
    return;
  }
  if (!audio_out::test(target.c_str(), static_cast<uint8_t>(volume))) {
    web_admin_handlers::sendJsonError(server, 409, "Speaker is not available");
    return;
  }
  send_state(server);
}
