#pragma once
// What the Linux port's own files share with each other.
#include <stdint.h>
#include <string>
// Everything HomeTiles stores: HOMETILES_DATA, or ./data.
const std::string& ht_linux_data_dir();
// A line in the log with the seconds since the kernel started.
void ht_linux_mark(const char* what);

namespace fs { class FS; }
// The panel's microSD card: the folder <data>/sd (platform/src/sd_card.cpp).
// True once the folder is there and writable; tried again at most every 1.5 s.
bool ht_linux_sd_ready();
fs::FS& ht_linux_sd();
