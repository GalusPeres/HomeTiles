#include "src/types/weather/hourly.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "src/core/config/config_manager.h"
#include "src/core/json_scan.h"
#include "src/types/clock/clock_format.h"
#include "src/types/weather/weather_icons.h"
#include "src/types/weather/widgets.h"

namespace weather_hours {

uint8_t next(const char* json, int length, const char* today, int hour, Hour* out, uint8_t most) {
  if (!json || !out || !most) return 0;
  int cursor = hometiles_json::arrayStart(json, length, "forecast_hourly");
  if (cursor < 0) return 0;
  uint8_t count = 0;
  int from = 0;
  int to = 0;
  while (count < most && hometiles_json::nextObjectInArray(json, length, &cursor, &from, &to)) {
    const char* entry = json + from;
    const int size = to - from;
    int a = 0;
    int b = 0;
    float number = 0.0f;
    if (!hometiles_json::stringSpan(entry, size, "d", &a, &b) || b - a != 10 ||
        !hometiles_json::number(entry, size, "h", &number)) {
      continue;
    }
    Hour& item = out[count];
    item = Hour{};
    memcpy(item.date, entry + a, 10);
    item.date[10] = '\0';
    item.hour = static_cast<int>(number);
    if (today && *today) {
      const int day = strcmp(item.date, today);
      if (day < 0 || (day == 0 && item.hour <= hour)) continue;
    }
    auto text = [&](const char* key, String& into) {
      int c = 0;
      int d = 0;
      if (!hometiles_json::stringSpan(entry, size, key, &c, &d)) return;
      char word[40];
      const int n = d - c < static_cast<int>(sizeof(word)) - 1 ? d - c : static_cast<int>(sizeof(word)) - 1;
      memcpy(word, entry + c, static_cast<size_t>(n));
      word[n] = '\0';
      into = word;
    };
    text("c", item.condition);
    if (!item.condition.length()) text("i", item.icon);
    item.has_temp = hometiles_json::number(entry, size, "t", &item.temp);
    item.has_probability = hometiles_json::number(entry, size, "pp", &item.probability);
    item.has_amount = hometiles_json::number(entry, size, "p", &item.amount);
    ++count;
  }
  return count;
}

bool amounts_only(const Hour* hours, uint8_t count) {
  for (uint8_t i = 0; i < count; ++i) {
    if (hours[i].has_probability) return false;
  }
  return true;
}

String preview_member(const char* json, int length) {
  char today[11];
  int hour = 0;
  now(today, hour);
  Hour hours[WEATHER_FORECAST_MAX];
  const uint8_t count = next(json, length, today, hour, hours, WEATHER_FORECAST_MAX);
  if (!count) return String();
  const bool amounts = amounts_only(hours, count);
  weather_icons::SunTimes sun;
  weather_icons::parse_sun(json, sun);
  String text = ",\"hours\":[";
  char part[96];
  for (uint8_t i = 0; i < count; ++i) {
    const Hour& item = hours[i];
    // Home Assistant's words: letters, digits, dashes and a colon.
    snprintf(part, sizeof(part), "%s{\"l\":\"%s\",\"%s\":\"%s\",\"n\":%d", i ? "," : "", label(item.hour).c_str(),
             item.condition.length() ? "c" : "i",
             item.condition.length() ? item.condition.c_str() : item.icon.c_str(),
             weather_icons::is_night(sun, item.date, item.hour * 60 + 30) ? 1 : 0);
    text += part;
    if (item.has_temp) {
      snprintf(part, sizeof(part), ",\"t\":%.2f", static_cast<double>(item.temp));
      text += part;
    }
    if (amounts ? item.has_amount : item.has_probability) {
      snprintf(part, sizeof(part), ",\"r\":%.2f", static_cast<double>(amounts ? item.amount : roundf(item.probability)));
      text += part;
    }
    text += "}";
  }
  text += "],\"rain_unit\":\"";
  // In "units": the entries of the forecast have a number by the same name.
  int units = 0;
  int units_end = 0;
  int from = 0;
  int to = 0;
  String unit;
  if (amounts && hometiles_json::objectSpan(json, length, "units", &units, &units_end) &&
      hometiles_json::stringSpan(json + units, units_end - units, "precipitation", &from, &to) && to - from < 12) {
    for (int i = from; i < to; ++i) unit += json[units + i];
  }
  text += amounts ? (unit.length() ? unit.c_str() : "mm") : "%";
  text += "\"";
  return text;
}

String label(int hour24) {
  const DeviceConfig& cfg = configManager.getConfig();
  char text[8];
  clock_tile::hour_text(text, sizeof(text), hour24,
                        clock_tile::resolve_time_format(clock_tile::TIME_FORMAT_AUTO, cfg.global_time_format,
                                                        cfg.language));
  return String(text);
}

bool now(char (&today)[11], int& hour) {
  today[0] = '\0';
  hour = 0;
  const time_t moment = time(nullptr);
  if (moment < 1704067200) return false;
  struct tm local {};
  if (!localtime_r(&moment, &local)) return false;
  if (strftime(today, sizeof(today), "%Y-%m-%d", &local) == 0) return false;
  hour = local.tm_hour;
  return true;
}

}  // namespace weather_hours
