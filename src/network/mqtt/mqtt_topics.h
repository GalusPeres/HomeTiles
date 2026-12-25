#ifndef MQTT_TOPICS_H
#define MQTT_TOPICS_H

#include <Arduino.h>

struct TopicSettings {
  String device_base;
  String ha_prefix;
};

enum class TopicKey : uint8_t {
  SENSOR_SOC = 0,
  SCENE_CMND,
  LIGHT_CMND,
  SWITCH_CMND,
  MEDIA_CMND,
  CLIMATE_CMND,
  COVER_CMND,
  CAMERA_CMND,
  CAMERA_STAT,
  STAT_CONN,
  STAT_IP,
  TELE_UP,
  DISPLAY_BRIGHTNESS_CMND,
  DISPLAY_BRIGHTNESS_STAT,
  SCREENSAVER_BRIGHTNESS_CMND,
  SCREENSAVER_BRIGHTNESS_STAT,
  DISPLAY_ROTATE_CMND,
  DISPLAY_ROTATE_STAT,
  DISPLAY_SLEEP_CMND,
  DISPLAY_SLEEP_STAT,
  SLEEP_MAINS_CMND,
  SLEEP_MAINS_STAT,
  SLEEP_BAT_CMND,
  SLEEP_BAT_STAT,
  // Built-in camera snapshots (exact camera profiles only subscribe).
  LOCAL_CAMERA_CMND,
  LOCAL_CAMERA_STAT,
  // The Bridge's answers to Lock and Alarm commands.
  LOCK_STAT,
  ALARM_STAT,
  // Speaker playback (exact speaker profiles only subscribe).
  AUDIO_CMND,
  AUDIO_STAT,
  // Assist microphone capture (exact speaker profiles with a mic only).
  ASSIST_CMND,
  ASSIST_STAT,
  ASSIST_AUDIO_STAT,
  // On-panel wake word detections (wake word profiles only publish).
  ASSIST_WAKE_STAT,
  // Voice timer requests (touch presets, pause, +1 min) to the Bridge
  // (voice_timer_contract.h).
  ASSIST_TIMER_STAT,
  // The status card's messages from Home Assistant and their dismissals
  // (panel_message_contract.h).
  MESSAGES_CMND,
  MESSAGES_STAT,
  // Home Assistant's theme and rotation selects (capabilities
  // display_theme, display_rotation).
  DISPLAY_THEME_CMND,
  DISPLAY_THEME_STAT,
  DISPLAY_ROTATION_CMND,
  DISPLAY_ROTATION_STAT,
  // The screensaver from Home Assistant (#176, capability
  // screensaver_control): show it now or end it (back to Home); its state is
  // the View state's mode. Its time and Back to Home's like sleep_mains.
  SCREENSAVER_CMND,
  SCREENSAVER_AFTER_CMND,
  SCREENSAVER_AFTER_STAT,
  HOME_AFTER_CMND,
  HOME_AFTER_STAT,
  // An open popup's closing time (capability popup_close), like home_after.
  POPUP_AFTER_CMND,
  POPUP_AFTER_STAT,
  // The night mode (#75, capability night_mode): its settings as one JSON
  // object; a command holds the fields to change.
  NIGHT_MODE_CMND,
  NIGHT_MODE_STAT,
  // The Audio page's speakers and the sounds they play (audio_out.h): panel
  // -> Bridge requests, not retained.
  SOUND_STAT,
  COUNT
};

class MqttTopicRegistry {
public:
  void begin(const TopicSettings& settings);

  const char* topic(TopicKey key) const;
  const String& deviceBase() const { return device_base_; }
  const String& haPrefix() const { return ha_prefix_; }

private:
  // No domain under the Home Assistant state prefix: the fixed routes run
  // before the tile routes and would swallow a tile's entity states.
  enum class TopicDomain : uint8_t {
    Sensor,
    Command,
    State,
    Telemetry
  };

  struct TopicDescriptor {
    TopicKey key;
    TopicDomain domain;
    const char* leaf;
  };

  String device_base_ = "hometiles";
  String ha_prefix_ = "ha/statestream";
  String sensor_root_;
  String command_root_;
  String state_root_;
  String telemetry_root_;

  static const TopicDescriptor kDescriptors[];
  String topics_[static_cast<size_t>(TopicKey::COUNT)];

  void buildTopics();
  String buildPath(TopicDomain domain, const char* leaf) const;
};

extern MqttTopicRegistry mqttTopics;

#endif // MQTT_TOPICS_H
