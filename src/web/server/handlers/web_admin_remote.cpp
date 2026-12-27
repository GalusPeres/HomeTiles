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
#include "src/ui/navigation/view_navigation.h"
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
// A finished answer stays this long: a question may come again when its answer
// got lost, and is answered again then, not done again.
constexpr uint32_t kKeepAnswerMs = 30000;
// A page that shall show: until it is there, and then until its graphs and
// pictures are drawn too, for a screenshot.
constexpr uint32_t kShowWithinMs = 10000;
constexpr uint32_t kShownForMs = 1500;

void info(WebAdminServer& admin);
void show_page(WebAdminServer& admin);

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
    {"/api/tiles/together", HTTP_POST, store<&WebAdminServer::handleSaveTilesTogether>, true},
    {"/api/layouts", HTTP_POST, store<&WebAdminServer::handleSaveLayouts>, true},
    {"/api/screensaver", HTTP_POST, store<&WebAdminServer::handleSaveScreensaver>, true},
    {"/api/dashboard/show", HTTP_POST, show_page, true},
};

struct Request {
  char id[kIdChars + 1];
  const Route* route;
  String form;
  // Several tiles at once: a form for each, a line each
  // (handleSaveTilesTogether). One long text lies in PSRAM, forty short ones
  // would take a P4's internal RAM.
  String tiles;
  // A page that shall show (show_page_done).
  bool begun = false;
  bool shown = false;
  uint32_t begun_ms = 0;
  uint32_t shown_ms = 0;
};

// The requests that wait, oldest first.
Request* g_waiting[kWaiting] = {};
// The last answer, on its way or kept: the network worker reads these bytes
// until it is done.
PsramBytes g_answer;
char g_answer_id[kIdChars + 1] = "";
bool g_answering = false;
bool g_sending = false;
uint32_t g_answer_ms = 0;
uint32_t g_log_ms = 0;
// The tiles of the request running now.
const String* g_tiles = nullptr;
#ifdef HOMETILES_BETA_BUILD
// What the last change took, for whoever measures over Home Assistant.
String g_last;
#endif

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
  // Several tiles of a page with one save, and a page brought up on request.
  doc["together"] = true;
  // The same id again is the same question (kKeepAnswerMs).
  doc["resend"] = true;
#ifdef HOMETILES_BETA_BUILD
  if (g_last.length()) doc["last"] = g_last;
#endif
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

// The page a request names, and whether a PIN keeps it or a page on the way.
bool page_of(const String& text, uint16_t& folder, bool& locked) {
  char* end = nullptr;
  const unsigned long number = strtoul(text.c_str(), &end, 10);
  if (end == text.c_str() || *end || number > 0xFFFE || !tileConfig.folderExists(static_cast<uint16_t>(number))) return false;
  folder = static_cast<uint16_t>(number);
  locked = false;
  uint16_t at = folder;
  for (size_t depth = 0; at != 0 && depth < 64; ++depth) {
    if (tileConfig.isFolderPinEnabled(at)) locked = true;
    const FolderEntry* entry = tileConfig.getFolder(at);
    if (!entry || entry->parent_id == at) break;
    at = entry->parent_id;
  }
  return true;
}

// Brings the page up and tells how it went. The View select of Home Assistant
// does the same by a message, but the panel drops that one while its list of
// views is new, as after every changed tile: the screenshot then showed the
// page before (user 2026-12-27).
void show_page(WebAdminServer& admin) {
  uint16_t folder = 0;
  bool locked = false;
  const char* error = nullptr;
  if (!page_of(admin.server.arg("folder"), folder, locked)) error = "Folder not found";
  else if (viewNavigationPageShown(folder)) error = nullptr;
  else error = locked ? "A PIN keeps this page" : "The page did not come up";
  admin.server.send(error ? 409 : 200, "application/json",
                    error ? String("{\"success\":false,\"error\":\"") + error + "\"}"
                          : String("{\"success\":true,\"folder\":") + String(folder) + "}");
}

// Nothing more to wait for: the page shows, or will not.
bool show_page_done(Request& request) {
  const uint32_t now = millis();
  const bool first = !request.begun;
  if (first) request.begun_ms = now;
  request.begun = true;
  // "folder=<number>", the only thing in it.
  uint16_t folder = 0;
  bool locked = false;
  if (!request.form.startsWith("folder=") || !page_of(request.form.substring(7), folder, locked)) return true;
  if (viewNavigationPageShown(folder)) {
    if (first) return true;  // It showed before.
    if (!request.shown) request.shown_ms = now;
    request.shown = true;
    return now - request.shown_ms >= kShownForMs;
  }
  request.shown = false;
  if (locked || now - request.begun_ms >= kShowWithinMs) return true;
  viewNavigationBringPage(folder);
  return false;
}

bool valid_id(const char* id) {
  if (!id || strlen(id) != kIdChars) return false;
  for (const char* c = id; *c; ++c) {
    if (!((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'f'))) return false;
  }
  return true;
}

void forget_answer() {
  g_answer.reset();
  g_answer_id[0] = '\0';
  g_answering = false;
}

// The answer to the network worker, until it is out: a full queue, another
// stream or a connection that ended under it only cost time.
void send_step() {
  using Result = HomeTilesNetworkManager::StreamPublishResult;
  if (g_sending) {
    const Result result = networkManager.mqttStreamPublishWait(0, false);
    if (result == Result::Pending) return;
    g_sending = false;
    g_answering = result != Result::Sent;
  } else {
    const String topic = mqttTopics.deviceBase() + "/stat/dashboard/" + g_answer_id;
    if (g_answer.size() <= kShortAnswer) {
      g_answering = !networkManager.mqttEnqueuePublish(topic.c_str(), g_answer.data(), g_answer.size(), false);
    } else {
      // The built-in camera's still picture uses the same way, one at a time.
      g_sending = networkManager.mqttStreamPublishSubmit(topic.c_str(), g_answer.data(), g_answer.size(),
                                                         millis() + kSendWithinMs);
      if (g_sending) return;
    }
  }
  if (g_answering && millis() - g_answer_ms >= kSendWithinMs) {
    Serial.printf("%s Answer of %u bytes not sent\n", kLogPrefix, static_cast<unsigned>(g_answer.size()));
    g_answering = false;
  }
}

// The same question came before: its answer is still to come, or goes out
// once more. Never the change itself: that was done.
bool asked_before(const char* id) {
  for (const Request* request : g_waiting) {
    if (request && strcmp(request->id, id) == 0) return true;
  }
  if (strcmp(g_answer_id, id) != 0) return false;
  if (!g_answering) {
    Serial.printf("%s Asked again, the answer goes out again\n", kLogPrefix);
    g_answering = true;
    g_answer_ms = millis();
  }
  return true;
}

}  // namespace

void noteTimes(const char* what) {
#ifdef HOMETILES_BETA_BUILD
  g_last = what;
#else
  (void)what;
#endif
}

const String& tileForms() {
  static const String none;
  return g_tiles ? *g_tiles : none;
}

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
  if (asked_before(id)) return true;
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
    place->tiles = doc["t"] | "";
    return true;
  }
  refuse(id, 503, "Busy");
  return true;
}

void service(WebAdminServer& admin) {
  if (g_answering) {
    send_step();
    return;
  }
  if (g_answer.size() && millis() - g_answer_ms >= kKeepAnswerMs) forget_answer();
  Request* request = g_waiting[0];
  if (!request) return;
  if (request->route->run == show_page && !show_page_done(*request)) return;
  for (uint8_t i = 1; i < kWaiting; ++i) g_waiting[i - 1] = g_waiting[i];
  g_waiting[kWaiting - 1] = nullptr;

  const uint32_t started_ms = millis();
  g_answer.reset();
  memcpy(g_answer_id, request->id, sizeof(g_answer_id));
  g_tiles = &request->tiles;
  admin.server.answer(request->route->method, request->route->path, request->form, g_answer,
                      [&]() { request->route->run(admin); });
  g_tiles = nullptr;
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
    g_answering = true;
    send_step();
  }
  delete request;
}

}  // namespace web_admin_remote
