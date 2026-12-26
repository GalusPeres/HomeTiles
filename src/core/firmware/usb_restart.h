#pragma once

// A chip with its own USB port restarts when a browser or a terminal opens that
// port. In the middle of an update the new firmware is lost then and the panel
// comes back with the old one (Guition V2, 2026-12-26, at 5.2 of 6.3 MB). While
// an update runs the chip is told not to. The switch lives through a restart
// and the flasher needs it open, so it is opened again before every restart and
// at every start.
namespace usb_restart {

void forbid();
void allow();

struct Forbidden {
  Forbidden() { forbid(); }
  ~Forbidden() { allow(); }
  Forbidden(const Forbidden&) = delete;
  Forbidden& operator=(const Forbidden&) = delete;
};

}  // namespace usb_restart
