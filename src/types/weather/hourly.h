#pragma once

#include <stdint.h>
#include <Arduino.h>

// The next hours of a weather payload's hourly forecast for the tile
// ("Forecast: Hours", #210). Read in place: the list holds up to a week.
namespace weather_hours {

struct Hour {
  char date[11] = "";  // YYYY-MM-DD, local
  int hour = 0;
  String condition;    // Home Assistant's word; the icon follows from it
  String icon;         // instead of a condition
  bool has_temp = false;
  float temp = 0.0f;
  bool has_probability = false;
  float probability = 0.0f;  // of rain, in percent
  bool has_amount = false;
  float amount = 0.0f;       // of rain, in the payload's unit
};

// The hours that have not begun yet at `hour` o'clock on `today` (an unknown
// day takes the list from its start). Returns how many it wrote.
uint8_t next(const char* json, int length, const char* today, int hour, Hour* out, uint8_t most);

// Whether these hours carry the rain's amount only, no probability.
bool amounts_only(const Hour* hours, uint8_t count);

// `,"hours":[{"l":"17:00","c":"rainy","n":0,"t":3,"r":60}, ...],"rain_unit":"%"`
// for the Web Admin preview, which draws the tile without the whole list;
// empty without hours.
String preview_member(const char* json, int length);

// "17:00", or "5pm" with the 12 hour clock of the settings.
String label(int hour24);

// Today and the current hour of the panel's clock; false without a time.
bool now(char (&today)[11], int& hour);

}  // namespace weather_hours
