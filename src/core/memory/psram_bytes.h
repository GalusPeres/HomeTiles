#pragma once

#include <esp_heap_caps.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Bytes that come piece by piece and whose number is not known before: a JPEG
// from its encoder, an answer of the Web Admin for the Bridge. In PSRAM, freed
// with the object.
class PsramBytes {
 public:
  PsramBytes() = default;
  ~PsramBytes() { reset(); }
  PsramBytes(const PsramBytes&) = delete;
  PsramBytes& operator=(const PsramBytes&) = delete;

  const uint8_t* data() const { return data_; }
  size_t size() const { return size_; }
  // Memory ran out: what is here is not all of it.
  bool failed() const { return failed_; }

  bool append(const void* bytes, size_t length) {
    if (failed_) return false;
    if (length == 0) return true;
    if (length > room_ - size_) {
      size_t room = room_ ? room_ * 2 : kFirstRoom;
      if (room < size_ + length) room = size_ + length;
      uint8_t* bigger = static_cast<uint8_t*>(heap_caps_realloc(data_, room, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
      if (!bigger) {
        failed_ = true;
        return false;
      }
      data_ = bigger;
      room_ = room;
    }
    memcpy(data_ + size_, bytes, length);
    size_ += length;
    return true;
  }

  // Takes over a heap block.
  void own(uint8_t* data, size_t size) {
    reset();
    data_ = data;
    size_ = room_ = size;
  }

  void reset() {
    free(data_);
    data_ = nullptr;
    size_ = room_ = 0;
    failed_ = false;
  }

 private:
  static constexpr size_t kFirstRoom = 4096;
  uint8_t* data_ = nullptr;
  size_t size_ = 0;
  size_t room_ = 0;
  bool failed_ = false;
};
