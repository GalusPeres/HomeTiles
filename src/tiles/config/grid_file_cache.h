#pragma once

// The packed tile files (/_tile_grids/fNNNNN_v7.bin) read or written so far,
// one copy per folder in PSRAM. Finding and reading one takes 55-75 ms on the
// Guition S3 and 17-25 ms on the V2 (logs 2026-12-23), most of it the search
// for the name in LittleFS, and every folder the panel prepares ahead paid it
// in one piece in the UI loop. 8-16 KB per folder.
//
// A copy is always the file's content: a write drops it before it touches the
// file and keeps the new one only after the file is in place. A read that a
// write overtook (a save runs beside the loop task) is not kept. With little
// PSRAM free nothing new is kept and the file is read as before.

#include <stddef.h>
#include <stdint.h>

namespace grid_file_cache {

constexpr size_t kMaxFolders = 24;

// Copies the folder's file into `out`; false when there is no copy of exactly
// that size.
bool read(uint16_t folder_id, void* out, size_t bytes);

// Take the count before the file is opened and hand it back with the content.
uint32_t changes();
void keep_read(uint16_t folder_id, const void* data, size_t bytes, uint32_t changes_before);

// Every copy goes: files were deleted past the tile configuration.
void clear();

// Around every change of a folder's file. written() only after it succeeded.
class Write {
 public:
  explicit Write(uint16_t folder_id);
  ~Write();
  void written(const void* data, size_t bytes);

  Write(const Write&) = delete;
  Write& operator=(const Write&) = delete;

 private:
  uint16_t folder_id_;
};

}  // namespace grid_file_cache
