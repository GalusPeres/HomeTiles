#pragma once

#include <stdint.h>

// What a start of the panel puts into the crash log. Without the panel, so a
// host test can run it (test-crash-log-rules.mjs).
namespace crash_log_rules {

enum class Reset : uint8_t {
  Normal,
  Crash,     // the panic handler ran and wrote a core dump
  Power,     // the supply voltage: no dump
  Watchdog,  // the chip's own watchdog, outside the running firmware: no dump
};

struct Boot {
  Reset reset;
  bool first_start;  // of this firmware
  bool dump;         // the flash holds one
  bool dump_known;   // and it is in the log already
};

struct Entry {
  bool write;
  bool dump;     // with the dump's registers
  bool earlier;  // this start itself was none: only the dump is worth telling
};

// The chip's own watchdog ends the restart after nearly every update, and a
// flash over USB ends with it: the first start of a firmware is no crash (user
// log 2026-12-27: 21 "crashes", each once per version). A dump stays in the
// flash until the next one: it is written down once, not again with every
// later entry. The same crash twice has the same registers, so after a crash
// the dump always counts as new.
inline Entry entry(const Boot& boot) {
  const bool dump = boot.dump && (!boot.dump_known || boot.reset == Reset::Crash);
  const bool crashed = boot.reset == Reset::Crash || boot.reset == Reset::Power ||
                       (boot.reset == Reset::Watchdog && !boot.first_start);
  return {dump || crashed, dump, !crashed};
}

}  // namespace crash_log_rules
