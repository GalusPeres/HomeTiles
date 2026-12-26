// The Windows build's localtime() and mktime() (platform/windows/tz_win.cpp)
// against the time zone database: tests/windows_time_test.sh builds this for
// Windows, runs it there and compares every line with Python's zoneinfo.
// Output: zone, time, then year month day hour minute second weekday
// yearday summer-time, and whether mktime() gave the time back.
#include <stdio.h>
#include <time.h>

extern "C" void ht_tz_set(const char* rules);

int main() {
  static const char* const kZones[][2] = {
      {"CET-1CEST,M3.5.0,M10.5.0/3", "Europe/Berlin"},
      {"GMT0BST,M3.5.0/1,M10.5.0", "Europe/London"},
      {"EST5EDT,M3.2.0,M11.1.0", "America/New_York"},
      {"AEST-10AEDT,M10.1.0,M4.1.0/3", "Australia/Sydney"},
      {"NZST-12NZDT,M9.5.0,M4.1.0/3", "Pacific/Auckland"},
      {"<+03>-3", "Europe/Istanbul"},
      {"IST-5:30", "Asia/Kolkata"},
      {"UTC0", "UTC"},
  };
  const time_t from = 1767225600;  // 2026-01-01 00:00 UTC
  const time_t to = 1830297600;    // 2028-01-01 00:00 UTC
  for (const auto& zone : kZones) {
    ht_tz_set(zone[0]);
    for (time_t t = from; t < to; t += 1800) {
      struct tm tm;
      localtime_r(&t, &tm);
      struct tm again = tm;
      const time_t back = mktime(&again);
      printf("%s %lld %d %d %d %d %d %d %d %d %d %d\n", zone[1], static_cast<long long>(t), tm.tm_year + 1900, tm.tm_mon + 1,
             tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, tm.tm_wday, tm.tm_yday, tm.tm_isdst, back == t ? 1 : 0);
    }
  }
  return 0;
}
