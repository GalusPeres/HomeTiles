#include "src/core/diagnostics/crash_log.h"

#include <LittleFS.h>
#include <esp_core_dump.h>
#include <esp_partition.h>
#include <esp_system.h>
#include <stdlib.h>

#include "src/core/diagnostics/crash_log_rules.h"
#include "src/core/firmware/firmware_version.h"
#include "src/devices/device.h"

namespace {

constexpr const char* kLogOldPath = "/crashlog.old.txt";
// Two lines: the fingerprint of the last logged dump, so later starts do not
// append it again, and the firmware that ran last.
constexpr const char* kStatePath = "/crashlog.state";
constexpr size_t kLogRotateBytes = 24 * 1024;

const char* resetReasonName(esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON: return "power-on";
    case ESP_RST_EXT: return "external pin reset";
    case ESP_RST_SW: return "software restart";
    case ESP_RST_PANIC: return "panic (exception/abort)";
    case ESP_RST_INT_WDT: return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog";
    case ESP_RST_WDT: return "other watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep wakeup";
    case ESP_RST_BROWNOUT: return "brownout (supply voltage dip)";
    case ESP_RST_SDIO: return "sdio reset";
    case ESP_RST_USB: return "USB port opened";
    case ESP_RST_PWR_GLITCH: return "power glitch";
    case ESP_RST_CPU_LOCKUP: return "cpu lockup (double exception)";
    default: return "unknown";
  }
}

crash_log_rules::Reset resetKind(esp_reset_reason_t reason) {
  using crash_log_rules::Reset;
  switch (reason) {
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_CPU_LOCKUP:
      return Reset::Crash;
    case ESP_RST_BROWNOUT:
    case ESP_RST_PWR_GLITCH:
      return Reset::Power;
    case ESP_RST_WDT:
      return Reset::Watchdog;
    default:
      return Reset::Normal;
  }
}

// The dump partition changes only in a crash, which restarts the panel, and by
// the Web Admin's erase button. Asking again means reading and checksumming
// the whole dump; every load of the Web Admin did it twice, in the UI loop,
// and logged an error for a partition without a valid one.
enum class StoredDump : uint8_t { Unknown, None, Valid };
StoredDump g_stored_dump = StoredDump::Unknown;
String g_stored_dump_line;

// Identify a dump across reboots using PC, TCB, RA and its size.
String dumpFingerprint(const esp_core_dump_summary_t& s) {
  size_t addr = 0;
  size_t size = 0;
  esp_core_dump_image_get(&addr, &size);
  char buf[48];
#if defined(CONFIG_IDF_TARGET_ESP32S3)
  const unsigned long return_address =
      static_cast<unsigned long>(s.ex_info.exc_a[0]);
#else
  const unsigned long return_address =
      static_cast<unsigned long>(s.ex_info.ra);
#endif
  snprintf(buf, sizeof(buf), "%08lx-%08lx-%08lx-%08x",
           static_cast<unsigned long>(s.exc_pc),
           static_cast<unsigned long>(s.exc_tcb),
           return_address,
           static_cast<unsigned>(size));
  return String(buf);
}

struct State {
  String fingerprint;
  String firmware;
};

State readState() {
  State state;
  File f = LittleFS.open(kStatePath, FILE_READ);
  if (!f) return state;
  state.fingerprint = f.readStringUntil('\n');
  state.firmware = f.readStringUntil('\n');
  f.close();
  state.fingerprint.trim();
  state.firmware.trim();
  return state;
}

void storeState(const State& state) {
  File f = LittleFS.open(kStatePath, FILE_WRITE);
  if (!f) return;
  f.println(state.fingerprint);
  f.println(state.firmware);
  f.close();
}

void rotateLogIfNeeded() {
  File f = LittleFS.open(CrashLog::kLogPath, FILE_READ);
  if (!f) return;
  const size_t size = f.size();
  f.close();
  if (size < kLogRotateBytes) return;
  LittleFS.remove(kLogOldPath);
  LittleFS.rename(CrashLog::kLogPath, kLogOldPath);
}

void appendSummary(File& f, const esp_core_dump_summary_t& s) {
  f.printf("Crashed task: %s\n", s.exc_task);
#if defined(CONFIG_IDF_TARGET_ESP32S3)
  f.printf("PC=0x%08lx A0=0x%08lx A1=0x%08lx\n",
           static_cast<unsigned long>(s.exc_pc),
           static_cast<unsigned long>(s.ex_info.exc_a[0]),
           static_cast<unsigned long>(s.ex_info.exc_a[1]));
  f.printf("EXCCAUSE=0x%08lx EXCVADDR=0x%08lx\n",
           static_cast<unsigned long>(s.ex_info.exc_cause),
           static_cast<unsigned long>(s.ex_info.exc_vaddr));
  f.printf("A0-A7: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx\n",
           static_cast<unsigned long>(s.ex_info.exc_a[0]),
           static_cast<unsigned long>(s.ex_info.exc_a[1]),
           static_cast<unsigned long>(s.ex_info.exc_a[2]),
           static_cast<unsigned long>(s.ex_info.exc_a[3]),
           static_cast<unsigned long>(s.ex_info.exc_a[4]),
           static_cast<unsigned long>(s.ex_info.exc_a[5]),
           static_cast<unsigned long>(s.ex_info.exc_a[6]),
           static_cast<unsigned long>(s.ex_info.exc_a[7]));
#else
  f.printf("PC=0x%08lx RA=0x%08lx SP=0x%08lx\n",
           static_cast<unsigned long>(s.exc_pc),
           static_cast<unsigned long>(s.ex_info.ra),
           static_cast<unsigned long>(s.ex_info.sp));
  f.printf("MCAUSE=0x%08lx MTVAL=0x%08lx MSTATUS=0x%08lx\n",
           static_cast<unsigned long>(s.ex_info.mcause),
           static_cast<unsigned long>(s.ex_info.mtval),
           static_cast<unsigned long>(s.ex_info.mstatus));
  f.printf("A0-A7: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx\n",
           static_cast<unsigned long>(s.ex_info.exc_a[0]),
           static_cast<unsigned long>(s.ex_info.exc_a[1]),
           static_cast<unsigned long>(s.ex_info.exc_a[2]),
           static_cast<unsigned long>(s.ex_info.exc_a[3]),
           static_cast<unsigned long>(s.ex_info.exc_a[4]),
           static_cast<unsigned long>(s.ex_info.exc_a[5]),
           static_cast<unsigned long>(s.ex_info.exc_a[6]),
           static_cast<unsigned long>(s.ex_info.exc_a[7]));
#endif
  f.printf("App ELF SHA256: %s\n",
           reinterpret_cast<const char*>(s.app_elf_sha256));
  f.print("Full core dump stored in flash - download via web admin "
          "(Crash Report section / GET /api/coredump)\n");
}

}  // namespace

namespace CrashLog {

bool hasCoreDump() {
  if (g_stored_dump == StoredDump::Unknown) {
    g_stored_dump = esp_core_dump_image_check() == ESP_OK ? StoredDump::Valid : StoredDump::None;
  }
  return g_stored_dump == StoredDump::Valid;
}

void coreDumpErased() {
  g_stored_dump = StoredDump::None;
  g_stored_dump_line = String();
}

// ESP-IDF's own call erases the whole partition with a single command of the
// flash. Until that is through, some tenths of a second, both cores wait and an
// ESP32-S3's panel gets no picture; a Guition S3 stayed black after it
// (2026-12-27). Sector by sector the panel keeps its picture, as with a tile
// that is saved.
esp_err_t eraseCoreDump() {
  const esp_partition_t* part =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, nullptr);
  if (!part) return ESP_ERR_NOT_FOUND;
  Device::ScopedStorageWrite storage_write(Device::StorageWrite::SmallFiles);
  // The first one holds the size: without it there is no dump any more.
  for (size_t at = 0; at < part->size; at += part->erase_size) {
    const esp_err_t err = esp_partition_erase_range(part, at, part->erase_size);
    if (err != ESP_OK) return err;
    if (at == 0) coreDumpErased();
    delay(1);
  }
  // "No dump" also in an encrypted flash, where erased does not read as 0xFF.
  const uint32_t none[4] = {0xFFFFFFFF};
  return esp_partition_write(part, 0, none, sizeof(none));
}

String coreDumpSummaryLine() {
  if (!hasCoreDump()) return String();
  if (g_stored_dump_line.length()) return g_stored_dump_line;
  auto* s = static_cast<esp_core_dump_summary_t*>(
      calloc(1, sizeof(esp_core_dump_summary_t)));
  if (!s) return String();
  String line;
  if (esp_core_dump_get_summary(s) == ESP_OK) {
    char buf[96];
#if defined(CONFIG_IDF_TARGET_ESP32S3)
    snprintf(buf, sizeof(buf), "task=%s pc=0x%08lx exccause=0x%lx",
             s->exc_task,
             static_cast<unsigned long>(s->exc_pc),
             static_cast<unsigned long>(s->ex_info.exc_cause));
#else
    snprintf(buf, sizeof(buf), "task=%s pc=0x%08lx mcause=0x%lx",
             s->exc_task,
             static_cast<unsigned long>(s->exc_pc),
             static_cast<unsigned long>(s->ex_info.mcause));
#endif
    line = buf;
  }
  free(s);
  g_stored_dump_line = line;
  return line;
}

void logBootDiagnostics() {
  const esp_reset_reason_t reason = esp_reset_reason();

  auto* summary = static_cast<esp_core_dump_summary_t*>(
      calloc(1, sizeof(esp_core_dump_summary_t)));
  const bool dump_valid =
      summary && hasCoreDump() && esp_core_dump_get_summary(summary) == ESP_OK;

  Serial.printf("[CrashLog] Reset reason: %s%s\n", resetReasonName(reason),
                dump_valid ? " | Core dump present in flash" : "");

  State state = readState();
  const bool first_start = state.firmware != FW_VERSION;
  const String fingerprint = dump_valid ? dumpFingerprint(*summary) : String();
  const crash_log_rules::Entry entry = crash_log_rules::entry(
      {resetKind(reason), first_start, dump_valid, fingerprint == state.fingerprint});
  if (!entry.write && !first_start) {
    free(summary);
    return;
  }

  Device::ScopedStorageWrite storage_write;
  state.firmware = FW_VERSION;
  if (entry.dump) state.fingerprint = fingerprint;
  if (first_start || entry.dump) storeState(state);
  if (!entry.write) {
    free(summary);
    return;
  }
  rotateLogIfNeeded();
  File f = LittleFS.open(kLogPath, FILE_APPEND);
  if (!f) {
    Serial.println("[CrashLog] Unable to write crashlog.txt");
    free(summary);
    return;
  }

  f.printf("=== Boot after abnormal reset | firmware %s (%s) ===\n",
           FW_VERSION, entry.earlier ? "earlier crash" : resetReasonName(reason));
  if (entry.dump) {
    if (entry.earlier) f.print("Found a stored core dump from an earlier crash:\n");
    appendSummary(f, *summary);
  } else if (dump_valid) {
    f.print("No new core dump; the stored one is from an earlier crash\n");
  } else {
    f.print("No core dump stored (brownout/power loss does not write one)\n");
  }
  f.print("\n");
  f.close();
  free(summary);
  Serial.printf("[CrashLog] Crash recorded -> %s\n", kLogPath);
}

void appendOtaFailureReport(const char* target_tag, const String& error,
                            const String& detail) {
  Device::ScopedStorageWrite storage_write;
  rotateLogIfNeeded();
  File f = LittleFS.open(kLogPath, FILE_APPEND);
  if (!f) {
    Serial.println("[CrashLog] Unable to write crashlog.txt");
    return;
  }
  f.printf("=== OTA install failed | firmware %s -> %s ===\n", FW_VERSION,
           (target_tag && *target_tag) ? target_tag : "?");
  f.printf("Error: %s\n", error.c_str());
  if (detail.length()) {
    f.print(detail);
    if (!detail.endsWith("\n")) f.print("\n");
  }
  f.print("Device performed a safe automatic restart (no crash, no core "
          "dump)\n\n");
  f.close();
  Serial.printf("[CrashLog] OTA failure report recorded -> %s\n", kLogPath);
}

void appendNetworkWedgeReport(const String& detail) {
  Device::ScopedStorageWrite storage_write;
  rotateLogIfNeeded();
  File f = LittleFS.open(kLogPath, FILE_APPEND);
  if (!f) {
    Serial.println("[CrashLog] Unable to write crashlog.txt");
    return;
  }
  f.printf("=== WiFi driver wedge | firmware %s ===\n", FW_VERSION);
  if (detail.length()) {
    f.print(detail);
    if (!detail.endsWith("\n")) f.print("\n");
  }
  f.close();
  Serial.printf("[CrashLog] Wi-Fi wedge recorded -> %s\n", kLogPath);
}

void appendDisplayPipelineTimeoutReport(const String& detail) {
  Device::ScopedStorageWrite storage_write;
  rotateLogIfNeeded();
  File f = LittleFS.open(kLogPath, FILE_APPEND);
  if (!f) {
    Serial.println("[CrashLog] Unable to write display pipeline timeout report");
    return;
  }
  f.printf("=== P4 display pipeline timeout | firmware %s ===\n", FW_VERSION);
  if (detail.length()) {
    f.print(detail);
    if (!detail.endsWith("\n")) f.print("\n");
  }
  f.print("Device performed a fail-closed software restart; no core dump is "
          "expected.\n\n");
  f.close();
  Serial.printf("[CrashLog] Display pipeline timeout report written -> %s\n",
                kLogPath);
}

void appendPanelStreamReport(const char* detail) {
  Device::ScopedStorageWrite storage_write(Device::StorageWrite::SmallFiles);
  rotateLogIfNeeded();
  File f = LittleFS.open(kLogPath, FILE_APPEND);
  if (!f) return;
  f.printf("=== The panel's picture stopped | firmware %s ===\n%s\n\n", FW_VERSION, detail);
  f.close();
}

}  // namespace CrashLog
