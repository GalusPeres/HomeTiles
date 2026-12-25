#pragma once

#include <Arduino.h>
#include <FS.h>
#include <algorithm>
#include <fcntl.h>
#include <unistd.h>
#include "src/devices/device.h"

// A stored file opened for reading with one search for its name. Arduino's
// File searches four times (open, fstat's size and time, stdio's own fstat),
// about 21 ms for a small file on the V2 and 33 ms on the S3: with 55 of them
// more than a second after the start, a frame or two each (log 2026-12-23).
#if defined(DEVICE_LINUX)
class StoredFile {
 public:
  explicit StoredFile(const String& path) : file_(Device::storageFS().open(path, FILE_READ)) {}
  explicit operator bool() const { return file_ && !file_.isDirectory(); }
  size_t size() { return file_.size(); }
  size_t read(void* out, size_t bytes) { return file_.read(static_cast<uint8_t*>(out), bytes); }

 private:
  mutable File file_;
};
#else
class StoredFile {
 public:
  // LittleFS as every board mounts it (initLittleFS).
  explicit StoredFile(const String& path) : fd_(::open((String("/littlefs") + path).c_str(), O_RDONLY)) {}
  ~StoredFile() {
    if (fd_ >= 0) ::close(fd_);
  }
  StoredFile(const StoredFile&) = delete;
  StoredFile& operator=(const StoredFile&) = delete;

  explicit operator bool() const { return fd_ >= 0; }

  // In bytes. Reading begins at the start afterwards.
  size_t size() {
    const off_t end = ::lseek(fd_, 0, SEEK_END);
    return ::lseek(fd_, 0, SEEK_SET) == 0 && end > 0 ? static_cast<size_t>(end) : 0;
  }

  // Fewer than `bytes` only at the end or on an error.
  size_t read(void* out, size_t bytes) {
    size_t have = 0;
    while (have < bytes) {
      // In small steps: the flash driver takes internal RAM of a step's size
      // for a target in PSRAM.
      const size_t step = std::min<size_t>(bytes - have, 1024);
      const ssize_t got = ::read(fd_, static_cast<uint8_t*>(out) + have, step);
      if (got <= 0) break;
      have += static_cast<size_t>(got);
    }
    return have;
  }

 private:
  int fd_;
};
#endif

// The whole text of a small file. One of another length than `least` to `most`
// is damaged or foreign and counts as missing.
inline bool readTextFile(const String& path, size_t least, size_t most, String& out) {
  StoredFile file(path);
  if (!file) return false;
  const size_t size = file.size();
  if (size < least || size > most) return false;
  String text;
  if (!text.reserve(size)) return false;
  char part[128];
  for (size_t left = size; left;) {
    const size_t step = std::min(left, sizeof(part));
    if (file.read(part, step) != step || !text.concat(part, step)) return false;
    left -= step;
  }
  out = text;
  return true;
}
