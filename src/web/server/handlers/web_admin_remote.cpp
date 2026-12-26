#include "src/web/server/handlers/web_admin_remote.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <string.h>

#include <new>

#include "src/core/config/config_manager.h"
#include "src/core/firmware/firmware_version.h"
#include "src/core/memory/psram_bytes.h"
#include "src/devices/device.h"
#include "src/network/mqtt/mqtt_topics.h"
#include "src/network/network_manager.h"
#include "src/tiles/config/grid_layout.h"
#include "src/tiles/config/tile_config.h"
#include "src/video/local_camera/local_camera.h"
#include "src/web/server/web_admin.h"

namespace web_admin_remote {
namespace {

constexpr const char* kLogPrefix = "[Dashboard]";
constexpr size_t kMaxRequestBytes = 62000;
constexpr size_t kIdChars = 16;
// The Bridge asks one after the other; a second one may come in meanwhile.
constexpr uint8_t kWaiting = 4;
// Up to here an answer goes out like any state; a longer one as a stream.
constexpr size_t kShortAnswer = 4096;
constexpr uint32_t kSendWithinMs = 15000;

void info(WebAdminServer& admin);

struct Route {
  const char* path;
  HTTPMethod method;
  void (*run)(WebAdminServer&);
  bool changes;
};

template <void (WebAdminServer::*Handler)()>
void run(WebAdminServer& admin) {
  (admin.*Handler)();
}
// Flash work that a running camera stream has to wait for (web_admin.cpp).
template <void (WebAdminServer::*Handler)()>
void store(WebAdminServer& admin) {
  local_camera::ScopedStorageHold hold;
  (admin.*Handler)();
}

constexpr Route kRoutes[] = {
    {"/api/dashboard", HTTP_GET, info, false},
    {"/api/folders", HTTP_GET, run<&WebAdminServer::handleGetFolders>, false},
    {"/api/tiles", HTTP_GET, run<&WebAdminServer::handleGetTiles>, false},
    {"/api/layouts", HTTP_GET, run<&WebAdminServer::handleGetLayouts>, false},
    {"/api/screensaver", HTTP_GET, run<&WebAdminServer::handleGetScreensaver>, false},
    {"/api/screenshot", HTTP_POST, run<&WebAdminServer::handleCreateScreenshot>, false},
    {"/api/tiles", HTTP_POST, store<&WebAdminServer::handleSaveTiles>, true},
    {"/api/tiles/move", HTTP_POST, store<&WebAdminServer::handleMoveTile>, true},
    {"/api/layouts", HTTP_POST, store<&WebAdminServer::handleSaveLayouts>, true},
    {"/api/screensaver", HTTP_POST, store<&WebAdminServer::handleSaveScreensaver>, true},
};

struct Request {
  char id[kIdChars + 1];
  const Route* route;
  String form;
};

// The requests that wait, oldest first.
Request* g_waiting[kWaiting] = {};
// The answer on its way: the network worker reads these bytes until it is done.
PsramBytes g_answer;
String g_answer_topic;
bool g_sending = false;
uint32_t g_answer_ms = 0;
uint32_t g_log_ms = 0;

bool log_due() {
  const uint32_t now = millis();
  if (g_log_ms && now - g_log_ms < 10000) return false;
  g_log_ms = now | 1U;
  return true;
}

void info(WebAdminServer& admin) {
  JsonDocument doc;
  doc["success"] = true;
  doc["model"] = Device::displayName();
  doc["firmware"] = FW_VERSION;
  doc["layout"] = grid_layout::key(grid_layout::active());
  doc["cols"] = tilePlaceCols();
  doc["rows"] = tilePlaceRows();
  doc["slots"] = TILES_PER_GRID;
  doc["changes"] = configManager.getConfig().ha_setup;
  JsonArray screen = doc["screen"].to<JsonArray>();
  screen.add(Device::kScreenWidth);
  screen.add(Device::kScreenHeight);
  JsonObject grids = doc["grids"].to<JsonObject>();
  for (uint8_t i = 0; i < grid_layout::kLayoutCount; ++i) {
    const grid_layout::Layout layout = grid_layout::from_index(i);
    const grid_layout::Shown shown = grid_layout::layout_grid(layout);
    JsonArray grid = grids[grid_layout::key(layout)].to<JsonArray>();
    grid.add(shown.cols);
    grid.add(shown.rows + (shown.half_row ? 0.5f : 0.0f));
  }
  String json;
  serializeJson(doc, json);
  admin.server.send(200, "application/json", json);
}

void refuse(const char* id, int status, const char* error) {
  String answer = String(status) + " application/json\n{\"success\":false,\"error\":\"" + error + "\"}";
  networkManager.mqttEnqueuePublish((mqttTopics.deviceBase() + "/stat/dashboard/" + id).c_str(), answer.c_str(), false);
}

bool valid_id(const char* id) {
  if (!id || strlen(id) != kIdChars) return false;
  for (const char* c = id; *c; ++c) {
    if (!((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'f'))) return false;
  }
  return true;
}

// An answer is out, or never will be.
void forget_answer() {
  g_answer.reset();
  g_answer_topic = String();
  g_sending = false;
}

// The answer to the network worker: once, and then until it has read it.
void send_step() {
  using Result = HomeTilesNetworkManager::StreamPublishResult;
  if (g_sending) {
    if (networkManager.mqttStreamPublishWait(0, false) == Result::Pending) return;
    forget_answer();
    return;
  }
  if (g_answer.size() <= kShortAnswer) {
    networkManager.mqttEnqueuePublish(g_answer_topic.c_str(), g_answer.data(), g_answer.size(), false);
    forget_answer();
    return;
  }
  // The built-in camera's still picture uses the same way, one at a time.
  g_sending = networkManager.mqttStreamPublishSubmit(g_answer_topic.c_str(), g_answer.data(), g_answer.size(),
                                                     millis() + kSendWithinMs);
  if (!g_sending && millis() - g_answer_ms >= kSendWithinMs) {
    Serial.printf("%s Answer of %u bytes not sent\n", kLogPrefix, static_cast<unsigned>(g_answer.size()));
    forget_answer();
  }
}

}  // namespace

const char* commandTopic() {
  static String topic;
  if (!mqttTopics.deviceBase().length()) return nullptr;
  topic = mqttTopics.deviceBase() + "/cmnd/dashboard";
  return topic.c_str();
}

bool handleMqttMessage(const char* topic, const uint8_t* payload, size_t length) {
  const char* own = commandTopic();
  if (!own || !topic || strcmp(topic, own) != 0) return false;
  if (!networkManager.linkConfigured()) {
    if (log_due()) Serial.printf("%s Request ignored: only over the direct link\n", kLogPrefix);
    return true;
  }
  JsonDocument doc;
  if (!payload || length == 0 || length > kMaxRequestBytes ||
      deserializeJson(doc, payload, length) != DeserializationError::Ok || doc["v"] != 1 ||
      !valid_id(doc["id"].as<const char*>())) {
    if (log_due()) Serial.printf("%s Request ignored: invalid (%u bytes)\n", kLogPrefix, static_cast<unsigned>(length));
    return true;
  }
  const char* id = doc["id"].as<const char*>();
  const char* path = doc["p"] | "";
  const HTTPMethod method = strcmp(doc["m"] | "GET", "POST") == 0 ? HTTP_POST : HTTP_GET;
  const Route* route = nullptr;
  for (const Route& known : kRoutes) {
    if (known.method == method && strcmp(known.path, path) == 0) route = &known;
  }
  if (!route) {
    refuse(id, 404, "Not available from Home Assistant");
    return true;
  }
  if (route->changes && !configManager.getConfig().ha_setup) {
    refuse(id, 403, "Changes from Home Assistant are switched off");
    return true;
  }
  for (Request*& place : g_waiting) {
    if (place) continue;
    place = new (std::nothrow) Request();
    if (!place) break;
    memcpy(place->id, id, kIdChars + 1);
    place->route = route;
    place->form = doc["q"] | "";
    return true;
  }
  refuse(id, 503, "Busy");
  return true;
}

void service(WebAdminServer& admin) {
  if (g_answer_topic.length()) {
    send_step();
    return;
  }
  Request* request = g_waiting[0];
  if (!request) return;
  for (uint8_t i = 1; i < kWaiting; ++i) g_waiting[i - 1] = g_waiting[i];
  g_waiting[kWaiting - 1] = nullptr;

  const uint32_t started_ms = millis();
  admin.server.answer(request->route->method, request->route->path, request->form, g_answer,
                      [&]() { request->route->run(admin); });
  g_answer_ms = millis();
  if (request->route->changes || g_answer.failed() || g_answer_ms - started_ms >= 200) {
    Serial.printf("%s %s %s: %.3s, %u bytes in %lu ms\n", kLogPrefix, request->route->method == HTTP_POST ? "POST" : "GET",
                  request->route->path, g_answer.size() >= 3 ? reinterpret_cast<const char*>(g_answer.data()) : "-",
                  static_cast<unsigned>(g_answer.size()), static_cast<unsigned long>(g_answer_ms - started_ms));
  }
  if (g_answer.failed() || g_answer.size() == 0) {
    refuse(request->id, 500, g_answer.failed() ? "Out of memory" : "No answer");
    forget_answer();
  } else {
    g_answer_topic = mqttTopics.deviceBase() + "/stat/dashboard/" + request->id;
    send_step();
  }
  delete request;
}

}  // namespace web_admin_remote
