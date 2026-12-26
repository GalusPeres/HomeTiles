// HomeTiles' flash file system is the folder <data>/files.
#include <LittleFS.h>

#include <dirent.h>
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

#include <string>

#include "ht_linux.h"
#include "vfs_api.h"

using namespace fs;

namespace {
const std::string& mount_dir() { static const std::string dir = ht_linux_data_dir() + "/files"; return dir; }
size_t used_below(const std::string& dir) {
  size_t sum = 0;
  DIR* d = opendir(dir.c_str());
  if (!d) return 0;
  while (const dirent* e = readdir(d)) {
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    const std::string path = dir + "/" + e->d_name;
    struct stat st{};
    if (lstat(path.c_str(), &st) != 0) continue;
    sum += S_ISDIR(st.st_mode) ? used_below(path) : static_cast<size_t>(st.st_size);
  }
  closedir(d);
  return sum;
}
}  // namespace

LittleFSFS::LittleFSFS() : FS(FSImplPtr(new VFSImpl())), partitionLabel_(nullptr) {}
LittleFSFS::~LittleFSFS() {}
bool LittleFSFS::begin(bool, const char*, uint8_t, const char*) {
  ::mkdir(ht_linux_data_dir().c_str(), 0700);
  if (::mkdir(mount_dir().c_str(), 0700) != 0 && errno != EEXIST) return false;
  _impl->mountpoint(mount_dir().c_str());
  return true;
}
void LittleFSFS::end() {}
// Never from here: the folder may hold the user's only copy.
bool LittleFSFS::format() { return false; }
size_t LittleFSFS::usedBytes() { return used_below(mount_dir()); }
size_t LittleFSFS::totalBytes() {
  struct statvfs st{};
  if (statvfs(mount_dir().c_str(), &st) != 0) return 0;
  const unsigned long long free = static_cast<unsigned long long>(st.f_bavail) * st.f_frsize;
  const size_t room = free > (256ull << 20) ? size_t{256} << 20 : static_cast<size_t>(free);
  return usedBytes() + room;
}
LittleFSFS LittleFS;
