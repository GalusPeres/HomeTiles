#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Packs an answer of the Web Admin as gzip, piece by piece while it is sent.
//
// The page is 300 to 600 KB of HTML that repeats itself, and a browser waited
// 2 to 7 s for it on the Guition S3 (log 2026-12-23). Packed it is a fifth of
// that, a folder a sixth. zlib is not part of the firmware, and the
// chips' ROM versions differ; this is the one thing needed of it: a single
// block with deflate's fixed codes (RFC 1951, 3.2.6), repeats found through a
// table of the last places of four equal bytes. The body itself is the window,
// so besides the table nothing is kept. Pure, host-tested against zlib.
namespace web_gzip {

constexpr int kHashBits = 12;
constexpr size_t kPlaces = size_t{1} << kHashBits;
constexpr size_t kTableBytes = kPlaces * sizeof(uint16_t);
// next() stops when less than this is left of the room: the longest code fits
// in it, and so do the end of the block and gzip's own end.
constexpr size_t kSpare = 32;
constexpr size_t kMinRoom = 2 * kSpare;

namespace detail {

constexpr size_t kShortest = 4;
constexpr size_t kLongest = 258;
constexpr size_t kFarthest = 32768;

struct Code {
  uint32_t bits;
  uint8_t count;
};

// Huffman codes stand in the stream with their first bit first.
constexpr uint32_t reversed(uint32_t code, int count) {
  uint32_t out = 0;
  for (int i = 0; i < count; ++i) out |= ((code >> i) & 1U) << (count - 1 - i);
  return out;
}

// The fixed code of a literal or length symbol (0 to 287).
constexpr Code symbol(uint32_t s) {
  if (s < 144) return {reversed(0x30 + s, 8), 8};
  if (s < 256) return {reversed(0x190 + s - 144, 9), 9};
  if (s < 280) return {reversed(s - 256, 7), 7};
  return {reversed(0xC0 + s - 280, 8), 8};
}

// The highest set bit of a value above 0.
constexpr int top_bit(uint32_t value) {
  int bit = 0;
  while (value >>= 1) ++bit;
  return bit;
}

// A repeat's length: its symbol's code with the extra bits behind it.
constexpr Code length_code(uint32_t length) {
  if (length == kLongest) return symbol(285);
  const uint32_t l = length - 3;
  if (l < 8) return symbol(257 + l);
  const int extra = top_bit(l) - 2;
  const Code code = symbol(257 + 4 * static_cast<uint32_t>(extra) + (l >> extra));
  return {code.bits | ((l & ((1U << extra) - 1U)) << code.count), static_cast<uint8_t>(code.count + extra)};
}

// Its distance: always five bits, then the extra ones.
constexpr Code distance_code(uint32_t distance) {
  const uint32_t d = distance - 1;
  if (d < 4) return {reversed(d, 5), 5};
  const int extra = top_bit(d) - 1;
  return {reversed(2 * static_cast<uint32_t>(extra) + (d >> extra), 5) | ((d & ((1U << extra) - 1U)) << 5),
          static_cast<uint8_t>(5 + extra)};
}

// The codes looked up instead of worked out: the literals, and gzip's
// checksum a byte at a time.
struct Tables {
  uint16_t literal[256];
  uint32_t crc[256];
};

constexpr Tables make_tables() {
  Tables t{};
  for (uint32_t i = 0; i < 256; ++i) {
    t.literal[i] = static_cast<uint16_t>(symbol(i).bits);
    uint32_t c = i;
    for (int k = 0; k < 8; ++k) c = c & 1U ? 0xEDB88320U ^ (c >> 1) : c >> 1;
    t.crc[i] = c;
  }
  return t;
}
inline constexpr Tables kTables = make_tables();

inline uint32_t four(const uint8_t* p) {
  uint32_t value;
  memcpy(&value, p, sizeof(value));
  return value;
}

}  // namespace detail

class Packer {
 public:
  // `places` holds kPlaces entries; it and the data stay until done().
  void begin(const uint8_t* data, size_t size, uint16_t* places) {
    *this = Packer();
    data_ = data;
    size_ = size;
    places_ = places;
    memset(places_, 0, kTableBytes);
  }

  bool done() const { return stage_ == Stage::Done; }

  // The next bytes of the packed answer, at most `room` (kMinRoom or more).
  // 0 only when it is complete.
  size_t next(uint8_t* out, size_t room) {
    out_ = out;
    if (stage_ == Stage::Head) {
      static constexpr uint8_t kHead[10] = {0x1F, 0x8B, 8, 0, 0, 0, 0, 0, 0, 0xFF};
      memcpy(out_, kHead, sizeof(kHead));
      out_ += sizeof(kHead);
      put({0b011, 3});  // The only block, with the fixed codes.
      stage_ = Stage::Body;
    }
    const uint8_t* const full = out + room - kSpare;
    while (stage_ == Stage::Body && out_ <= full) {
      if (at_ == size_) {
        put(detail::symbol(256));
        if (waiting_) put({0, static_cast<uint8_t>(8 - waiting_)});
        put({~crc_, 32});
        put({static_cast<uint32_t>(size_), 32});
        stage_ = Stage::Done;
        break;
      }
      const size_t repeat = find_repeat();
      if (!repeat) {
        const uint8_t byte = data_[at_];
        put({detail::kTables.literal[byte], static_cast<uint8_t>(byte < 144 ? 8 : 9)});
        take(1);
        continue;
      }
      put(detail::length_code(static_cast<uint32_t>(repeat)));
      put(detail::distance_code(distance_));
      take(repeat);
    }
    return static_cast<size_t>(out_ - out);
  }

 private:
  enum class Stage : uint8_t { Head, Body, Done };

  // Bits go out from the lowest; at most 7 wait for the next code.
  void put(detail::Code code) {
    bits_ |= static_cast<uint64_t>(code.bits) << waiting_;
    waiting_ += code.count;
    while (waiting_ >= 8) {
      *out_++ = static_cast<uint8_t>(bits_);
      bits_ >>= 8;
      waiting_ -= 8;
    }
  }

  static uint32_t place_of(uint32_t value) { return (value * 2654435761U) >> (32 - kHashBits); }

  // How far the bytes from here on stood before, 0: not worth it. The table
  // keeps the low half of a place, so an old one may name a wrong distance;
  // the bytes themselves decide.
  size_t find_repeat() {
    if (size_ - at_ < detail::kShortest) return 0;
    const uint32_t value = detail::four(data_ + at_);
    uint16_t& place = places_[place_of(value)];
    const uint32_t distance = static_cast<uint16_t>(at_ - place);
    place = static_cast<uint16_t>(at_);
    if (!distance || distance > detail::kFarthest || distance > at_) return 0;
    const uint8_t* here = data_ + at_;
    const uint8_t* before = here - distance;
    if (detail::four(before) != value) return 0;
    const size_t left = size_ - at_, longest = left < detail::kLongest ? left : detail::kLongest;
    size_t length = detail::kShortest;
    while (length < longest && before[length] == here[length]) ++length;
    distance_ = distance;
    return length;
  }

  // These bytes are written: into the checksum with them. The places inside a
  // repeat are left out, they would save 3 % more.
  void take(size_t count) {
    uint32_t crc = crc_;
    for (const uint8_t *p = data_ + at_, *end = p + count; p < end; ++p) {
      crc = detail::kTables.crc[(crc ^ *p) & 0xFF] ^ (crc >> 8);
    }
    crc_ = crc;
    at_ += count;
  }

  const uint8_t* data_ = nullptr;
  size_t size_ = 0;
  size_t at_ = 0;
  uint16_t* places_ = nullptr;
  uint8_t* out_ = nullptr;
  uint64_t bits_ = 0;
  uint32_t distance_ = 0;
  uint32_t crc_ = 0xFFFFFFFFU;
  uint8_t waiting_ = 0;
  Stage stage_ = Stage::Head;
};

}  // namespace web_gzip
