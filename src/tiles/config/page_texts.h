#pragma once

// The texts of a page's tiles that do not fit PackedTileV7 (long titles and
// entity IDs, colors, weather sensors, power flow nodes, picture addresses),
// at the end of the page's own file /_tile_grids/fNNNNN_v7.bin.
//
// Up to v0.9.13 each of them was a file of its own. Every one of these cost a
// save about half a second on the Guition S3, whose picture has to pause for
// each piece written: a page of 18 tiles with colors took 19 s (measured
// 2026-12-27). With the texts in the page's file a save is one file, however
// many tiles changed, and a power cut leaves tiles and texts of the same save.
//
// Firmware back to v0.6.10 reads such a file as before: it takes the tiles and
// ignores what follows. What it saves has no texts at the end, so the files of
// their own count again after it. Those stay for the way back.
//
// Little endian: magic, version (u16), number of texts (u16), bytes of the
// texts (u32), CRC-32 of those twelve bytes and the texts; then for each text
// its kind (u8), slot (u8), length (u16) and bytes.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <vector>

#include "src/core/memory/psram_allocator.h"

namespace page_texts {

// Stored numbers: never renumbered or used again.
enum class Kind : uint8_t { Link = 1, Entity = 2, Title = 3, Colors = 4, Sensors = 5, Flow = 6 };

struct Text {
  Kind kind;
  uint8_t slot;
  PsString text;
};
using Texts = std::vector<Text, PsramAllocator<Text>>;
using Bytes = std::vector<uint8_t, PsramAllocator<uint8_t>>;

constexpr uint32_t kMagic = 0x54585448U;  // "HTXT"
constexpr uint16_t kVersion = 1;
constexpr size_t kHeadBytes = 16;
// 64 tiles with every text at its longest stay below it.
constexpr size_t kMostBytes = 256U * 1024U;

inline uint32_t crc32(uint32_t crc, const uint8_t* bytes, size_t length) {
  crc = ~crc;
  for (size_t i = 0; i < length; ++i) {
    crc ^= bytes[i];
    for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
  }
  return ~crc;
}

namespace detail {
inline void put(uint8_t* at, uint32_t value, size_t bytes) {
  for (size_t i = 0; i < bytes; ++i) at[i] = static_cast<uint8_t>(value >> (8 * i));
}
inline uint32_t get(const uint8_t* at, size_t bytes) {
  uint32_t value = 0;
  for (size_t i = 0; i < bytes; ++i) value |= static_cast<uint32_t>(at[i]) << (8 * i);
  return value;
}
inline uint32_t checksum(const uint8_t* head, const uint8_t* texts, size_t bytes) {
  return crc32(crc32(0, head, 12), texts, bytes);
}
}  // namespace detail

// What follows the tiles in the file, also for a page without any text: it
// says that the page has none, whatever older files are still there.
inline bool pack(const Texts& texts, Bytes& out) {
  size_t bytes = 0;
  for (const Text& one : texts) {
    if (one.text.empty() || one.text.size() > 0xFFFF) return false;
    bytes += 4 + one.text.size();
  }
  if (bytes > kMostBytes || texts.size() > 0xFFFF) return false;
  out.assign(kHeadBytes + bytes, 0);
  uint8_t* at = out.data() + kHeadBytes;
  for (const Text& one : texts) {
    at[0] = static_cast<uint8_t>(one.kind);
    at[1] = one.slot;
    detail::put(at + 2, static_cast<uint32_t>(one.text.size()), 2);
    memcpy(at + 4, one.text.data(), one.text.size());
    at += 4 + one.text.size();
  }
  detail::put(out.data(), kMagic, 4);
  detail::put(out.data() + 4, kVersion, 2);
  detail::put(out.data() + 6, static_cast<uint32_t>(texts.size()), 2);
  detail::put(out.data() + 8, static_cast<uint32_t>(bytes), 4);
  detail::put(out.data() + 12, detail::checksum(out.data(), out.data() + kHeadBytes, bytes), 4);
  return true;
}

// False when this is not the whole end of a page's file, unharmed.
inline bool unpack(const uint8_t* data, size_t size, Texts& out) {
  out.clear();
  if (!data || size < kHeadBytes || detail::get(data, 4) != kMagic || detail::get(data + 4, 2) != kVersion) return false;
  const size_t count = detail::get(data + 6, 2);
  const size_t bytes = detail::get(data + 8, 4);
  if (bytes != size - kHeadBytes || detail::get(data + 12, 4) != detail::checksum(data, data + kHeadBytes, bytes)) return false;
  const uint8_t* at = data + kHeadBytes;
  const uint8_t* const end = at + bytes;
  out.reserve(count);
  while (at < end) {
    const size_t length = end - at >= 4 ? detail::get(at + 2, 2) : 0;
    if (!length || static_cast<size_t>(end - at) < 4 + length) break;
    out.push_back(Text{static_cast<Kind>(at[0]), at[1], PsString(reinterpret_cast<const char*>(at + 4), length)});
    at += 4 + length;
  }
  if (at == end && out.size() == count) return true;
  out.clear();
  return false;
}

}  // namespace page_texts
