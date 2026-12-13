#include "src/web/server/web_admin.h"

#include "src/audio/audio_out.h"
#include "src/audio/timer_chime.h"
#include "src/core/config/config_manager.h"
#include "src/core/i18n/i18n.h"
#include "src/ui/navigation/view_navigation.h"
#include "src/ui/status/message_settings.h"
#include "src/ui/status/panel_messages.h"
#include "src/web/server/handlers/web_admin_handler_utils.h"

namespace {

// The page's whole state: the settings, whether the panel has a speaker and
// the messages on the status card right now. Texts are data; every label
// comes from the central translations.
// One view a rule can open; a camera's full screen says so in the display
// language.
void append_target(const char* id, const char* label, bool full, void* context) {
  String& json = *static_cast<String*>(context);
  if (json.charAt(json.length() - 1) != '[') json += ',';
  json += "{\"id\":\"";
  json += id;
  json += "\",\"label\":\"";
  String shown = label;
  if (full) {
    shown += " (";
    shown += i18n::strings(configManager.getConfig().language).camera_view_full_screen;
    shown += ')';
  }
  web_admin_handlers::appendJsonEscaped(json, shown);
  json += "\"}";
}

void append_state_json(String& json) {
  // A sound can play: the panel's own speaker or a media player on the
  // Audio page (audio_out.h).
  json += "{\"success\":true,\"speaker\":";
  json += audio_out::anyOutput() ? "true" : "false";
  // The views a rule can open (view_navigation.h); "ready" is false while
  // the panel still collects them after a start or a change.
  json += ",\"targets\":{\"ready\":";
  json += viewNavigationTargetsReady() ? "true" : "false";
  json += ",\"list\":[";
  viewNavigationForEachTarget(append_target, &json);
  json += "]}";
  json += ",\"settings\":";
  message_settings::appendJson(json);
  json += ",\"messages\":[";
  const uint8_t count = panel_messages::count();
  for (uint8_t i = 0; i < count; ++i) {
    panel_message::Message message;
    if (!panel_messages::at(i, &message)) continue;
    if (json.charAt(json.length() - 1) != '[') json += ',';
    json += "{\"id\":\"";
    json += message.id;
    json += "\",\"text\":\"";
    web_admin_handlers::appendJsonEscaped(json, String(message.text));
    json += "\",\"icon\":\"";
    json += message.icon;
    json += "\",\"age\":";
    json += String(static_cast<unsigned long>(message.age_s));
    json += ",\"src\":";
    json += String(static_cast<unsigned>(message.source));
    if (message.has_color) {
      char color[8];
      snprintf(color, sizeof(color), "%06lX", static_cast<unsigned long>(message.color & 0xFFFFFFu));
      json += ",\"color\":\"";
      json += color;
      json += '"';
    }
    json += '}';
  }
  json += "]}";
}

// A strict integer inside [min_value, max_value].
bool read_number(WebServer& server, const char* name, long min_value, long max_value, long* out) {
  String text = server.arg(name);
  text.trim();
  if (!text.length() || text.length() > 4) return false;
  for (size_t i = 0; i < text.length(); ++i) {
    if (!isDigit(text[i])) return false;
  }
  const long value = text.toInt();
  if (value < min_value || value > max_value) return false;
  *out = value;
  return true;
}

void send_state(WebServer& server) {
  String json;
  json.reserve(2048);
  append_state_json(json);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", json);
}

}  // namespace

// GET returns the Notifications page's state; POST with a JSON body stores
// the whole settings object (message_settings::applyJson) and returns the
// state again.
void WebAdminServer::handleNotifications() {
  webAdminMarkActivity();
  if (server.method() == HTTP_POST) {
    const String body = server.arg("plain");
    const char* error = nullptr;
    if (!message_settings::applyJson(body.c_str(), body.length(), &error)) {
      Serial.printf("[Messages] Settings rejected: %s\n", error ? error : "unknown");
      web_admin_handlers::sendJsonError(server, 400, "Invalid notification settings");
      return;
    }
  }
  send_state(server);
}

// POST action=test shows the test message; with text=<text> it is a rule's
// message as its fields stand (icon=<mdi>, color=<RRGGBB>, fill=1, quiet=1).
// With sound=<0|1> it is a whole rule: message=0 leaves its message out,
// chime=<n> is its own sound, open=<view> and close=<seconds> its view.
// action=clear removes every
// message, action=dismiss&id=<id> one, action=preview&chime=<n>&volume=<0-100>
// plays a sound once.
void WebAdminServer::handleNotificationAction() {
  webAdminMarkActivity();
  const String action = server.arg("action");
  if (action == "test") {
    const String text = server.arg("text");
    const String icon = server.arg("icon");
    const String color = server.arg("color");
    if (text.length() > panel_message::kMaxTextBytes || (icon.length() && !panel_message::validIcon(icon.c_str()))) {
      web_admin_handlers::sendJsonError(server, 400, "Invalid test message");
      return;
    }
    uint32_t rgb = 0;
    const bool has_color = panel_message::parseColor(color.c_str(), &rgb);
    if (color.length() && !has_color) {
      web_admin_handlers::sendJsonError(server, 400, "Invalid test message");
      return;
    }
    const bool whole_rule = server.hasArg("sound");
    const String open = server.arg("open");
    long own_chime = panel_message::kRuleChimeDefault;
    long close_s = 0;
    if (whole_rule &&
        ((open.length() && !panel_message::validOpenTarget(open.c_str())) ||
         (server.hasArg("chime") && !read_number(server, "chime", 0, timer_chime::kTimerChimeCount - 1, &own_chime)) ||
         (server.hasArg("close") &&
          !read_number(server, "close", 0, static_cast<long>(panel_message::kMaxRuleCloseSeconds), &close_s)))) {
      web_admin_handlers::sendJsonError(server, 400, "Invalid test rule");
      return;
    }
    // A whole rule plays its own sound (testRule): its message comes quiet.
    if (!whole_rule || server.arg("message") != "0") {
      panel_messages::showTest(
          text.length() ? text.c_str() : i18n::strings(configManager.getConfig().language).notify_test_text,
          icon.c_str(), has_color, rgb, has_color && server.arg("fill") == "1",
          whole_rule || server.arg("quiet") == "1");
    }
    if (whole_rule && !message_settings::testRule(server.arg("sound") == "1", static_cast<int8_t>(own_chime),
                                                  open.c_str(), static_cast<uint16_t>(close_s))) {
      web_admin_handlers::sendJsonError(server, 409, "View is not available");
      return;
    }
  } else if (action == "clear") {
    panel_messages::clearAll();
  } else if (action == "dismiss") {
    const String id = server.arg("id");
    if (!panel_message::validId(id.c_str())) {
      web_admin_handlers::sendJsonError(server, 400, "Invalid message id");
      return;
    }
    panel_messages::dismiss(id.c_str());
  } else if (action == "preview") {
    long chime = 0;
    long volume = 0;
    if (!read_number(server, "chime", 0, timer_chime::kTimerChimeCount - 1, &chime) ||
        !read_number(server, "volume", 0, 100, &volume)) {
      web_admin_handlers::sendJsonError(server, 400, "Invalid sound value");
      return;
    }
    if (!message_settings::preview(static_cast<uint8_t>(chime), static_cast<uint8_t>(volume))) {
      web_admin_handlers::sendJsonError(server, 409, "Speaker is not available");
      return;
    }
  } else {
    web_admin_handlers::sendJsonError(server, 400, "Unknown action");
    return;
  }
  send_state(server);
}
