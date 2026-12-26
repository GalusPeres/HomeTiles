#include "src/web/server/web_admin.h"
#include "src/web/server/web_admin_utils.h"
#include "src/core/diagnostics/crash_log.h"
#include "src/core/diagnostics/ui_screenshot.h"
#include "src/core/firmware/firmware_version.h"
#include <LittleFS.h>
#include <esp_core_dump.h>
#include <esp_partition.h>
#include <esp_vfs_fat.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <cerrno>
#include <stdlib.h>
#include <string.h>
#include <utility>
#if defined(DEVICE_GUITION_JC1060P470C)
#include "src/devices/guition_jc1060p470c/vendor/guition_sdmmc.h"
#elif defined(DEVICE_GUITION_JC1060P470C_V2)
#include "src/devices/guition_jc1060p470c_v2/vendor/guition_sdmmc.h"
#elif defined(DEVICE_GUITION_JC1060P470C_V3)
#include "src/devices/guition_jc1060p470c_v3/vendor/guition_sdmmc.h"
#endif
#include "src/web/server/handlers/web_admin_handler_utils.h"

using namespace web_admin_handlers;

void WebAdminServer::handleCreateScreenshot() {
  ui_screenshot::Picture picture;
  const char* error = "";
  String body;
  if (!ui_screenshot::take(picture, error)) {
    sendJsonError(server, 500, error);
    return;
  }
  if (!body.concat(reinterpret_cast<const char*>(picture.data()), picture.size())) {
    sendJsonError(server, 500, "Out of memory");
    return;
  }
  picture.reset();
  String filename = Device::profile().key;
  filename += "-ui-screenshot.jpg";
  server.sendHeader("Content-Disposition", "attachment; filename=\"" + filename + "\"");
  server.sendHeader("Cache-Control", "no-store");
  sendBesideDisplay(server, 200, "image/jpeg", std::move(body));
}

// ========== Crash diagnostics ==========
// The IDF panic handler writes each core dump to the coredump partition
// (see src/core/diagnostics/crash_log.h). These endpoints expose it without USB.
// The separate crashlog.txt lives in LittleFS and is not visible in the
// microSD-only file manager.

void WebAdminServer::handleCoreDumpDownload() {
  webAdminMarkActivity();
  size_t dump_addr = 0;
  size_t dump_size = 0;
  if (esp_core_dump_image_get(&dump_addr, &dump_size) != ESP_OK ||
      dump_size == 0) {
    server.send(404, "text/plain", "No core dump stored");
    return;
  }
  const esp_partition_t* part = esp_partition_find_first(
      ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, nullptr);
  if (!part || dump_addr < part->address ||
      dump_addr - part->address + dump_size > part->size) {
    server.send(500, "text/plain", "Core dump partition mismatch");
    return;
  }

  String filename = Device::profile().key;
  filename += "-coredump.bin";
  server.sendHeader("Content-Disposition",
                    "attachment; filename=\"" + filename + "\"");
  server.sendHeader("Cache-Control", "no-store");
  server.setContentLength(dump_size);
  server.send(200, "application/octet-stream", "");

  uint8_t buf[1024];
  size_t offset = dump_addr - part->address;
  size_t remaining = dump_size;
  while (remaining > 0) {
    const size_t chunk = remaining < sizeof(buf) ? remaining : sizeof(buf);
    if (esp_partition_read(part, offset, buf, chunk) != ESP_OK) break;
    server.sendContent(reinterpret_cast<const char*>(buf), chunk);
    offset += chunk;
    remaining -= chunk;
    yield();
  }
}

void WebAdminServer::handleCoreDumpErase() {
  webAdminMarkActivity();
#if defined(DEVICE_ESP32_S3_RGB_480)
  Device::ScopedStorageWrite storage_write;
#endif
  const esp_err_t err = esp_core_dump_image_erase();
  if (err != ESP_OK) {
    sendJsonError(server, 500, String("Erase failed: ") + esp_err_to_name(err));
    return;
  }
  CrashLog::coreDumpErased();
  server.send(200, "application/json", "{\"success\":true}");
}

void WebAdminServer::handleCrashLogDownload() {
  webAdminMarkActivity();
  File file = LittleFS.open(CrashLog::kLogPath, FILE_READ);
  if (!file) {
    server.send(404, "text/plain", "No crash log stored");
    return;
  }
  server.sendHeader("Content-Disposition",
                    "attachment; filename=\"crashlog.txt\"");
  server.sendHeader("Cache-Control", "no-store");
  server.streamFile(file, "text/plain");
  file.close();
}

void WebAdminServer::handleSdDiagnosticsDownload() {
  webAdminMarkActivity();

  String report;
  report.reserve(1400);
  report += "HomeTiles SD diagnostic report\n";
  report += "Firmware: hometiles-";
  report += FW_VERSION;
  report += '\n';
  report += "Device profile: ";
  report += Device::profile().key;
  report += '\n';
  report += "Generated at uptime: ";
  report += String(millis());
  report += " ms\n";
  report += "Mode: live on-demand check; no diagnostic history is kept in RAM or flash\n";
  report += "Test: create directory, write/read 16 bytes, remove file and directory\n\n";

  auto send_report = [&]() {
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "text/plain; charset=utf-8", report);
  };
  auto append_errno = [&](const char* phase, int error_number) {
    report += "Result: FAIL\nPhase: ";
    report += phase ? phase : "unknown";
    report += "\nerrno: ";
    report += String(error_number);
    report += " (";
    report += error_number ? strerror(error_number) : "not provided by filesystem";
    report += ")\n";
  };

  const bool ready = Device::sdReady();
#if defined(DEVICE_GUITION_JC1060P470C) || defined(DEVICE_GUITION_JC1060P470C_V2) || \
    defined(DEVICE_GUITION_JC1060P470C_V3)
  report += "SD bus: SDMMC slot 0, 4-bit, CLK=43 CMD=44 D0-D3=39-42\n";
  report += "SD power: LDO VO4, GPIO45 active-low, 200 ms reset before each mount attempt\n";
  report += "Last driver phase: ";
  report += JC1060SDMMC.lastErrorPhase();
  report += "\nLast driver result: ";
  report += esp_err_to_name(JC1060SDMMC.lastError());
  report += " (0x";
  report += String(static_cast<unsigned>(JC1060SDMMC.lastError()), HEX);
  report += ")\n";
#endif
  report += "Mounted: ";
  report += ready ? "yes\n" : "no\n";
  if (!ready) {
    report += "Result: FAIL\nPhase: mount/card availability\n";
    send_report();
    return;
  }

  fs::FS& fs = Device::sdFS();
  uint64_t capacity = 0;
  uint64_t free_bytes = 0;
  const char* mountpoint = fs.mountpoint();
  const esp_err_t info_result = mountpoint
                                    ? esp_vfs_fat_info(mountpoint, &capacity,
                                                       &free_bytes)
                                    : ESP_ERR_INVALID_STATE;
  if (info_result == ESP_OK) {
    report += "Capacity: ";
    report += String(static_cast<unsigned long long>(capacity));
    report += " bytes\nUsed: ";
    report += String(static_cast<unsigned long long>(capacity - free_bytes));
    report += " bytes\n";
  } else {
    report += "Capacity: unavailable (";
    report += esp_err_to_name(info_result);
    report += ")\n";
  }

  char directory[56] = {};
  char file_path[80] = {};
  const unsigned long nonce = static_cast<unsigned long>(esp_random());
  snprintf(directory, sizeof(directory), "/.hometiles-sd-check-%08lx", nonce);
  snprintf(file_path, sizeof(file_path), "%s/probe.bin", directory);
  static constexpr uint8_t kProbeData[] = {
      0x48, 0x6f, 0x6d, 0x65, 0x54, 0x69, 0x6c, 0x65,
      0x73, 0x2d, 0x53, 0x44, 0x2d, 0x52, 0x57, 0x0a,
  };

  errno = 0;
  if (!fs.mkdir(directory)) {
    append_errno("mkdir", errno);
    send_report();
    return;
  }

  errno = 0;
  File output = fs.open(file_path, FILE_WRITE);
  if (!output) {
    const int saved_errno = errno;
    fs.rmdir(directory);
    append_errno("open for write", saved_errno);
    send_report();
    return;
  }

  errno = 0;
  const size_t written = output.write(kProbeData, sizeof(kProbeData));
  output.flush();
  const int write_error = output.getWriteError();
  output.close();
  if (written != sizeof(kProbeData) || write_error != 0) {
    const int saved_errno = errno;
    fs.remove(file_path);
    fs.rmdir(directory);
    append_errno("write/flush", saved_errno);
    report += "Written: ";
    report += String(written);
    report += "/";
    report += String(sizeof(kProbeData));
    report += " bytes\nPrint error: ";
    report += String(write_error);
    report += '\n';
    send_report();
    return;
  }

  errno = 0;
  File input = fs.open(file_path, FILE_READ);
  if (!input) {
    const int saved_errno = errno;
    fs.remove(file_path);
    fs.rmdir(directory);
    append_errno("open for readback", saved_errno);
    send_report();
    return;
  }

  uint8_t readback[sizeof(kProbeData)] = {};
  const size_t read_count = input.read(readback, sizeof(readback));
  input.close();
  if (read_count != sizeof(readback) ||
      memcmp(readback, kProbeData, sizeof(readback)) != 0) {
    const int saved_errno = errno;
    fs.remove(file_path);
    fs.rmdir(directory);
    append_errno("readback verification", saved_errno);
    report += "Read: ";
    report += String(read_count);
    report += "/";
    report += String(sizeof(readback));
    report += " bytes\n";
    send_report();
    return;
  }

  errno = 0;
  const bool file_removed = fs.remove(file_path);
  const int remove_errno = errno;
  errno = 0;
  const bool directory_removed = fs.rmdir(directory);
  const int rmdir_errno = errno;
  if (!file_removed || !directory_removed) {
    append_errno(!file_removed ? "remove probe file" : "remove probe directory",
                 !file_removed ? remove_errno : rmdir_errno);
    send_report();
    return;
  }

  report += "Result: PASS\n";
  report += "The card completed mkdir/write/read/remove successfully.\n";

  send_report();
}
