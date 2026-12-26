#pragma once
// What the port's shared files ask of Windows (platform/windows/os_win.cpp),
// without windows.h and its macros.
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
// Starts Winsock, fine sleeps (1 ms), binary files, UTF-8 output.
void ht_win_init(void);
// The PC program before HomeTiles starts: the data folder
// (%LOCALAPPDATA%\HomeTiles\<width>x<height> unless HOMETILES_DATA names one),
// the log file hometiles.log in it (a console with HOMETILES_CONSOLE=1), and
// one program per size: a second start brings the first one's window up.
void ht_win_prepare(int width, int height, const char* title);
int ht_win_thread_id(void);
int ht_win_current_cpu(void);
unsigned ht_win_cpu_count(void);
// Bytes of memory: available, or the total.
uint64_t ht_win_memory(int total);
// Seconds since Windows started.
double ht_win_uptime_s(void);
// Size of the running program file.
uint64_t ht_win_program_size(void);
// Starts this program again with the same arguments, then ends this one.
void ht_win_restart(void) __attribute__((noreturn));
// Sleeps for at least `ms`, to the millisecond.
void ht_win_sleep_ms(uint32_t ms);
// In the user's browser.
void ht_win_open_page(const char* address);
#ifdef __cplusplus
}
#endif
