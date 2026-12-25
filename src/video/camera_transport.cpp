#include "src/video/camera_transport.h"

#include <Arduino.h>
#include <Preferences.h>

#include "src/core/firmware/firmware_version.h"

namespace camera_transport {
namespace {

constexpr char kNamespace[] = "camstream";
constexpr char kRunKey[] = "fast_run";    // the running level + 1, 0: none
constexpr char kRunFirmwareKey[] = "run_fw";  // the firmware kRunKey was set by
constexpr char kSafeKey[] = "safe_fw";    // the firmware kSafeLevelKey is for
constexpr char kSafeLevelKey[] = "safe_lvl";

// Fastest first; the last one is the safe way.
constexpr Request kLevels[] = {
#if defined(CONFIG_IDF_TARGET_ESP32P4)
    {32 * 1024, 4, true},
#endif
    {32 * 1024, 2, true},
    {8 * 1024, 1, false},
};
constexpr uint8_t kSafeLevel = sizeof(kLevels) / sizeof(kLevels[0]) - 1;

bool g_ready = false;
uint8_t g_level = 0;
bool g_run_marked = false;

uint8_t limited(uint8_t level) { return level < kSafeLevel ? level : kSafeLevel; }

void write_run_mark(uint8_t mark) {
  Preferences prefs;
  if (!prefs.begin(kNamespace, false)) return;
  if (mark) prefs.putString(kRunFirmwareKey, FW_VERSION);
  prefs.putUChar(kRunKey, mark);
  prefs.end();
  g_run_marked = mark != 0;
}

void log_level(const char* why) {
  Serial.printf("[CameraTransport] %u KB x %u: %s\n", static_cast<unsigned>(kLevels[g_level].chunk_bytes / 1024),
                static_cast<unsigned>(kLevels[g_level].window), why);
}

// Once per boot: a mark left from the last boot means it ended while a fast
// stream ran (a crash or wedge restart), so this firmware keeps the next
// slower one. Another firmware's mark is none of this one's: b62 crashed, and
// b63, installed before the next stream, went slow for it (2026-12-25).
void ensure_ready() {
  if (g_ready) return;
  g_ready = true;
  Preferences prefs;
  if (!prefs.begin(kNamespace, false)) return;
  // The mark names the level that ran by its number + 1: the next one's.
  const uint8_t next = prefs.getUChar(kRunKey, 0);
  if (next) prefs.putUChar(kRunKey, 0);
  if (next && prefs.getString(kRunFirmwareKey, "") == FW_VERSION) {
    g_level = limited(next);
    prefs.putString(kSafeKey, FW_VERSION);
    prefs.putUChar(kSafeLevelKey, g_level);
    log_level("the last restart came while a fast stream ran, kept for this firmware");
  } else if (prefs.getString(kSafeKey, "") == FW_VERSION) {
    g_level = limited(prefs.getUChar(kSafeLevelKey, kSafeLevel));
    log_level("a fast stream ended in a restart of this firmware");
  }
  prefs.end();
}

}  // namespace

Request request() {
  ensure_ready();
  return kLevels[g_level];
}

void stream_started(bool fast) {
  ensure_ready();
  if (fast && !g_run_marked) write_run_mark(g_level + 1);
}

void popup_closed() {
  if (g_run_marked) write_run_mark(0);
}

void planned_restart() {
  if (g_run_marked) write_run_mark(0);
}

void fall_back(const char* reason) {
  ensure_ready();
  if (g_level >= kSafeLevel) return;
  ++g_level;
  // The stream that starts next marks its own level.
  if (g_run_marked) write_run_mark(0);
  log_level(reason ? reason : "");
}

}  // namespace camera_transport
