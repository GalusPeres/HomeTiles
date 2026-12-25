#include "src/tiles/config/grid_file_cache.h"

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <string.h>

#include "src/core/memory/psram_budget.h"

namespace grid_file_cache {
namespace {

struct Copy {
  uint8_t* data = nullptr;
  size_t bytes = 0;
  uint32_t used = 0;
  uint16_t folder_id = 0;
};

Copy g_copies[kMaxFolders];
uint32_t g_changes = 0;
uint32_t g_uses = 0;

SemaphoreHandle_t lock() {
  static SemaphoreHandle_t handle = xSemaphoreCreateMutex();
  return handle;
}

class Guard {
 public:
  Guard() : lock_(lock()) {
    if (lock_) xSemaphoreTake(lock_, portMAX_DELAY);
  }
  ~Guard() {
    if (lock_) xSemaphoreGive(lock_);
  }
  // Without the lock nothing is kept, and so nothing is ever found.
  explicit operator bool() const { return lock_ != nullptr; }

 private:
  SemaphoreHandle_t lock_;
};

Copy* find(uint16_t folder_id) {
  for (Copy& copy : g_copies) {
    if (copy.data && copy.folder_id == folder_id) return &copy;
  }
  return nullptr;
}

// Pictures come first. The screensaver leaves a picture out when less than a
// quarter of the PSRAM would stay free, on the S3 (8 MB) below 2.5 MB with the
// picture; 2.7 MB were free there (logs 2026-12-23).
bool room_for(size_t bytes) {
  return heap_caps_get_free_size(MALLOC_CAP_SPIRAM) >= bytes + psram_budget::fractionCapped(3U * 1024U * 1024U, 3U);
}

void drop(Copy& copy) {
  heap_caps_free(copy.data);
  copy = Copy();
}

void drop_folder(uint16_t folder_id) {
  if (Copy* copy = find(folder_id)) drop(*copy);
}

void keep(uint16_t folder_id, const void* data, size_t bytes) {
  Copy* place = find(folder_id);
  if (place && place->bytes != bytes) drop(*place);
  if (!place) {
    // A free place, else the copy nobody read for the longest time.
    place = &g_copies[0];
    for (Copy& copy : g_copies) {
      if (!copy.data) {
        place = &copy;
        break;
      }
      if (copy.used < place->used) place = &copy;
    }
    // The old copy's room goes to the new one.
    if (place->data) drop(*place);
    else if (!room_for(bytes)) return;
  }
  if (!place->data) {
    place->data = static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!place->data) return;
    place->bytes = bytes;
    place->folder_id = folder_id;
  }
  memcpy(place->data, data, bytes);
  place->used = ++g_uses;
}

}  // namespace

bool read(uint16_t folder_id, void* out, size_t bytes) {
  Guard guard;
  if (!guard) return false;
  Copy* copy = find(folder_id);
  if (!copy || copy->bytes != bytes) return false;
  memcpy(out, copy->data, bytes);
  copy->used = ++g_uses;
  return true;
}

uint32_t changes() {
  Guard guard;
  return g_changes;
}

void keep_read(uint16_t folder_id, const void* data, size_t bytes, uint32_t changes_before) {
  Guard guard;
  if (!guard || !data || !bytes || changes_before != g_changes) return;
  keep(folder_id, data, bytes);
}

void clear() {
  Guard guard;
  ++g_changes;
  for (Copy& copy : g_copies) {
    if (copy.data) drop(copy);
  }
}

Write::Write(uint16_t folder_id) : folder_id_(folder_id) {
  Guard guard;
  ++g_changes;
  drop_folder(folder_id_);
}

// A read that began while the file was being changed may hold either content.
Write::~Write() {
  Guard guard;
  ++g_changes;
}

void Write::written(const void* data, size_t bytes) {
  Guard guard;
  ++g_changes;
  if (!guard || !data || !bytes) return;
  keep(folder_id_, data, bytes);
}

}  // namespace grid_file_cache
