#include "src/types/timer/web_handler.h"

#include "src/types/timer/timer_preset.h"

// The Timer tile stores the shared fields (title, icon, icon colors,
// geometry) and its preset length in seconds (timer_length, 0 = a link
// tile; timer_preset.h). Fields of an earlier type of the tile go, so a
// later type change starts clean.
void apply_timer_fields_from_request(WebServer& server, Tile& tile) {
  tile.sensor_entity = "";
  tile.scene_alias = "";
  tile.sensor_display_mode = 0;
  const long seconds = server.hasArg("timer_length") ? server.arg("timer_length").toInt() : 0;
  tile.sensor_gauge_min = static_cast<int32_t>(
      timer_preset::seconds_of(seconds > 0 && seconds <= INT32_MAX ? static_cast<int32_t>(seconds) : 0));
  tile.sensor_gauge_max = 100;
}
