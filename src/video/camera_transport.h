#pragma once

#include <stdint.h>

// The camera stream's transport (#65, b320). Every panel asks the Bridge for
// 32 KB chunks: one 8 KB chunk at a time held a Guition V2 at 12 Mbit/s of the
// 28 it receives (b319 measurement). The P4 asks for four of them in flight
// (b61). With two, a frame of more than 64 KB waited for Home Assistant's
// event loop to read an acknowledgement in the middle of it, and the full
// screen stayed at 20 to 22 pictures (V2 logs 2026-12-13 to 2026-12-23, 11 to
// 12 Mbit/s whatever the picture). It costs the panel no memory: its TCP
// window holds 64 KB (CONFIG_LWIP_TCP_WND_DEFAULT), what is more waits in Home
// Assistant, and ESP-Hosted's buffers lie in PSRAM first. The S3 and S31 have
// a window of 5.7 KB and decode slower than they receive: two.
//
// A step down the list is the fallback: a stream that ends in a transport
// error takes the next one until the restart, a restart while a stream ran
// takes the next one for this firmware version (stored in NVS). The last is
// the 8 KB one-at-a-time protocol. UI thread only.
namespace camera_transport {

struct Request {
  uint32_t chunk_bytes;
  uint8_t window;
  bool fast;
};

// What the next stream asks the Bridge for.
Request request();
// A stream starts or the camera popup closes: marks or clears "a fast
// stream runs" in NVS, written only when it changes.
void stream_started(bool fast);
void popup_closed();
// A restart asked for by the user or an update (b327: an OTA during a stream
// fell back for the new firmware): the mark is cleared, the next boot keeps
// the fast transport. Recovery restarts (network wedge, display timeout) do
// not call this, so they still fall back.
void planned_restart();
// The next slower transport until the next restart.
void fall_back(const char* reason);

}  // namespace camera_transport
