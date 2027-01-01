#include "src/ui/screensaver/screensaver_config.h"

#include <ArduinoJson.h>
#include <FS.h>
#include <new>

#include "src/devices/device.h"
#include "src/tiles/config/grid_layout.h"
#include "src/types/clock/clock_format.h"
#include "src/ui/screensaver/screensaver_tile_look.h"

namespace {

constexpr char kConfigDir[] = "/_screensaver";
constexpr char kConfigPath[] = "/_screensaver/config_v2.json";
constexpr char kConfigTmpPath[] = "/_screensaver/config_v2.json.tmp";
constexpr char kConfigBackupPath[] = "/_screensaver/config_v2.json.bak";
constexpr char kLegacyConfigPath[] = "/_screensaver/config_v1.json";
constexpr char kLegacyConfigTmpPath[] = "/_screensaver/config_v1.json.tmp";
constexpr char kLegacyConfigBackupPath[] = "/_screensaver/config_v1.json.bak";
// Per-tile looks (screensaver_tile_look.h) by slot, written with the grid.
constexpr char kTileLooksPath[] = "/_screensaver/tile_looks.json";
constexpr char kTileLooksTmpPath[] = "/_screensaver/tile_looks.json.tmp";
constexpr uint16_t kConfigVersion = 2;
constexpr uint16_t kLegacyConfigVersion = 1;
constexpr size_t kMaxConfigBytes = 64U * 1024U;

uint16_t clamp_u16(int value, int low, int high) {
  if (value < low) value = low;
  if (value > high) value = high;
  return static_cast<uint16_t>(value);
}

uint8_t normalize_font(int value, uint8_t fallback, uint8_t maximum = 96) {
  switch (value) {
    case 20:
    case 24:
    case 28:
    case 32:
    case 40:
    case 48:
    case 56:
    case 64:
    case 72:
    case 80:
    case 96:
      return static_cast<uint8_t>(value > maximum ? maximum : value);
    default:
      return fallback;
  }
}

TileType normalize_screensaver_type(int raw) {
  const TileType type = static_cast<TileType>(raw);
  return tileTypeAllowedInScreensaver(type) ? type : TILE_EMPTY;
}

String safe_wallpaper_name(const String& raw) {
  String name = raw;
  name.trim();
  if (!name.length() || name.length() > 120 || name.indexOf('/') >= 0 ||
      name.indexOf('\\') >= 0 || name.indexOf("..") >= 0) {
    return String();
  }
  String lower = name;
  lower.toLowerCase();
  if (!lower.endsWith(".jpg") && !lower.endsWith(".jpeg")) return String();
  return name;
}

uint16_t legacy_duration_from_doc(const JsonDocument& doc) {
  int first_duration = -1;
  for (JsonObjectConst item : doc["wallpapers"].as<JsonArrayConst>()) {
    const int duration = item["duration_seconds"] | 15;
    if (first_duration < 0) first_duration = duration;
    if (item["enabled"] | true) {
      return clamp_u16(duration, 3, 3600);
    }
  }
  return clamp_u16(first_duration < 0 ? 15 : first_duration, 3, 3600);
}

void legacy_tile_from_json(JsonObjectConst in, Tile& tile, size_t index) {
  tile = Tile{};
  tile.type = normalize_screensaver_type(in["type"] | 0);
  tile.title = String(in["title"] | "");
  tile.icon_name = String(in["icon_name"] | "");
  const uint32_t raw_bg_color = in["bg_color"] | 0U;
  tile.bg_color = raw_bg_color == 0
                      ? 0
                      : ((raw_bg_color & TILE_BG_COLOR_EXPLICIT) != 0
                             ? raw_bg_color
                             : makeTileBgColor(raw_bg_color));
  tile.background_opacity = static_cast<uint8_t>(
      constrain(in["opacity"] | 0, 0, 255));
  tile.col = static_cast<uint8_t>(index % GRID_COLS);
  tile.row = GRID_ROWS > 0 ? GRID_ROWS - 1 : 0;
  tile.span_w = 1;
  tile.span_h = 1;
  tile.sensor_entity = String(in["sensor_entity"] | "");
  tile.sensor_unit = String(in["sensor_unit"] | "");
  const int decimals = in["sensor_decimals"] | -1;
  tile.sensor_decimals = decimals < 0 ? 0xFF
                                      : static_cast<uint8_t>(min(decimals, 9));
  tile.sensor_value_font = normalize_font(in["sensor_value_font"] | 0, 0);
  tile.sensor_display_mode = static_cast<uint8_t>(
      constrain(in["sensor_display_mode"] | 0, 0, 2));
  tile.sensor_gauge_min = in["sensor_gauge_min"] | 0;
  tile.sensor_gauge_max = in["sensor_gauge_max"] | 100;
  tile.sensor_gauge_arc = clamp_u16(in["sensor_gauge_arc"] | 100, 90, 359);
  tile.sensor_gauge_size = clamp_u16(in["sensor_gauge_size"] | 350, 100, 800);
  tile.sensor_gauge_y_offset = static_cast<int16_t>(
      constrain(in["sensor_gauge_y_offset"] | 12, -100, 200));
  tile.sensor_value_y_offset = static_cast<int16_t>(
      constrain(in["sensor_value_y_offset"] | 0, -100, 200));
  tile.sensor_graph_height = clamp_u16(in["sensor_graph_height"] | 60, 20, 200);
  tile.scene_alias = String(in["scene_alias"] | "");
  if (tile.type == TILE_SWITCH) {
    tile.sensor_decimals = static_cast<uint8_t>(
        constrain(in["switch_style"] | 0, 0, 3));
  }
  setTilePopupOpenMode(tile, static_cast<uint8_t>(
      in["popup_open_mode"] | TILE_POPUP_OPEN_LONG_PRESS));
}

bool replace_file_atomically(fs::FS& fs) {
  if (!fs.exists(kConfigTmpPath)) return false;
  if (fs.exists(kConfigBackupPath)) fs.remove(kConfigBackupPath);
  if (fs.exists(kConfigPath) && !fs.rename(kConfigPath, kConfigBackupPath)) {
    return false;
  }
  if (fs.rename(kConfigTmpPath, kConfigPath)) {
    if (fs.exists(kConfigBackupPath)) fs.remove(kConfigBackupPath);
    return true;
  }
  if (fs.exists(kConfigBackupPath) && !fs.exists(kConfigPath)) {
    fs.rename(kConfigBackupPath, kConfigPath);
  }
  return false;
}

// Only tiles with a look of their own are written; no such tile removes the
// file. The grid's slot index follows the tile through moves because the
// look lives in the Tile itself.
bool save_tile_looks(const TileGridConfig& grid) {
  if (!Device::storageReady()) return false;
  JsonDocument doc;
  JsonArray looks = doc["tiles"].to<JsonArray>();
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& tile = grid.tiles[i];
    if (tile.type == TILE_EMPTY || screensaver_tile_look::is_default(tile)) continue;
    JsonObject item = looks.add<JsonObject>();
    item["i"] = static_cast<unsigned>(i);
    item["opacity"] = tile.ss_opacity;
    item["fill"] = tile.ss_fill;
    item["icon"] = tile.ss_show_icon;
    const String card = screensaver_tile_look::format_color(tile.ss_card_color);
    if (card.length()) item["card"] = card;
    const String text = screensaver_tile_look::format_color(tile.ss_text_color);
    if (text.length()) item["text"] = text;
  }
  fs::FS& fs = Device::storageFS();
  if (looks.size() == 0) {
    if (fs.exists(kTileLooksPath)) return fs.remove(kTileLooksPath);
    return true;
  }
  if (!fs.exists(kConfigDir) && !fs.mkdir(kConfigDir)) return false;
  if (fs.exists(kTileLooksTmpPath)) fs.remove(kTileLooksTmpPath);
  String json;
  serializeJson(doc, json);
  fs::File f = fs.open(kTileLooksTmpPath, FILE_WRITE);
  if (!f) return false;
  const size_t written = f.print(json);
  f.flush();
  f.close();
  if (written != json.length()) {
    fs.remove(kTileLooksTmpPath);
    return false;
  }
  if (fs.exists(kTileLooksPath)) fs.remove(kTileLooksPath);
  return fs.rename(kTileLooksTmpPath, kTileLooksPath);
}

}  // namespace

ScreensaverConfigStore screensaverConfig;

ScreensaverConfigStore::ScreensaverConfigStore() {
  // The tile grid is created with its defaults on first use; see
  // gridStorage().
  resetSettings();
}

TileGridConfig& ScreensaverConfigStore::gridStorage() const {
  if (!tile_grid_) {
    tile_grid_ = allocateTileGridStorage("screensaver");
    resetGrid(*tile_grid_, true);
  }
  return *tile_grid_;
}

void ScreensaverConfigStore::resetGrid(TileGridConfig& grid,
                                        bool transparent_defaults) {
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    grid.tiles[i] = Tile{};
    const size_t cell = grid_slots::defaultCell(i, GRID_CELLS);
    grid.tiles[i].col = static_cast<uint8_t>(cell % GRID_COLS);
    grid.tiles[i].row = static_cast<uint8_t>(cell / GRID_COLS);
    grid.tiles[i].span_w = 1;
    grid.tiles[i].span_h = 1;
    if (transparent_defaults) grid.tiles[i].background_opacity = 0;
  }
}

void ScreensaverConfigStore::resetSettings() {
  data_ = ScreensaverConfigData{};
  for (size_t i = 0; i < GRID_COLS; ++i) legacy_tiles_[i] = Tile{};
  legacy_slot_count_ = 0;
  legacy_slots_loaded_ = false;
}

void ScreensaverConfigStore::resetDefaults() {
  for (ClockPlace& place : clock_places_) place = ClockPlace{};
  resetSettings();
  resetGrid(gridStorage(), true);
}

void ScreensaverConfigStore::normalize() {
  data_.time_format = clock_tile::normalize_time_format(data_.time_format);
  data_.date_format = clock_tile::normalize_date_format(data_.date_format);
  data_.time_alignment = static_cast<uint8_t>(
      constrain(data_.time_alignment, 0, 2));
  data_.date_alignment = static_cast<uint8_t>(
      constrain(data_.date_alignment, 0, 2));
  if (data_.theme > 2) data_.theme = 2;
  data_.time_font_size = normalize_font(data_.time_font_size, 48);
  data_.date_font_size = normalize_font(data_.date_font_size, 28, 72);
  data_.clock_x = clamp_u16(data_.clock_x, 0, 1000);
  data_.clock_y = clamp_u16(data_.clock_y, 0, 1000);
  data_.duration_seconds = clamp_u16(data_.duration_seconds, 3, 3600);

  if (data_.wallpapers.size() > kMaxScreensaverWallpapers) {
    data_.wallpapers.resize(kMaxScreensaverWallpapers);
  }
  std::vector<ScreensaverWallpaperConfig> clean;
  clean.reserve(data_.wallpapers.size());
  for (auto wallpaper : data_.wallpapers) {
    wallpaper.file_name = safe_wallpaper_name(wallpaper.file_name);
    if (!wallpaper.file_name.length()) continue;
    wallpaper.focus_x = clamp_u16(wallpaper.focus_x, 0, 1000);
    wallpaper.focus_y = clamp_u16(wallpaper.focus_y, 0, 1000);
    wallpaper.zoom = clamp_u16(wallpaper.zoom, 1000, 3000);
    clean.push_back(wallpaper);
  }
  data_.wallpapers.swap(clean);
}

void ScreensaverConfigStore::normalizeTileGrid(TileGridConfig& grid) {
  const uint8_t first_row = GRID_ROWS > 1 ? GRID_ROWS - 2 : 0;
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    Tile& tile = grid.tiles[i];
    tile.type = normalize_screensaver_type(tile.type);
    if (tile.type == TILE_EMPTY) {
      tile.background_opacity = 0;
      screensaver_tile_look::reset(tile);
      continue;
    }
    if (tile.col >= GRID_COLS) tile.col = GRID_COLS - 1;
    if (tile.row < first_row) tile.row = first_row;
    if (tile.row >= GRID_ROWS) tile.row = GRID_ROWS - 1;
    const bool compact = tile_geometry::supported(tile.type, tile.col, tile.row, tile.span_w, tile.span_h);
    if (tile.span_w < 1 && !compact) tile.span_w = 1;
    if (tile.span_h < 1 && !compact) tile.span_h = 1;
    clamp_media_tile_layout(tile.type, tile.col, tile.row,
                            tile.span_w, tile.span_h);
    if (tile.row < first_row) tile.row = first_row;
    if (tile.span_w > GRID_COLS - tile.col) tile.span_w = GRID_COLS - tile.col;
    if (tile.span_h > GRID_ROWS - tile.row) tile.span_h = GRID_ROWS - tile.row;
  }
}

bool ScreensaverConfigStore::loadPath(const char* path) {
  if (!path || !Device::storageReady()) return false;
  fs::File f = Device::storageFS().open(path, FILE_READ);
  if (!f) return false;
  if (f.size() == 0 || static_cast<size_t>(f.size()) > kMaxConfigBytes) {
    f.close();
    return false;
  }

  JsonDocument doc;
  const DeserializationError err = deserializeJson(doc, f);
  f.close();
  const uint16_t version = doc["version"] | 0;
  if (err || (version != kConfigVersion &&
              version != kLegacyConfigVersion)) return false;

  ScreensaverConfigData loaded;
  loaded.use_wallpapers = doc["use_wallpapers"] | true;
  loaded.shuffle = doc["shuffle"] | false;
  loaded.tile_shadow = doc["tile_shadow"] | false;
  loaded.tile_border = doc["tile_border"] | true;
  // A file without the global opacity keeps the current one until load()
  // takes the tiles' former per-tile value.
  tile_opacity_stored_ = doc["tile_opacity"].is<int>();
  loaded.tile_opacity = tile_opacity_stored_
                            ? static_cast<uint8_t>(constrain(doc["tile_opacity"].as<int>(), 0, 255))
                            : data_.tile_opacity;
  loaded.theme = static_cast<uint8_t>(constrain(doc["theme"] | 2, 0, 2));
  loaded.show_time = doc["show_time"] | true;
  loaded.show_date = doc["show_date"] | true;
  loaded.show_weekday = doc["show_weekday"] | false;
  loaded.clock_shadow = doc["clock_shadow"] | true;
  loaded.clock_fill = doc["clock_fill"] | false;
  loaded.clock_fill_color =
      screensaver_tile_look::parse_color(String(doc["clock_fill_color"] | "#000000")) & 0xFFFFFFu;
  loaded.clock_fill_opacity = static_cast<uint8_t>(constrain(doc["clock_fill_opacity"] | 128, 0, 255));
  loaded.time_format = doc["time_format"] | 0;
  loaded.date_format = doc["date_format"] | 0;
  loaded.time_alignment = doc["time_alignment"] | 1;
  loaded.date_alignment = doc["date_alignment"] | 1;
  loaded.time_font_size = doc["time_font_size"] | 48;
  loaded.date_font_size = doc["date_font_size"] | 28;
  loaded.clock_x = doc["clock_x"] | 500;
  loaded.clock_y = doc["clock_y"] | 350;
  loaded.duration_seconds = doc["duration_seconds"].is<int>()
                                ? clamp_u16(doc["duration_seconds"].as<int>(), 3, 3600)
                                : legacy_duration_from_doc(doc);
  loaded.picture_from_ha = strcmp(doc["picture_source"] | "sd", "ha") == 0;
  loaded.picture_entity = String(doc["picture_entity"] | "");
  loaded.picture_entity.trim();
  if (!screensaver_picture_entity_valid(loaded.picture_entity)) loaded.picture_entity = "";
  const char* fit = doc["picture_fit"] | "fill";
  loaded.picture_fit = strcmp(fit, "fit") == 0 ? 1 : strcmp(fit, "original") == 0 ? 2 : 0;
  loaded.picture_every = doc["picture_every"].is<int>()
                             ? static_cast<uint8_t>(clamp_u16(doc["picture_every"].as<int>(), 3, 60))
                             : 10;

  JsonArrayConst wallpapers = doc["wallpapers"].as<JsonArrayConst>();
  for (JsonObjectConst item : wallpapers) {
    if (loaded.wallpapers.size() >= kMaxScreensaverWallpapers) break;
    ScreensaverWallpaperConfig wallpaper;
    wallpaper.file_name = String(item["file_name"] | "");
    wallpaper.enabled = item["enabled"] | true;
    wallpaper.focus_x = item["focus_x"] | 500;
    wallpaper.focus_y = item["focus_y"] | 500;
    wallpaper.zoom = item["zoom"] | 1000;
    loaded.wallpapers.push_back(wallpaper);
  }

  bool have_legacy = false;
  JsonArrayConst slots = doc["slots"].as<JsonArrayConst>();
  size_t index = 0;
  for (JsonObjectConst item : slots) {
    if (index >= GRID_COLS || index >= TILES_PER_GRID) break;
    legacy_tile_from_json(item, legacy_tiles_[index], index);
    have_legacy = true;
    ++index;
  }

  ClockPlace places[grid_layout::kLayoutCount];
  places[0] = {loaded.clock_x, loaded.clock_y, loaded.time_font_size, loaded.date_font_size, true};
  JsonObjectConst clock_layouts = doc["clock_layouts"].as<JsonObjectConst>();
  for (uint8_t i = 1; i < grid_layout::kLayoutCount; ++i) {
    JsonObjectConst item = clock_layouts[grid_layout::key(grid_layout::from_index(i))].as<JsonObjectConst>();
    if (item.isNull()) continue;
    places[i] = {clamp_u16(item["clock_x"] | 500, 0, 1000), clamp_u16(item["clock_y"] | 350, 0, 1000),
                 normalize_font(item["time_font_size"] | 48, 48), normalize_font(item["date_font_size"] | 28, 28, 72),
                 true};
  }
  const ClockPlace& shown = places[static_cast<uint8_t>(grid_layout::active())].set
                                ? places[static_cast<uint8_t>(grid_layout::active())]
                                : places[0];
  loaded.clock_x = shown.x;
  loaded.clock_y = shown.y;
  loaded.time_font_size = shown.time_size;
  loaded.date_font_size = shown.date_size;

  data_ = loaded;
  for (uint8_t i = 0; i < grid_layout::kLayoutCount; ++i) clock_places_[i] = places[i];
  legacy_slot_count_ = index;
  legacy_slots_loaded_ = have_legacy;
  normalize();
  return true;
}

// The file's clock keys: the classic place on top, the others' below.
void ScreensaverConfigStore::writeClockPlaces(JsonDocument& doc, const ClockPlace (&places)[3]) {
  doc["clock_x"] = places[0].x;
  doc["clock_y"] = places[0].y;
  doc["time_font_size"] = places[0].time_size;
  doc["date_font_size"] = places[0].date_size;
  JsonObject clock_layouts = doc["clock_layouts"].to<JsonObject>();
  for (uint8_t i = 1; i < grid_layout::kLayoutCount; ++i) {
    if (!places[i].set) continue;
    JsonObject item = clock_layouts[grid_layout::key(grid_layout::from_index(i))].to<JsonObject>();
    item["clock_x"] = places[i].x;
    item["clock_y"] = places[i].y;
    item["time_font_size"] = places[i].time_size;
    item["date_font_size"] = places[i].date_size;
  }
}

void ScreensaverConfigStore::currentClockPlaces(ClockPlace (&out)[3]) const {
  for (uint8_t i = 0; i < grid_layout::kLayoutCount; ++i) out[i] = clock_places_[i];
  out[static_cast<uint8_t>(grid_layout::active())] = {data_.clock_x, data_.clock_y, data_.time_font_size,
                                                       data_.date_font_size, true};
  if (!out[0].set) out[0] = {data_.clock_x, data_.clock_y, data_.time_font_size, data_.date_font_size, true};
}

ScreensaverConfigStore::ClockPlace ScreensaverConfigStore::clockPlace(grid_layout::Layout layout) const {
  ClockPlace places[grid_layout::kLayoutCount];
  currentClockPlaces(places);
  const ClockPlace& own = places[static_cast<uint8_t>(layout)];
  return own.set ? own : places[0];
}

bool ScreensaverConfigStore::setClockPlace(grid_layout::Layout layout, const ClockPlace& place) {
  ClockPlace before[grid_layout::kLayoutCount];
  for (uint8_t i = 0; i < grid_layout::kLayoutCount; ++i) before[i] = clock_places_[i];
  const ScreensaverConfigData previous = data_;
  currentClockPlaces(clock_places_);
  const ClockPlace normalized{clamp_u16(place.x, 0, 1000), clamp_u16(place.y, 0, 1000),
                              normalize_font(place.time_size, 48), normalize_font(place.date_size, 28, 72), true};
  clock_places_[static_cast<uint8_t>(layout)] = normalized;
  // The active layout's lives in data_ (the panel's clock).
  if (layout == grid_layout::active()) {
    data_.clock_x = normalized.x;
    data_.clock_y = normalized.y;
    data_.time_font_size = normalized.time_size;
    data_.date_font_size = normalized.date_size;
  }
  if (save()) return true;
  for (uint8_t i = 0; i < grid_layout::kLayoutCount; ++i) clock_places_[i] = before[i];
  data_ = previous;
  return false;
}

bool ScreensaverConfigStore::load() {
  resetDefaults();
  if (!Device::storageReady()) return false;

  bool config_ok = false;
  bool config_needs_migration = false;
  fs::FS& fs = Device::storageFS();
  if (loadPath(kConfigTmpPath)) {
#if defined(DEVICE_ESP32_S3_RGB_480)
    Device::ScopedStorageWrite storage_write(Device::StorageWrite::SmallFiles);
#endif
    fs.remove(kConfigPath);
    fs.rename(kConfigTmpPath, kConfigPath);
    Serial.println("[ScreensaverConfig] Restored from .tmp");
    config_ok = true;
  } else if (loadPath(kConfigPath)) {
    config_ok = true;
  } else if (loadPath(kConfigBackupPath)) {
#if defined(DEVICE_ESP32_S3_RGB_480)
    Device::ScopedStorageWrite storage_write(Device::StorageWrite::SmallFiles);
#endif
    fs.remove(kConfigPath);
    fs.rename(kConfigBackupPath, kConfigPath);
    Serial.println("[ScreensaverConfig] Restored from .bak");
    config_ok = true;
  } else if (loadPath(kLegacyConfigTmpPath)) {
    Serial.println("[ScreensaverConfig] Loaded legacy v1 .tmp");
    config_ok = true;
    config_needs_migration = true;
  } else if (loadPath(kLegacyConfigPath)) {
    Serial.println("[ScreensaverConfig] Loaded legacy v1 configuration");
    config_ok = true;
    config_needs_migration = true;
  } else if (loadPath(kLegacyConfigBackupPath)) {
    Serial.println("[ScreensaverConfig] Loaded legacy v1 .bak");
    config_ok = true;
    config_needs_migration = true;
  } else {
    Serial.println("[ScreensaverConfig] No configuration, defaults active");
  }

  const bool grid_ok = tileConfig.loadScreensaverGrid(gridStorage());
  applyStoredTileLooks(gridStorage());
  normalizeTileGrid(gridStorage());

  bool grid_has_tiles = false;
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    if (gridStorage().tiles[i].type != TILE_EMPTY) {
      grid_has_tiles = true;
      break;
    }
  }
  if (!grid_has_tiles && legacy_slots_loaded_) {
    resetGrid(gridStorage(), true);
    for (size_t i = 0; i < legacy_slot_count_ && i < GRID_COLS; ++i) {
      gridStorage().tiles[i] = legacy_tiles_[i];
    }
    normalizeTileGrid(gridStorage());
    if (tileConfig.saveScreensaverGrid(gridStorage())) {
      // One-time migration from the discarded JSON slot format.
      config_needs_migration = true;
      Serial.println("[ScreensaverConfig] Migrated legacy JSON slots into TileGrid");
    }
  }
  if (!tile_opacity_stored_) {
    // Older configurations kept an opacity per tile: the most common one
    // becomes the global value, so the screensaver looks as before.
    uint16_t counts[256] = {};
    uint16_t best = 0;
    for (size_t i = 0; i < TILES_PER_GRID; ++i) {
      const Tile& tile = gridStorage().tiles[i];
      if (tile.type == TILE_EMPTY) continue;
      const uint16_t count = ++counts[tile.background_opacity];
      if (count > best) {
        best = count;
        data_.tile_opacity = tile.background_opacity;
      }
    }
    if (best && config_ok) config_needs_migration = true;
  }
  if (config_ok && config_needs_migration) {
    if (save()) {
      Serial.println("[ScreensaverConfig] Configuration migrated to v2");
    } else {
      Serial.println("[ScreensaverConfig] v2 migration failed, v1 remains usable");
    }
  }
  return config_ok || grid_ok;
}

String ScreensaverConfigStore::toJson(bool include_device_meta) const {
  JsonDocument doc;
  doc["version"] = kConfigVersion;
  doc["use_wallpapers"] = data_.use_wallpapers;
  doc["shuffle"] = data_.shuffle;
  doc["tile_shadow"] = data_.tile_shadow;
  doc["tile_border"] = data_.tile_border;
  doc["tile_opacity"] = data_.tile_opacity;
  doc["theme"] = data_.theme;
  doc["show_time"] = data_.show_time;
  doc["show_date"] = data_.show_date;
  doc["show_weekday"] = data_.show_weekday;
  doc["clock_shadow"] = data_.clock_shadow;
  doc["clock_fill"] = data_.clock_fill;
  doc["clock_fill_color"] = screensaver_tile_look::format_color(
      screensaver_tile_look::kColorSet | data_.clock_fill_color);
  doc["clock_fill_opacity"] = data_.clock_fill_opacity;
  doc["time_format"] = data_.time_format;
  doc["date_format"] = data_.date_format;
  doc["time_alignment"] = data_.time_alignment;
  doc["date_alignment"] = data_.date_alignment;
  doc["time_font_size"] = data_.time_font_size;
  doc["date_font_size"] = data_.date_font_size;
  doc["clock_x"] = data_.clock_x;
  doc["clock_y"] = data_.clock_y;
  if (!include_device_meta) {
    // The file: the classic place on top, the other layouts' below.
    ClockPlace places[grid_layout::kLayoutCount];
    currentClockPlaces(places);
    writeClockPlaces(doc, places);
  }
  doc["duration_seconds"] = data_.duration_seconds;
  doc["picture_source"] = data_.picture_from_ha ? "ha" : "sd";
  doc["picture_entity"] = data_.picture_entity;
  doc["picture_fit"] = data_.picture_fit == 1 ? "fit" : data_.picture_fit == 2 ? "original" : "fill";
  doc["picture_every"] = data_.picture_every;
  if (include_device_meta) {
    doc["screen_width"] = grid_layout::screen_w();
    doc["screen_height"] = grid_layout::screen_h();
    doc["grid_cols"] = Device::kGridCols;
    doc["grid_rows"] = Device::kGridRows;
    doc["grid_cell_w"] = Device::kGridCellW;
    doc["grid_cell_h"] = Device::kGridCellH;
    doc["grid_gap"] = Device::kGridGap;
    doc["grid_pad"] = Device::kGridPad;
  }

  JsonArray wallpapers = doc["wallpapers"].to<JsonArray>();
  for (const auto& wallpaper : data_.wallpapers) {
    JsonObject item = wallpapers.add<JsonObject>();
    item["file_name"] = wallpaper.file_name;
    item["enabled"] = wallpaper.enabled;
    item["focus_x"] = wallpaper.focus_x;
    item["focus_y"] = wallpaper.focus_y;
    item["zoom"] = wallpaper.zoom;
  }

  String json;
  serializeJson(doc, json);
  return json;
}

bool ScreensaverConfigStore::save() {
  if (!Device::storageReady()) return false;
  normalize();
#if defined(DEVICE_ESP32_S3_RGB_480)
  Device::ScopedStorageWrite storage_write(Device::StorageWrite::SmallFiles);
#endif
  fs::FS& fs = Device::storageFS();
  if (!fs.exists(kConfigDir) && !fs.mkdir(kConfigDir)) return false;
  if (fs.exists(kConfigTmpPath)) fs.remove(kConfigTmpPath);

  yield();
  fs::File f = fs.open(kConfigTmpPath, FILE_WRITE);
  if (!f) return false;
  const String json = toJson(false);
  const size_t written = f.print(json);
  f.flush();
  f.close();
  yield();
  if (written != json.length()) {
    fs.remove(kConfigTmpPath);
    return false;
  }
  if (!replace_file_atomically(fs)) {
    fs.remove(kConfigTmpPath);
    return false;
  }
  Serial.printf("[ScreensaverConfig] Saved (%u bytes)\n",
                static_cast<unsigned>(written));
  return true;
}

bool ScreensaverConfigStore::replaceFromJson(const String& json, String& error,
                                             String* preview_wallpaper) {
  if (!json.length() || json.length() > kMaxConfigBytes) {
    error = "Invalid configuration size";
    return false;
  }
  if (!Device::storageReady()) {
    error = "Storage unavailable";
    return false;
  }

  const ScreensaverConfigData previous = data_;
  JsonDocument doc;
  const DeserializationError parse_error = deserializeJson(doc, json);
  if (parse_error) {
    error = String("Invalid JSON: ") + parse_error.c_str();
    return false;
  }
  if (preview_wallpaper) {
    *preview_wallpaper = String(doc["preview_wallpaper"] | "");
  }
  // v1 stored a duration per wallpaper. When importing an old configuration,
  // promote the first enabled image's duration to the global v2 value once.
  if (!doc["duration_seconds"].is<int>()) {
    doc["duration_seconds"] = legacy_duration_from_doc(doc);
  }
  for (JsonObject item : doc["wallpapers"].as<JsonArray>()) {
    item.remove("duration_seconds");
  }
  doc["version"] = kConfigVersion;
  // The clock keys are the active layout's: the file keeps the classic place
  // on top and the other layouts' in clock_layouts.
  {
    ClockPlace places[grid_layout::kLayoutCount];
    currentClockPlaces(places);
    const uint8_t active = static_cast<uint8_t>(grid_layout::active());
    places[active] = {static_cast<uint16_t>(doc["clock_x"] | static_cast<int>(data_.clock_x)),
                      static_cast<uint16_t>(doc["clock_y"] | static_cast<int>(data_.clock_y)),
                      static_cast<uint8_t>(doc["time_font_size"] | static_cast<int>(data_.time_font_size)),
                      static_cast<uint8_t>(doc["date_font_size"] | static_cast<int>(data_.date_font_size)), true};
    writeClockPlaces(doc, places);
  }
  // Tile data does not belong in this JSON file, preventing older or
  // incorrect clients from accidentally overwriting the grid.
  doc.remove("slots");
  // Only for live preview on the currently open display. Selecting an
  // image in the editor changes neither order nor slideshow state,
  // so it does not belong in persisted configuration.
  doc.remove("preview_wallpaper");
  String normalized_json;
  serializeJson(doc, normalized_json);

#if defined(DEVICE_ESP32_S3_RGB_480)
  Device::ScopedStorageWrite storage_write(Device::StorageWrite::SmallFiles);
#endif
  fs::FS& fs = Device::storageFS();
  if (!fs.exists(kConfigDir) && !fs.mkdir(kConfigDir)) {
    error = "Could not create config folder";
    return false;
  }
  if (fs.exists(kConfigTmpPath)) fs.remove(kConfigTmpPath);
  fs::File f = fs.open(kConfigTmpPath, FILE_WRITE);
  if (!f) {
    error = "Could not prepare configuration";
    return false;
  }
  f.print(normalized_json);
  f.flush();
  f.close();

  if (!loadPath(kConfigTmpPath)) {
    data_ = previous;
    fs.remove(kConfigTmpPath);
    error = "Configuration validation failed";
    return false;
  }
  if (!replace_file_atomically(fs)) {
    data_ = previous;
    error = "Configuration save failed";
    return false;
  }
  return true;
}

bool ScreensaverConfigStore::replaceTileGrid(const TileGridConfig& grid) {
  // Avoid copying the full grid onto the limited loopTask stack. Normalize
  // and save a heap-allocated candidate first; replace the active RAM state
  // only after the atomic LittleFS write succeeds.
  TileGridConfig* candidate = new (std::nothrow) TileGridConfig(grid);
  if (!candidate) return false;
  normalizeTileGrid(*candidate);
  bool saved = tileConfig.saveScreensaverGrid(*candidate);
  if (saved) {
#if defined(DEVICE_ESP32_S3_RGB_480)
    Device::ScopedStorageWrite storage_write;
#endif
    saved = save_tile_looks(*candidate);
    if (!saved) Serial.println("[ScreensaverConfig] Tile looks save failed");
  }
  if (saved) gridStorage() = *candidate;
  delete candidate;
  return saved;
}

void ScreensaverConfigStore::applyStoredTileLooks(TileGridConfig& grid) const {
  for (size_t i = 0; i < TILES_PER_GRID; ++i) screensaver_tile_look::reset(grid.tiles[i]);
  if (!Device::storageReady()) return;
  fs::File f = Device::storageFS().open(kTileLooksPath, FILE_READ);
  if (!f) return;
  if (f.size() == 0 || static_cast<size_t>(f.size()) > kMaxConfigBytes) {
    f.close();
    return;
  }
  JsonDocument doc;
  const DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err) {
    Serial.printf("[ScreensaverConfig] Tile looks unreadable: %s\n", err.c_str());
    return;
  }
  for (JsonObjectConst item : doc["tiles"].as<JsonArrayConst>()) {
    const int index = item["i"] | -1;
    if (index < 0 || index >= static_cast<int>(TILES_PER_GRID)) continue;
    Tile& tile = grid.tiles[index];
    tile.ss_opacity = static_cast<uint8_t>(constrain(item["opacity"] | 255, 0, 255));
    tile.ss_fill = item["fill"] | true;
    tile.ss_show_icon = item["icon"] | true;
    tile.ss_card_color = screensaver_tile_look::parse_color(String(item["card"] | ""));
    tile.ss_text_color = screensaver_tile_look::parse_color(String(item["text"] | ""));
  }
}

void ScreensaverConfigStore::previewTileGrid(const TileGridConfig& grid) {
  TileGridConfig& storage = gridStorage();
  storage = grid;
  normalizeTileGrid(storage);
}

const Tile* ScreensaverConfigStore::tile(size_t index) const {
  if (index >= TILES_PER_GRID) return nullptr;
  return &gridStorage().tiles[index];
}
