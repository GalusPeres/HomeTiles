// localtime() and mktime() of the Windows build, with POSIX time zone rules
// like the ESP32's and Linux's C library: HomeTiles sets TZ to strings such
// as "CET-1CEST,M3.5.0,M10.5.0/3". Windows' own C library reads only
// "CET-1CEST" of that and changes to summer time by US rules, two weeks off.
// MinGW's time.h names these functions _localtime64, _localtime64_s and
// _mktime64; defined here, they replace Windows' for the whole program.
// Set by setenv("TZ") (os_win.cpp) and tzset().
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <mutex>

namespace {

struct Rule {
  char kind = 'M';  // 'J': Jn (1..365, no Feb 29), 'D': n (0..365), 'M': Mm.w.d
  int m = 0, w = 0, d = 0, n = 0;
  long secs = 7200;  // local time of the change, default 02:00
};

struct Zone {
  long std_off = 0;  // seconds west of Greenwich, as POSIX writes them
  long dst_off = 0;
  bool has_dst = false;
  Rule start, end;
};

std::mutex g_mutex;
Zone g_zone;
bool g_loaded = false;

int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

void civil_from_days(int64_t z, int64_t& y, unsigned& m, unsigned& d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  y = static_cast<int64_t>(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y += m <= 2;
}

bool leap(int64_t y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
int64_t floor_div(int64_t a, int64_t b) { return a / b - ((a % b) != 0 && ((a < 0) != (b < 0))); }

// A name: letters, or anything between < and >.
bool parse_name(const char*& p) {
  if (*p == '<') {
    const char* close = strchr(p, '>');
    if (!close) return false;
    p = close + 1;
    return true;
  }
  const char* start = p;
  while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) ++p;
  return p - start >= 3;
}

// [+|-]hh[:mm[:ss]]
bool parse_hms(const char*& p, long& out) {
  long sign = 1;
  if (*p == '+' || *p == '-') sign = *p++ == '-' ? -1 : 1;
  if (*p < '0' || *p > '9') return false;
  long parts[3] = {0, 0, 0};
  for (int i = 0; i < 3; ++i) {
    long v = 0;
    while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0');
    parts[i] = v;
    if (i < 2 && *p == ':' && p[1] >= '0' && p[1] <= '9') ++p;
    else break;
  }
  out = sign * (parts[0] * 3600 + parts[1] * 60 + parts[2]);
  return true;
}

bool parse_number(const char*& p, int& out) {
  if (*p < '0' || *p > '9') return false;
  out = 0;
  while (*p >= '0' && *p <= '9') out = out * 10 + (*p++ - '0');
  return true;
}

bool parse_rule(const char*& p, Rule& r) {
  r = Rule{};
  if (*p == 'M') {
    ++p;
    r.kind = 'M';
    if (!parse_number(p, r.m) || *p++ != '.' || !parse_number(p, r.w) || *p++ != '.' || !parse_number(p, r.d)) return false;
    if (r.m < 1 || r.m > 12 || r.w < 1 || r.w > 5 || r.d < 0 || r.d > 6) return false;
  } else if (*p == 'J') {
    ++p;
    r.kind = 'J';
    if (!parse_number(p, r.n) || r.n < 1 || r.n > 365) return false;
  } else {
    r.kind = 'D';
    if (!parse_number(p, r.n) || r.n > 365) return false;
  }
  if (*p == '/') {
    ++p;
    if (!parse_hms(p, r.secs)) return false;
  }
  return true;
}

// Unset, empty or unreadable: UTC, like the ESP32's library.
Zone parse(const char* tz) {
  Zone z;
  if (!tz || !*tz) return z;
  const char* p = tz;
  if (*p == ':') return z;
  if (!parse_name(p) || !parse_hms(p, z.std_off)) return Zone{};
  z.dst_off = z.std_off;
  if (!*p) return z;
  if (!parse_name(p)) return Zone{};
  z.has_dst = true;
  z.dst_off = z.std_off - 3600;
  if (*p && *p != ',' && !parse_hms(p, z.dst_off)) return Zone{};
  if (!*p) {
    // No rules: the US ones, as glibc and newlib take them.
    z.start = Rule{'M', 3, 2, 0, 0, 7200};
    z.end = Rule{'M', 11, 1, 0, 0, 7200};
    return z;
  }
  if (*p++ != ',' || !parse_rule(p, z.start) || *p++ != ',' || !parse_rule(p, z.end) || *p) return Zone{};
  return z;
}

// Local seconds (in the time that is valid before the change) of a rule.
int64_t rule_local(int64_t year, const Rule& r) {
  const int64_t jan1 = days_from_civil(year, 1, 1);
  int64_t yday = 0;
  if (r.kind == 'J') {
    yday = r.n - 1 + (leap(year) && r.n >= 60 ? 1 : 0);
  } else if (r.kind == 'D') {
    yday = r.n;
  } else {
    static const int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const int64_t first = days_from_civil(year, static_cast<unsigned>(r.m), 1);
    const int first_wday = static_cast<int>(((first + 4) % 7 + 7) % 7);
    int day = 1 + (r.d - first_wday + 7) % 7 + (r.w - 1) * 7;
    const int in_month = kDays[r.m - 1] + (r.m == 2 && leap(year) ? 1 : 0);
    if (day > in_month) day -= 7;
    yday = days_from_civil(year, static_cast<unsigned>(r.m), static_cast<unsigned>(day)) - jan1;
  }
  return (jan1 + yday) * 86400 + r.secs;
}

bool in_dst(const Zone& z, int64_t utc) {
  if (!z.has_dst) return false;
  int64_t y;
  unsigned m, d;
  civil_from_days(floor_div(utc - z.std_off, 86400), y, m, d);
  const int64_t start = rule_local(y, z.start) + z.std_off;
  const int64_t end = rule_local(y, z.end) + z.dst_off;
  return start < end ? (utc >= start && utc < end) : !(utc >= end && utc < start);
}

void fill(int64_t local, bool dst, struct tm* out) {
  const int64_t days = floor_div(local, 86400);
  const int64_t secs = local - days * 86400;
  int64_t y;
  unsigned m, d;
  civil_from_days(days, y, m, d);
  out->tm_year = static_cast<int>(y - 1900);
  out->tm_mon = static_cast<int>(m) - 1;
  out->tm_mday = static_cast<int>(d);
  out->tm_hour = static_cast<int>(secs / 3600);
  out->tm_min = static_cast<int>(secs / 60 % 60);
  out->tm_sec = static_cast<int>(secs % 60);
  out->tm_wday = static_cast<int>(((days + 4) % 7 + 7) % 7);
  out->tm_yday = static_cast<int>(days - days_from_civil(y, 1, 1));
  out->tm_isdst = dst ? 1 : 0;
}

Zone current() {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!g_loaded) { g_zone = parse(getenv("TZ")); g_loaded = true; }
  return g_zone;
}

void to_local(time_t t, struct tm* out) {
  const Zone z = current();
  const bool dst = in_dst(z, t);
  fill(static_cast<int64_t>(t) - (dst ? z.dst_off : z.std_off), dst, out);
}

}  // namespace

extern "C" {

void ht_tz_set(const char* rules) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_zone = parse(rules);
  g_loaded = true;
}

void _tzset(void) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_zone = parse(getenv("TZ"));
  g_loaded = true;
}
void tzset(void) { _tzset(); }

struct tm* localtime(const time_t* t) {
  static thread_local struct tm result;
  if (!t) { errno = EINVAL; return nullptr; }
  to_local(*t, &result);
  return &result;
}

errno_t localtime_s(struct tm* out, const time_t* t) {
  if (!out || !t) return EINVAL;
  to_local(*t, out);
  return 0;
}

time_t mktime(struct tm* tm) {
  if (!tm) { errno = EINVAL; return -1; }
  // Fields out of range carry over, as in every mktime().
  int64_t year = tm->tm_year + 1900LL;
  int64_t mon = tm->tm_mon;
  year += floor_div(mon, 12);
  mon -= floor_div(mon, 12) * 12;
  const int64_t local = (days_from_civil(year, static_cast<unsigned>(mon + 1), 1) + tm->tm_mday - 1) * 86400 +
                        tm->tm_hour * 3600LL + tm->tm_min * 60LL + tm->tm_sec;
  const Zone z = current();
  const int64_t as_std = local + z.std_off, as_dst = local + z.dst_off;
  const bool std_fits = !in_dst(z, as_std), dst_fits = z.has_dst && in_dst(z, as_dst);
  int64_t t;
  if (std_fits && dst_fits) t = tm->tm_isdst > 0 ? as_dst : as_std;  // the hour that comes twice
  else if (std_fits) t = as_std;
  else if (dst_fits) t = as_dst;
  else t = tm->tm_isdst > 0 ? as_dst : as_std;  // the hour that is skipped: on to summer time
  const bool dst = in_dst(z, t);
  fill(t - (dst ? z.dst_off : z.std_off), dst, tm);
  return static_cast<time_t>(t);
}

}  // extern "C"
