#pragma once

#include <stddef.h>
#include <stdint.h>

// Large Web Admin answers leave beside the display.
//
// The page is 600 KB, a folder 240 KB. The loop that draws and reads the touch
// used to write them itself: on the S3 the panel stood still for 2 to 7 s when
// a browser opened the Web Admin after a restart, 80 to 95 % of it waiting for
// the network (user log 2026-12-23), on the V2 for half a second. A small task
// on the other core writes them now, up to kSlots at a time in turns. What does
// not fit, or finds little PSRAM free, is written by the loop as before.
namespace web_background_send {

constexpr uint8_t kSlots = 4;
constexpr size_t kPieceBytes = 4096;
// lwIP keeps what is not acknowledged yet in internal RAM (WebSendPacer), up to
// 64 KB for every connection, and the S3 has 50 KB free in all. All answers
// together hold at most this much of it, however slow the network is.
constexpr uint32_t kInFlightBytes = 24U * 1024U;
// With less than this free nothing more is handed to the network.
constexpr uint32_t kInternalLeftBytes = 16U * 1024U;
// Nothing drained for this long: the rest of the RAM went to something else.
constexpr uint32_t kDrainedMs = 1000;
// A browser that takes nothing for this long is gone.
constexpr uint32_t kStalledMs = 10000;

// How much of the internal RAM the answers hold, measured against what was
// free before the first of them.
struct Pace {
  uint32_t free_at_start = 0;
  uint32_t piece_ms = 0;  // the last piece handed over
  bool running = false;

  void begin(uint32_t free_now, uint32_t now_ms) {
    if (running) return;
    running = true;
    free_at_start = free_now;
    piece_ms = now_ms;
  }
  bool waits(uint32_t free_now, uint32_t now_ms) {
    if (free_now < kInternalLeftBytes) return true;
    if (free_now + kInFlightBytes >= free_at_start) return false;
    if (now_ms - piece_ms < kDrainedMs) return true;
    free_at_start = free_now;
    return false;
  }
};

// One answer's body on its way.
struct Progress {
  size_t size = 0;
  size_t sent = 0;
  uint32_t started_ms = 0;
  uint32_t full_ms = 0;  // since when the connection takes nothing, 0: it does
};

enum class Step : uint8_t { Moved, Full, Done, Lost };

inline size_t next_piece(const Progress& p) {
  const size_t left = p.size - p.sent;
  return left < kPieceBytes ? left : kPieceBytes;
}

// `take` is what the connection took of the piece (0: full right now,
// negative: it is lost).
inline Step moved(Progress& p, int take, uint32_t now_ms) {
  if (take < 0) return Step::Lost;
  if (take > 0) {
    p.sent += static_cast<size_t>(take);
    p.full_ms = 0;
    return p.sent >= p.size ? Step::Done : Step::Moved;
  }
  if (!p.full_ms) p.full_ms = now_ms | 1U;
  return static_cast<int32_t>(now_ms - p.full_ms) >= static_cast<int32_t>(kStalledMs) ? Step::Lost : Step::Full;
}

}  // namespace web_background_send

#ifndef WEB_BACKGROUND_SEND_HOST_TEST
#include <Arduino.h>
#include <NetworkClient.h>

namespace web_background_send {

// Takes over the body of an answer whose head is already written. False: it
// stays with the caller, `body` untouched.
bool start(const NetworkClient& connection, String&& body);
// The same for a file in flash.
bool start(const NetworkClient& connection, const uint8_t* flash, size_t size);
// Packed as gzip on its way (web_gzip.h). Its head says so and is written in
// between: take_packed() takes the body over (false: it stays with the caller,
// untouched, and is sent as it is), then go_packed() sends it. `chunked`: the
// head announced chunks (HTTP/1.1).
bool take_packed(String&& body);
void go_packed(const NetworkClient& connection, bool chunked);
// Ends every transfer (the server stops).
void stop();

}  // namespace web_background_send
#endif
