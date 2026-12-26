// The panel's microSD card is the folder <data>/sd: pictures for the
// screensaver, pixel animations and the Web Admin's file manager live there,
// like on a panel's card. On the Raspberry Pi images a FAT partition of its own
// is mounted on that folder (image/rootfs/etc/init.d/hometiles-sd), so the card
// can be filled from any PC; everywhere else it is a plain folder.
#include <FS.h>

#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <Arduino.h>

#include <mutex>
#include <string>

#include "ht_linux.h"
#include "vfs_api.h"

namespace {

class FolderFS : public fs::FS {
 public:
  FolderFS() : FS(fs::FSImplPtr(new VFSImpl())) {}
  void mount(const char* dir) { _impl->mountpoint(dir); }
};

// HOMETILES_SD names another folder (the Pi's picture partition).
const std::string& folder() {
  static const std::string dir = [] {
    const char* set = getenv("HOMETILES_SD");
    return set && *set ? std::string(set) : ht_linux_data_dir() + "/sd";
  }();
  return dir;
}

std::mutex g_mutex;
FolderFS g_sd;
bool g_ready = false;
bool g_told = false;
uint32_t g_tried_ms = 0;

}  // namespace

bool ht_linux_sd_ready() {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_ready) return true;
  // Like a card slot: a failed folder is looked at again, but not on every call.
  const uint32_t now = millis();
  if (g_tried_ms && now - g_tried_ms < 1500) return false;
  g_tried_ms = now ? now : 1;
  ::mkdir(ht_linux_data_dir().c_str(), 0700);
  if (::mkdir(folder().c_str(), 0700) != 0 && errno != EEXIST) {
    if (!g_told) Serial.printf("[Linux] SD folder %s: %s\n", folder().c_str(), strerror(errno));
    g_told = true;
    return false;
  }
#ifdef _WIN32
  const int wanted = R_OK | W_OK;  // Windows' access() refuses X_OK
#else
  const int wanted = R_OK | W_OK | X_OK;
#endif
  if (access(folder().c_str(), wanted) != 0) {
    if (!g_told) Serial.printf("[Linux] SD folder %s is not writable: %s\n", folder().c_str(), strerror(errno));
    g_told = true;
    return false;
  }
  g_sd.mount(folder().c_str());
  g_ready = true;
  Serial.printf("[Linux] SD card: %s\n", folder().c_str());
  return true;
}

fs::FS& ht_linux_sd() {
  ht_linux_sd_ready();
  return g_sd;
}
