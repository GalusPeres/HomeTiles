#ifndef MQTT_HANDLERS_H
#define MQTT_HANDLERS_H

#include <Arduino.h>

// MQTT callback functions.
void mqttCallback(char* topic, uint8_t* payload, unsigned int length);
// A message the Bridge streamed over the link (above the normal message
// size): only image topics ("/image/" in the topic) are taken. It joins the
// same inbound queue without a copy; takes ownership of `data` (PSRAM,
// heap_caps_free) in every case. Network worker only.
void mqttStreamCallback(const char* topic, uint8_t* data, size_t length);
// Drains inbound MQTT messages that mqttCallback() queued (see mqtt_handlers.cpp
// header comment) and runs the real per-topic processing on the caller's task.
// Call from the main loop(). max_msgs=0 drains everything currently queued.
void mqtt_process_inbound_queue(uint8_t max_msgs = 0);
// True once after mqttCallback() had to drop a state message (queue full or
// no memory); the loop then asks the Bridge for a refresh.
bool mqttTakeInboundDropped();
// True while received messages wait for the loop or one arrived within
// `quiet_ms`: a long loop block now would overflow the inbound queue.
bool mqttInboundBusy(uint32_t quiet_ms = 0);
// Consumes the post-connect pending flag of the MQTT worker and brings the
// application layer up: subscribes, discovery, settings, snapshot. Must run on
// the loop task because of flash, LVGL and I2C access; call once per loop
// iteration.
void mqttServicePostConnect();
void mqttSubscribeTopics();
void mqttPublishDiscovery();
void mqttPublishScene(const char* scene_name);
void mqttPublishSwitchCommand(const char* entity_id, const char* state);
void mqttPublishMediaCommand(const char* entity_id, const char* command);
// millis() of the last media command sent (0 = none), for the cover timing log.
uint32_t mqttLastMediaCommandMs();
void mqttPublishMediaSeek(const char* entity_id, float position_seconds);
void mqttPublishMediaVolume(const char* entity_id, float volume_level);
void mqttPublishMediaMute(const char* entity_id, bool muted);
// The Media popup's controls (Bridge v0.9.4b1 and newer checks each against
// the player's features and lists). True when the command was queued.
bool mqttPublishMediaShuffle(const char* entity_id, bool shuffle);
// mode: "off", "all" or "one".
bool mqttPublishMediaRepeat(const char* entity_id, const char* mode);
// A source (sound_mode false) or sound mode from the player's own list.
bool mqttPublishMediaSelect(const char* entity_id, bool sound_mode, const char* value);
// join: member joins entity_id's group; else member leaves its group.
bool mqttPublishMediaGroup(const char* entity_id, bool join, const char* member);
// The library (after memooox3's PR #87): one level of the player's media
// browser (empty id and type = the root), answered on
// {base}/stat/media/catalog (each page) or {base}/stat/media (error).
bool mqttPublishMediaBrowse(const char* entity_id, const char* session, uint32_t request_id,
                            const char* media_content_id, const char* media_content_type);
// Plays a library entry (media_player.play_media).
bool mqttPublishMediaPlay(const char* entity_id, const char* media_content_id, const char* media_content_type);

// fps 0 asks for camera_geometry::kFps.
void mqttPublishCameraCommand(const char* entity_id, const char* command,
                              uint8_t fps = 0);
// Camera full screen (#65): frames in the panel's own size and orientation
// (turned clockwise by turn_cw), the picture whole with black bars.
// The time bar of a camera with a history: its frame of this time (the times
// came with the Bridge's "ready"), 0 for the newest.
void mqttPublishCameraFrame(const char* entity_id, uint32_t time);
void mqttPublishCameraFullScreenOpen(const char* entity_id, uint8_t fps,
                                     uint16_t width, uint16_t height,
                                     uint16_t turn_cw);
void mqttPublishClimateTemperature(const char* entity_id,
                                   float temperature,
                                   bool use_range = false,
                                   float target_low = 0.0f,
                                   float target_high = 0.0f);
void mqttPublishClimateHumidity(const char* entity_id, float humidity);
void mqttPublishClimateHvacMode(const char* entity_id, const char* hvac_mode);
void mqttPublishClimatePresetMode(const char* entity_id, const char* preset_mode);
void mqttPublishClimateFanMode(const char* entity_id, const char* fan_mode);
void mqttPublishClimateSwingMode(const char* entity_id, const char* swing_mode);
void mqttPublishClimateHorizontalSwingMode(
    const char* entity_id, const char* swing_mode);
void mqttPublishCoverCommand(const char* entity_id,
                             const char* command,
                             int position = -1);
void mqttPublishLightCommand(const char* entity_id,
                             const char* state,
                             int brightness_pct,
                             bool has_color,
                             uint32_t color,
                             int color_temp_kelvin = -1);
void mqttPublishHistoryRequest(const char* entity_id,
                               uint16_t hours = 24,
                               uint16_t period_minutes = 5,
                               uint16_t points = 288);
// A history a popup is about to show (a finger came down on its tile): sent
// unless a fresh answer is stored or the same request is on its way; the
// popup's own request then replays the answer or waits for it.
void mqttPrefetchHistoryRequest(const char* entity_id,
                                uint16_t hours,
                                uint16_t period_minutes,
                                uint16_t points);
void mqttPublishBinaryHistoryRequest(const char* entity_id,
                                     uint16_t hours = 24,
                                     uint16_t max_transitions = 48);
void mqttPublishStateHistoryRequest(const char* entity_id,
                                    uint16_t hours = 24,
                                    uint16_t max_transitions = 48);
void mqttPublishWeatherRequest(const char* entity_id);
bool mqttPublishEnergyRequest(const char* period = "day");
void mqttPublishHomeSnapshot();
void mqttPublishDeviceSettings();
void mqttServiceLocalSensors();
void mqttReloadDynamicSlots(bool subscribe_all = false);
void mqttRequestDynamicSlotsReload(uint32_t quiet_ms = 3000);
// The screensaver's camera still in the screen's size, placed by `fit` and
// sent every `every` seconds, subscribed only while the screensaver shows it
// (link only; empty or null = none). Kept across reconnects.
void mqttSetLivePicture(const char* entity_id, uint8_t fit, uint8_t every);
// The Camera tiles' pictures (types/camera/picture.h): `count` entities with
// their route suffixes ("image/<w>x<h>..."), the whole set the tiles show
// now. New ones are subscribed, dropped ones unsubscribed (link only); kept
// across reconnects.
void mqttSetTilePictures(const String* entities, const String* suffixes, size_t count);
// A picture of a tile's video (types/camera/tile_video.h) was shown or given up:
// the Bridge may send the next one on `topic`.
void mqttPublishTileVideoShown(const char* topic);
void mqttServiceDynamicSlotsReload();
// Boot scan for setup(): is there a media tile in the stored configuration? The
// result sets the initial size of the MQTT receive buffer, because cover
// payloads reach about 19 KB.
bool mqttAnyMediaTileConfigured();

#endif // MQTT_HANDLERS_H
