#pragma once

#include <sdkconfig.h>

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <stdint.h>

// Copies whole stretches of a framebuffer beside the UI, on a DMA channel of
// its own: neither the CPU nor the PPA, which both draw a page meanwhile. The
// source may start on any byte, the target on a cache line. One caller, the
// loop's task.
namespace p4_frame_copier {

struct Job {
  uint8_t* to = nullptr;
  const uint8_t* from = nullptr;
  uint32_t bytes = 0;
};
constexpr uint32_t kMostJobs = 3;

// 0: as fast as it goes. 1: with a pause after every piece, for a panel that
// ran dry beside the first.
constexpr uint32_t kPaces = 2;
void set_pace(uint32_t pace);
// The pace set_pace() chose, and the gentle one for a caller without a test of
// its own.
constexpr uint32_t kSetPace = kPaces;
constexpr uint32_t kGentle = 1;

bool init();
// False: not ready, or the jobs before are still running.
bool start(const Job* jobs, uint32_t count, uint32_t pace = kSetPace);
// So many of the last start()'s jobs are complete.
uint32_t done();
bool busy();
// Until all are done. False: they are not, or one failed.
bool wait(uint32_t timeout_ms);
// Stops after the piece under way; afterwards nothing is written any more.
void cancel();
// How long the last start()'s jobs took.
uint32_t took_us();

}  // namespace p4_frame_copier

#endif  // CONFIG_IDF_TARGET_ESP32P4
