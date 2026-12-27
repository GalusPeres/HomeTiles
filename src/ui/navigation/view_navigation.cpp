#include "src/ui/navigation/view_navigation.h"
#include "src/ui/navigation/view_protocol.h"
#include "src/ui/ui_manager.h"
#include "src/ui/tabs/settings/settings_screen.h"
#include "src/ui/tabs/settings/tab_settings.h"
#include "src/ui/tabs/tiles/tab_tiles_unified.h"
#include "src/ui/tabs/tiles/home_bar.h"
#include "src/ui/popups/camera/camera_popup.h"
#include "src/ui/popups/light/light_popup.h"
#include "src/ui/popups/sensor/sensor_popup.h"
#include "src/ui/popups/weather/weather_popup.h"
#include "src/ui/popups/energy/energy_popup.h"
#include "src/ui/popups/media/media_popup.h"
#include "src/ui/popups/climate/climate_popup.h"
#include "src/ui/popups/cover/cover_popup.h"
#include "src/ui/popups/device/device_popup.h"
#include "src/ui/popups/vacuum/vacuum_popup.h"
#include "src/ui/popups/calendar/calendar_popup.h"
#include "src/ui/popups/pin/pin_popup.h"
#include "src/ui/timers/timer_ui.h"
#include "src/tiles/runtime/tile_icon_source.h"
#include "src/ui/screensaver/image_screensaver.h"
#include "src/core/power/power_manager.h"
#include "src/core/display/display_manager.h"
#include "src/core/config/config_manager.h"
#include "src/core/i18n/i18n.h"
#include "src/network/network_manager.h"
#include "src/network/mqtt/mqtt_topics.h"
#include "src/network/bridge/ha_bridge_config.h"
#include <ArduinoJson.h>
#include <esp_random.h>
#include <memory>
#include <vector>

namespace {
constexpr size_t kMaxFolders = 128;
// camera: the tile also has a full-screen target ("full:<id>", #65).
struct Target { uint16_t id; uint16_t folder; bool camera; };
std::vector<Target, PsramAllocator<Target>> targets;
// The targets' names as the catalog shows them, without the id suffix: the
// Web Admin lists them for a notification rule's view.
std::vector<String> target_labels;
std::vector<uint16_t> folder_ids;
char session[33] = {};
hometiles_view::CommandGate gate;
uint32_t catalog_revision = 0;
size_t catalog_page = 0;
bool catalog_complete = false;
uint32_t last_catalog_ms = 0;
uint32_t last_state_ms = 0;
String last_state_key;
// The catalog's Home name (catalogHomeName): the Bridge keeps a catalog until
// its revision changes (#72), so a new Home title publishes it again.
String catalog_home;
String popup_entity;
String command_topic;
String refresh_topic;
String state_topic;
lv_obj_t* popup_card = nullptr;
uint16_t popup_source = 0;
bool remote_opening = false;
struct Pending {
  bool active = false;
  uint16_t folder = 0;
  uint16_t tile = 0;
  uint32_t revision = 0;
  uint32_t started = 0;
  uint16_t waiting_folder = 0;
  uint16_t previous_folder = 0;
  bool waiting = false;
  bool pin = false;
  // The camera tile's popup opens straight in full screen.
  bool full = false;
  size_t step = 0;
  std::vector<uint16_t> path;
} pending;
// A view the panel opened itself (a notification rule) and takes away again.
struct AutoClose {
  bool active = false;
  uint32_t opened_ms = 0;
  uint32_t after_ms = 0;
  uint16_t folder = 0;
  uint16_t tile = 0;
  // The folder that showed before.
  uint16_t back_folder = 0;
} auto_close;

String topic(const char* suffix) {
  return mqttTopics.deviceBase() + suffix;
}

bool popupSupported(const Tile& tile) {
  if (!tile.sensor_entity.length()) return false;
  // A tile set to open no popup (#158) is no popup target either.
  if (getTilePopupOpenMode(tile) == TILE_POPUP_OPEN_NEVER) return false;
  switch (tile.type) {
    case TILE_NUMBER: case TILE_SELECT: case TILE_DATETIME:
    case TILE_SENSOR: case TILE_BINARY_SENSOR: case TILE_SWITCH:
    case TILE_WEATHER: case TILE_ENERGY: case TILE_MEDIA:
    case TILE_CLIMATE: case TILE_COVER:
    case TILE_CALENDAR:
    case TILE_LOCK: case TILE_ALARM: case TILE_FAN: case TILE_VACUUM: return true;
    // A Camera tile can show an image entity's picture (types/camera/
    // picture.h), which has no popup yet.
    case TILE_CAMERA: return !tile.sensor_entity.startsWith("image.");
    default: return false;
  }
}

bool fullScreenSupported(const Tile& tile) {
  return tile.type == TILE_CAMERA && popupSupported(tile);
}

// The View select's screensaver (#176) for a Bridge that knows the target.
bool screensaverTarget() { return haBridgeConfig.supportsViewScreensaver(); }

String folderTarget(uint16_t folder) {
  return folder == TileConfig::rootFolderId() ? String("home")
                                             : "folder:" + String(folder);
}

String boundedLabel(const String& title, size_t bytes, bool suffix = false) {
  // Keep visual title wrapping out of HA Select options, where line breaks
  // would invalidate the whole editable list. Preserve the stored title.
  String value;
  for (size_t i = 0; i < title.length(); ++i) {
    const char c = title[i];
    if (c == '\r' || c == '\n') {
      if (value.length() && value[value.length() - 1] != ' ') value += ' ';
    } else {
      value += c;
    }
  }
  if (value.length() <= bytes) return value;
  size_t start = suffix ? value.length() - bytes : 0;
  size_t end = suffix ? value.length() : bytes;
  // Keep complete UTF-8 characters when limiting MQTT option labels.
  while (start < end && (static_cast<uint8_t>(value[start]) & 0xc0) == 0x80) ++start;
  while (end > start && end < value.length() &&
         (static_cast<uint8_t>(value[end]) & 0xc0) == 0x80) --end;
  return value.substring(start, end);
}

// The catalog's labels name views for Home Assistant automations, so they never
// follow the display language (Bridge #20: a script selecting "Home" failed once
// the display was set to Polish): the English of the central tables, and Home
// under its own title when it has one (the head bar's, home_bar::home_title).
const char* catalogHomeName() {
  return home_bar::home_title(i18n::strings("en").home);
}

String folderLabel(uint16_t folder) {
  String label;
  for (size_t depth = 0; depth < kMaxFolders; ++depth) {
    const FolderEntry* entry = tileConfig.getFolder(folder);
    if (!entry) return String();
    const String name = folder == 0 ? String(catalogHomeName()) : String(entry->name);
    label = label.length() ? name + " / " + label : name;
    // Keep MQTT pages bounded, retaining the closest ancestors and unique ID.
    label = boundedLabel(label, 150, true);
    if (folder == 0) return label;
    if (entry->parent_id == folder) return String();
    folder = entry->parent_id;
  }
  return String();
}

void forgetPopup(lv_event_t* event) {
  if (lv_event_get_target(event) == popup_card) popup_card = nullptr;
}

// A Camera tile set to open in full screen hides the popup card while its
// full screen shows (camera_popup.cpp shell_skipped): the popup is still open.
bool popupShown() {
  if (!popup_card) return false;
  return !lv_obj_has_flag(popup_card, LV_OBJ_FLAG_HIDDEN) || camera_popup_is_visible();
}

void cancelPending() {
  if (pending.waiting) tiles_cancel_folder_switch(pending.waiting_folder);
  pending.active = false;
  pending.waiting = false;
  pending.full = false;
  pending.path.clear();
}

// A new Home title counts as a view change (#72): the catalog goes out again
// with it under a new revision, and commands for the old revision are refused.
// The display language changes no label (catalogHomeName).
void serviceHomeTitle() {
  const char* home = catalogHomeName();
  if (catalog_home == home) return;
  if (catalog_home.length()) tileConfig.noteViewLabelsChanged();
  catalog_home = home;
}

void startCatalog() {
  catalog_revision = tileConfig.viewRevision();
  catalog_page = 0;
  catalog_complete = false;
  targets.clear();
  target_labels.clear();
  folder_ids.clear();
  for (const auto& folder : tileConfig.getFolders()) {
    if (folder_ids.size() == kMaxFolders) break;
    folder_ids.push_back(folder.id);
  }
}

void serviceCatalog(uint32_t now) {
  if (catalog_revision != tileConfig.viewRevision()) startCatalog();
  if (catalog_complete || camera_popup_is_busy() || now - last_catalog_ms < 250) return;
  last_catalog_ms = now;
  if (catalog_page >= folder_ids.size()) {
    catalog_complete = true;
    return;
  }
  const uint16_t folder = folder_ids[catalog_page];
  auto grid = std::unique_ptr<TileGridConfig>(new (std::nothrow) TileGridConfig());
  if (!grid || !tileConfig.loadFolderGrid(folder, *grid)) return;
  if (catalog_revision != tileConfig.viewRevision()) { startCatalog(); return; }
  const String path = folderLabel(folder);
  if (!path.length()) return;
  size_t cameras = 0;
  for (const Tile& tile : grid->tiles) {
    if (tile.view_id && fullScreenSupported(tile)) ++cameras;
  }
  DynamicJsonDocument doc(2048 + (TILES_PER_GRID + cameras) * 384);
  doc["session"] = session;
  doc["revision"] = catalog_revision;
  doc["page"] = catalog_page;
  doc["pages"] = folder_ids.size();
  JsonArray options = doc.createNestedArray("targets");
  JsonObject page = options.createNestedObject();
  page["id"] = folderTarget(folder);
  page["label"] = folder == 0 ? path : path + " [f:" + String(folder) + "]";
  // The screensaver beside Home (#176). English like Home's name; an unknown
  // id would make older Bridges drop the whole page (screensaverTarget).
  if (folder == TileConfig::rootFolderId() && screensaverTarget()) {
    JsonObject saver = options.createNestedObject();
    saver["id"] = "screensaver";
    saver["label"] = "Screensaver";
  }
  // A camera tile also opens straight in full screen (#65, doorbell
  // automations). A key of its own: Bridges before v0.9.0b27 ignore it, while
  // an unknown id in "targets" would make them drop the whole page.
  JsonArray full_options = doc.createNestedArray("full_targets");
  // English like Home's name: no label follows the display language.
  const char* full_text = i18n::strings("en").camera_view_full_screen;
  for (const Tile& tile : grid->tiles) {
    if (!tile.view_id || !popupSupported(tile)) continue;
    String name = tile.title;
    if (!name.length()) name = haBridgeConfig.findSensorName(tile.sensor_entity);
    if (!name.length()) name = tile.sensor_entity;
    name = boundedLabel(name, 80);
    JsonObject option = options.createNestedObject();
    option["id"] = "tile:" + String(tile.view_id);
    option["label"] = path + " / " + name + " [t:" + String(tile.view_id) + "]";
    if (fullScreenSupported(tile)) {
      JsonObject full = full_options.createNestedObject();
      full["id"] = "full:" + String(tile.view_id);
      full["label"] = path + " / " + name + " (" + full_text + ") [t:" +
                      String(tile.view_id) + "]";
    }
  }
  if (doc.overflowed()) return;
  String payload;
  serializeJson(doc, payload);
  const String destination = topic("/view/catalog/") + String(catalog_page);
  if (!networkManager.mqttEnqueuePublishWithLargeBuffer(
          destination.c_str(), payload.c_str(), true, 1000)) return;
  for (const Tile& tile : grid->tiles) {
    if (tile.view_id && popupSupported(tile)) {
      targets.push_back({tile.view_id, folder, fullScreenSupported(tile)});
      String name = tile.title;
      if (!name.length()) name = haBridgeConfig.findSensorName(tile.sensor_entity);
      if (!name.length()) name = tile.sensor_entity;
      target_labels.push_back(path + " / " + boundedLabel(name, 80));
    }
  }
  ++catalog_page;
}

size_t firstRequiredFolderStep(const std::vector<uint16_t>& path) {
  // The visible folder already passed its access checks. Reuse it for a popup
  // or a descendant, just as a local tile tap does, without returning to Home.
  if (uiManager.activeTab() != 0 || is_pin_popup_visible() ||
      powerManager.isInSleep() || is_image_screensaver_visible() ||
      tiles_folder_switch_pending()) return 0;
  const uint16_t current = tileConfig.getActiveFolderId();
  for (size_t i = 0; i < path.size(); ++i) {
    if (path[i] == current) return i + 1;
  }
  return 0;
}

void servicePending(uint32_t now) {
  if (!pending.active) return;
  if (pending.revision != tileConfig.viewRevision() ||
      now - pending.started > 60000 || !networkManager.isMqttConnected()) {
    cancelPending();
    return;
  }
  if (pending.waiting) {
    if (tiles_folder_switch_pending()) return;
    if (pending.pin && is_pin_popup_visible()) return;
    if (tileConfig.getActiveFolderId() != pending.waiting_folder) {
      cancelPending();
      return;
    }
    pending.waiting = false;
    pending.previous_folder = pending.waiting_folder;
    ++pending.step;
  }
  // A local navigation or lock after the command invalidates the reused path.
  if ((pending.step > 0 &&
       (tileConfig.getActiveFolderId() != pending.previous_folder ||
        uiManager.activeTab() != 0 || tiles_folder_switch_pending())) ||
      is_pin_popup_visible() || powerManager.isInSleep() ||
      is_image_screensaver_visible()) {
    cancelPending();
    return;
  }
  if (pending.step < pending.path.size()) {
    const uint16_t next = pending.path[pending.step];
    const FolderEntry* folder = tileConfig.getFolder(next);
    if (!folder) { cancelPending(); return; }
    pending.previous_folder = tileConfig.getActiveFolderId();
    pending.waiting_folder = next;
    pending.waiting = true;
    pending.pin = tileConfig.isFolderPinEnabled(next);
    // No tile opens this PIN popup: the theme, not the last popup's surface.
    tile_icon_source::open_popup_without_tile();
    uiManager.requestFolderAccess(next, folder->name, folder->icon_name);
    return;
  }
  if (!pending.tile) { cancelPending(); return; }
  if (tileConfig.getActiveFolderId() != pending.folder || uiManager.activeTab() != 0) {
    cancelPending();
    return;
  }
  remote_opening = true;
  camera_popup_open_next_in_full_screen(pending.full);
  const bool opened = tiles_open_view_popup(pending.tile);
  camera_popup_open_next_in_full_screen(false);
  remote_opening = false;
  if (opened) cancelPending();
}

// full: the camera popup shows its full screen (older Bridges ignore it and
// keep showing the tile's popup option).
struct DisplayedView { String current; const char* mode; bool full; };

DisplayedView displayedView() {
  String current;
  const char* mode = "folder";
  bool full = false;
  if (powerManager.isInSleep()) mode = "sleep";
  else if (is_image_screensaver_visible()) {
    mode = "screensaver";
    if (screensaverTarget()) current = "screensaver";
  }
  else if (is_pin_popup_visible()) mode = "pin";
  else if (uiManager.activeTab() != 0) mode = "settings";
  else if (popupShown()) {
    mode = "popup";
    if (popup_source) {
      current = "tile:" + String(popup_source);
      full = camera_popup_is_full_screen();
    }
  } else current = folderTarget(tileConfig.getActiveFolderId());
  return {current, mode, full};
}

// The screensaver now (#176), over whatever shows: a pending path ends and the
// display wakes.
void showScreensaverNow() {
  cancelPending();
  auto_close.active = false;
  powerManager.wakeFromDisplaySleep("screensaver command");
  show_image_screensaver();
}

// Shows the catalog's target `requested` like a tap would: popups close, the
// display wakes, and the folders on the way open step by step (servicePending).
// False when the catalog has no such target.
bool openTarget(const String& requested) {
  if (requested == "screensaver" && screensaverTarget()) {
    showScreensaverNow();
    return true;
  }
  uint16_t folder = 0;
  uint16_t tile_id = 0;
  bool full = false;
  bool found = requested == "home";
  for (uint16_t id : folder_ids) {
    if (requested == folderTarget(id)) { folder = id; found = true; break; }
  }
  for (const Target& target : targets) {
    if (requested == "tile:" + String(target.id)) {
      folder = target.folder; tile_id = target.id; found = true; break;
    }
    if (target.camera && requested == "full:" + String(target.id)) {
      folder = target.folder; tile_id = target.id; full = true; found = true; break;
    }
  }
  if (!found || !tileConfig.folderExists(folder)) return false;
  std::vector<uint16_t> path;
  uint16_t ancestor = folder;
  for (size_t depth = 0; depth < kMaxFolders; ++depth) {
    const FolderEntry* entry = tileConfig.getFolder(ancestor);
    if (!entry) return false;
    path.insert(path.begin(), ancestor);
    if (ancestor == 0) break;
    if (entry->parent_id == ancestor || depth + 1 == kMaxFolders) return false;
    ancestor = entry->parent_id;
  }
  const size_t first_step = firstRequiredFolderStep(path);
  cancelPending();
  auto_close.active = false;
  viewNavigationClosePopups();
  hide_pin_popup();
  timer_ui::hide_popup();
  hide_image_screensaver();
  powerManager.wakeFromDisplaySleep("view command");
  displayManager.resetActivityTimer();
  pending.active = true;
  pending.folder = folder;
  pending.tile = tile_id;
  pending.full = full;
  pending.revision = tileConfig.viewRevision();
  pending.started = millis();
  pending.previous_folder = tileConfig.getActiveFolderId();
  pending.step = first_step;
  pending.path = std::move(path);
  return true;
}

// The view a rule opened goes again once nobody touched the panel for its
// time: its popup closes and the folder that showed before comes back. A
// touch starts the time anew; a view the user left already stays left.
void serviceAutoClose(uint32_t now) {
  if (!auto_close.active || pending.active) return;
  const uint32_t open_ms = now - auto_close.opened_ms;
  const uint32_t untouched_ms = lv_display_get_inactive_time(nullptr);
  if ((open_ms < untouched_ms ? open_ms : untouched_ms) < auto_close.after_ms) return;
  auto_close.active = false;
  if (powerManager.isInSleep() || is_image_screensaver_visible() || is_pin_popup_visible() ||
      uiManager.activeTab() != 0 || tiles_folder_switch_pending()) {
    return;
  }
  if (auto_close.tile && popupShown() && popup_source == auto_close.tile) viewNavigationClosePopups();
  if (popupShown() || tileConfig.getActiveFolderId() != auto_close.folder ||
      auto_close.back_folder == auto_close.folder || !tileConfig.folderExists(auto_close.back_folder)) {
    return;
  }
  uiManager.switchToFolder(auto_close.back_folder);
}

void publishState(uint32_t now) {
  const auto displayed = displayedView();
  const String& current = displayed.current;
  const char* mode = displayed.mode;
  const String key = String(mode) + current + String(displayed.full) + String(catalog_revision) +
                     String(catalog_complete) + String(gate.last_sequence);
  if (key == last_state_key && now - last_state_ms < 5000) return;
  StaticJsonDocument<512> doc;
  doc["session"] = session;
  doc["revision"] = catalog_revision;
  doc["ready"] = catalog_complete;
  doc["current"] = current.length() ? current.c_str() : nullptr;
  doc["mode"] = mode;
  if (displayed.full) doc["full"] = true;
  doc["sequence"] = gate.last_sequence;
  doc["uptime"] = now;
  String payload;
  serializeJson(doc, payload);
  if (networkManager.mqttEnqueuePublish(state_topic.c_str(), payload.c_str(), true)) {
    last_state_key = key;
    last_state_ms = now;
  }
}
}  // namespace

void viewNavigationClosePopups() {
  timer_ui::hide_popup();
  hide_settings_popup();
  hide_camera_popup();
  hide_light_popup();
  hide_sensor_popup();
  hide_weather_popup();
  hide_energy_popup();
  hide_media_popup();
  hide_climate_popup();
  hide_cover_popup();
  hide_calendar_popup();
  hide_device_popup();
  hide_vacuum_popup();
}

// Back to Home after the time without a touch (#163), once per quiet spell:
// popups, the PIN popup and Settings close and the first page shows, like the
// View select's Home. While the display sleeps the return waits for the wake,
// so the panel wakes on Home. An open dialog, text entry or the first-start
// setup in Settings stays, as for the edge swipes; a streaming camera popup
// counts as activity (HomeTiles.ino) and stays too.
void viewNavigationServiceHomeReturn(uint32_t last_activity_ms) {
  static bool handled = false;  // a quiet spell was handled (activity at any ms, 0 too)
  static uint32_t handled_activity_ms = 0;
  static bool due = false;
  const DeviceConfig& cfg = configManager.getConfig();
  if (!cfg.home_return_enabled || cfg.home_return_seconds == 0) {
    due = false;
    return;
  }
  const uint32_t quiet_ms = static_cast<uint32_t>(cfg.home_return_seconds) * 1000U;
  if (static_cast<uint32_t>(millis() - last_activity_ms) >= quiet_ms &&
      !(handled && handled_activity_ms == last_activity_ms)) {
    handled = true;
    handled_activity_ms = last_activity_ms;
    due = true;
  }
  if (!due || powerManager.isInSleep()) return;
  due = false;
  const bool in_settings = uiManager.activeTab() != 0;
  if (in_settings && settings_screen::overlay_open()) return;
  if (!in_settings && !popupShown() && !is_pin_popup_visible() && !tiles_folder_switch_pending() &&
      tileConfig.getActiveFolderId() == TileConfig::rootFolderId()) {
    return;
  }
  cancelPending();
  viewNavigationClosePopups();
  hide_pin_popup();
  uiManager.switchToFolder(TileConfig::rootFolderId());
  Serial.printf("[HomeReturn] Back to Home after %u s without a touch\n",
                static_cast<unsigned>(cfg.home_return_seconds));
}

// An open popup closes after the time without a touch (user 2026-12-16),
// once per quiet spell; the page under it stays. While the display sleeps it
// waits for the wake. The PIN popup stays (its own time), and a streaming
// camera popup counts as activity (HomeTiles.ino).
void viewNavigationServicePopupClose(uint32_t last_activity_ms) {
  static bool handled = false;
  static uint32_t handled_activity_ms = 0;
  static bool due = false;
  const DeviceConfig& cfg = configManager.getConfig();
  if (!cfg.popup_close_enabled || cfg.popup_close_seconds == 0) {
    due = false;
    return;
  }
  const uint32_t quiet_ms = static_cast<uint32_t>(cfg.popup_close_seconds) * 1000U;
  if (static_cast<uint32_t>(millis() - last_activity_ms) >= quiet_ms &&
      !(handled && handled_activity_ms == last_activity_ms)) {
    handled = true;
    handled_activity_ms = last_activity_ms;
    due = true;
  }
  if (!due || powerManager.isInSleep()) return;
  due = false;
  if (uiManager.activeTab() != 0 || !popupShown()) return;
  viewNavigationClosePopups();
  Serial.printf("[PopupClose] Popup closed after %u s without a touch\n",
                static_cast<unsigned>(cfg.popup_close_seconds));
}

void viewNavigationScreensaver(bool on) {
  if (on) {
    showScreensaverNow();
    return;
  }
  if (!is_image_screensaver_visible()) return;
  // Off: the screensaver ends and Home shows (user 2026-12-11), like Back to
  // Home after a quiet spell.
  cancelPending();
  auto_close.active = false;
  hide_image_screensaver();
  viewNavigationClosePopups();
  hide_pin_popup();
  uiManager.switchToFolder(TileConfig::rootFolderId());
  displayManager.resetActivityTimer();
  Serial.println("[Screensaver] Ended from Home Assistant: Home");
}

void viewNavigationSource(lv_obj_t* source) {
  if (!remote_opening) cancelPending();
  popup_source = tiles_view_id_for_object(source);
}

uint16_t viewNavigationVisiblePopupTile() {
  if (!popup_source || !popupShown()) return 0;
  return popup_source;
}

void viewNavigationReopenPopup(uint16_t view_id) {
  if (!view_id) return;
  for (const Tile& tile : tileConfig.getActiveGrid().tiles) {
    if (tile.view_id != view_id) continue;
    // Only a tile that still shows the same entity reopens its popup. Camera
    // keeps its open stream: reopening would restart it on every save.
    if (popupSupported(tile) && tile.type != TILE_CAMERA && tile.sensor_entity == popup_entity) {
      tiles_open_view_popup(view_id);
    }
    return;
  }
}

void viewNavigationPopupShown(lv_obj_t* card, const char* entity) {
  if (popup_card != card) {
    if (popup_card) lv_obj_remove_event_cb(popup_card, forgetPopup);
    popup_card = card;
    if (card) lv_obj_add_event_cb(card, forgetPopup, LV_EVENT_DELETE, nullptr);
  }
  popup_entity = entity;
  bool source_matches = false;
  for (const Tile& tile : tileConfig.getActiveGrid().tiles) {
    if (tile.view_id == popup_source && tile.sensor_entity == popup_entity) source_matches = true;
  }
  if (!source_matches) {
    popup_source = 0;
    for (const Tile& tile : tileConfig.getActiveGrid().tiles) {
      if (popupSupported(tile) && tile.sensor_entity == popup_entity) {
        popup_source = tile.view_id;
        break;
      }
    }
  }
}

void viewNavigationConnected() {
  cancelPending();
  snprintf(session, sizeof(session), "%08lx%08lx%08lx%08lx",
           static_cast<unsigned long>(esp_random()), static_cast<unsigned long>(esp_random()),
           static_cast<unsigned long>(esp_random()), static_cast<unsigned long>(esp_random()));
  command_topic = topic("/cmnd/view");
  refresh_topic = topic("/cmnd/view_refresh");
  state_topic = topic("/stat/view");
  gate = {};
  last_state_key = "";
  startCatalog();
  networkManager.mqttEnqueueSubscribe(topic("/cmnd/view").c_str());
  networkManager.mqttEnqueueSubscribe(topic("/cmnd/view_refresh").c_str());
  // Clear a retained command left by a third-party publisher. Session and
  // deadline checks also reject a replay already delivered by the broker.
  networkManager.mqttEnqueuePublish(topic("/cmnd/view").c_str(), "", true);
}

bool viewNavigationHandleMessage(const char* incoming_topic, const char* payload, size_t length) {
  if (refresh_topic == incoming_topic) {
    startCatalog();
    last_state_key = "";
    return true;
  }
  if (command_topic != incoming_topic) return false;
  if (!length || length > 512 || !networkManager.isMqttConnected()) return true;
  StaticJsonDocument<768> doc;
  if (deserializeJson(doc, payload, length)) return true;
  if (!doc["sequence"].is<uint32_t>() || !doc["deadline"].is<uint32_t>() ||
      !doc["target"].is<const char*>() || !doc["revision"].is<uint32_t>()) return true;
  if (!gate.accept(doc["session"] | "", session, doc["sequence"], millis(), doc["deadline"])) return true;
  if (!catalog_complete || doc["revision"].as<uint32_t>() != tileConfig.viewRevision()) return true;
  openTarget(doc["target"].as<const char*>());
  return true;
}

bool viewNavigationOpenTarget(const char* target, uint16_t close_s) {
  if (!target || !*target || !catalog_complete || !networkManager.isMqttConnected()) return false;
  const uint16_t before = tileConfig.getActiveFolderId();
  if (!openTarget(target)) return false;
  if (close_s) {
    auto_close.active = true;
    auto_close.opened_ms = millis();
    auto_close.after_ms = static_cast<uint32_t>(close_s) * 1000U;
    auto_close.folder = pending.folder;
    auto_close.tile = pending.tile;
    auto_close.back_folder = before;
  }
  return true;
}

bool viewNavigationPageShown(uint16_t folder) {
  return !pending.active && !tiles_folder_switch_pending() && strcmp(displayedView().mode, "folder") == 0 &&
         tileConfig.getActiveFolderId() == folder;
}

// Not while one is under way; a saved tile ends that and it begins anew.
void viewNavigationBringPage(uint16_t folder) {
  if (pending.active || tiles_folder_switch_pending()) return;
  // The folders are listed at once after a change; only the tiles' names for
  // Home Assistant come page by page, and no page has to wait for those.
  if (catalog_revision == tileConfig.viewRevision()) openTarget(folderTarget(folder));
}

bool viewNavigationPopupOpen() { return popupShown(); }

bool viewNavigationTargetsReady() { return catalog_complete; }

void viewNavigationForEachTarget(void (*visit)(const char* id, const char* label, bool full, void* context),
                                 void* context) {
  if (!visit) return;
  for (uint16_t id : folder_ids) {
    const String label = folderLabel(id);
    if (label.length()) visit(folderTarget(id).c_str(), label.c_str(), false, context);
  }
  for (size_t i = 0; i < targets.size() && i < target_labels.size(); ++i) {
    visit(("tile:" + String(targets[i].id)).c_str(), target_labels[i].c_str(), false, context);
  }
  for (size_t i = 0; i < targets.size() && i < target_labels.size(); ++i) {
    if (targets[i].camera) visit(("full:" + String(targets[i].id)).c_str(), target_labels[i].c_str(), true, context);
  }
}

void viewNavigationService() {
  if (!networkManager.isMqttConnected()) { cancelPending(); return; }
  if (!session[0]) return;
  const uint32_t now = millis();
  static uint32_t last_service = 0;
  if (now - last_service < 100) return;
  last_service = now;
  if (popupShown() && popup_source) {
    bool still_configured = false;
    for (const Tile& tile : tileConfig.getActiveGrid().tiles) {
      if (tile.view_id == popup_source && popupSupported(tile) &&
          tile.sensor_entity == popup_entity) still_configured = true;
    }
    if (!still_configured) viewNavigationClosePopups();
  }
  serviceHomeTitle();
  servicePending(now);
  serviceAutoClose(now);
  serviceCatalog(now);
  publishState(now);
}
