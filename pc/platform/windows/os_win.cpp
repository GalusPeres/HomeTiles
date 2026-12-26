// What the port's shared files ask of Windows (include/ht_windows.h), and the
// POSIX functions Windows' C library lacks: setenv, timegm, statvfs, getrandom.
#include <windows.h>
#include <bcrypt.h>
#include <fcntl.h>
#include <io.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/statvfs.h>

#include <string>

#include "ht_windows.h"
#include "ht_winsock.h"

// platform/windows/tz_win.cpp
extern "C" void ht_tz_set(const char* rules);

namespace {

std::wstring wide(const char* text) {
  const int n = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
  std::wstring out(n > 0 ? n - 1 : 0, L'\0');
  if (n > 1) MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), n);
  return out;
}

}  // namespace

extern "C" {

void ht_win_init(void) {
  // Files as bytes, never as text with \r\n (the settings are binary).
  _set_fmode(_O_BINARY);
  // 1 ms sleeps and waits: the UI loop and its tasks wait a few ms at a time,
  // and Windows' default step is 15.6 ms.
  timeBeginPeriod(1);
  SetConsoleOutputCP(CP_UTF8);
  htw_startup();
  // After a restart (ht_win_restart): the old program still had the Web
  // Admin's port; wait until it has ended.
  if (const char* parent = getenv("HOMETILES_RESTARTED_FROM")) {
    if (HANDLE old = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(strtoul(parent, nullptr, 10)))) {
      WaitForSingleObject(old, 10000);
      CloseHandle(old);
    }
    _putenv_s("HOMETILES_RESTARTED_FROM", "");
  }
}

void ht_win_open_page(const char* address) {
  ShellExecuteW(nullptr, L"open", wide(address).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

static HANDLE g_instance = nullptr;

void ht_win_prepare(int width, int height, const char* title) {
  // One program per size: they would share the data folder and the port.
  wchar_t name[64];
  swprintf(name, 64, L"Local\\HomeTiles-%dx%d", width, height);
  g_instance = CreateMutexW(nullptr, FALSE, name);
  if (g_instance && GetLastError() == ERROR_ALREADY_EXISTS) {
    if (HWND other = FindWindowW(nullptr, wide(title).c_str())) {
      ShowWindow(other, SW_RESTORE);
      SetForegroundWindow(other);
    }
    _exit(0);
  }
  if (!getenv("HOMETILES_DATA") || !*getenv("HOMETILES_DATA")) {
    wchar_t base[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    std::wstring dir = n && n < MAX_PATH ? std::wstring(base) : std::wstring(L".");
    dir += L"\\HomeTiles";
    CreateDirectoryW(dir.c_str(), nullptr);
    wchar_t size[32];
    swprintf(size, 32, L"\\%dx%d", width, height);
    dir += size;
    CreateDirectoryW(dir.c_str(), nullptr);
    char utf8[MAX_PATH * 4];
    WideCharToMultiByte(CP_UTF8, 0, dir.c_str(), -1, utf8, sizeof(utf8), nullptr, nullptr);
    for (char* c = utf8; *c; ++c) if (*c == '\\') *c = '/';
    _putenv_s("HOMETILES_DATA", utf8);
  }
  const std::string data = getenv("HOMETILES_DATA");
  CreateDirectoryW(wide(data.c_str()).c_str(), nullptr);
  if (getenv("HOMETILES_CONSOLE") && *getenv("HOMETILES_CONSOLE")) {
    AllocConsole();
    SetConsoleOutputCP(CP_UTF8);
    freopen("CONOUT$", "w", stdout);
    freopen("CONOUT$", "w", stderr);
  } else {
    // The last start's log stays beside it.
    const std::wstring log = wide((data + "/hometiles.log").c_str()), old = wide((data + "/hometiles.old.log").c_str());
    MoveFileExW(log.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING);
    _wfreopen(log.c_str(), L"w", stdout);
    _dup2(_fileno(stdout), _fileno(stderr));
  }
  setvbuf(stdout, nullptr, _IONBF, 0);
  setvbuf(stderr, nullptr, _IONBF, 0);
}

int ht_win_thread_id(void) { return static_cast<int>(GetCurrentThreadId()); }
int ht_win_current_cpu(void) { return static_cast<int>(GetCurrentProcessorNumber()); }
unsigned ht_win_cpu_count(void) {
  SYSTEM_INFO info;
  GetSystemInfo(&info);
  return info.dwNumberOfProcessors;
}

uint64_t ht_win_memory(int total) {
  MEMORYSTATUSEX status{};
  status.dwLength = sizeof(status);
  if (!GlobalMemoryStatusEx(&status)) return 256ull << 20;
  return total ? status.ullTotalPhys : status.ullAvailPhys;
}

double ht_win_uptime_s(void) { return GetTickCount64() / 1000.0; }

uint64_t ht_win_program_size(void) {
  wchar_t path[MAX_PATH];
  if (!GetModuleFileNameW(nullptr, path, MAX_PATH)) return 0;
  WIN32_FILE_ATTRIBUTE_DATA data;
  if (!GetFileAttributesExW(path, GetFileExInfoStandard, &data)) return 0;
  return (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
}

void ht_win_restart(void) {
  fflush(stdout);
  fflush(stderr);
  wchar_t path[MAX_PATH];
  GetModuleFileNameW(nullptr, path, MAX_PATH);
  // The same command line: the program chosen and its arguments. The new one
  // waits for this one to end (ht_win_init) and finds no instance left.
  std::wstring line = GetCommandLineW();
  char pid[16];
  snprintf(pid, sizeof(pid), "%lu", GetCurrentProcessId());
  _putenv_s("HOMETILES_RESTARTED_FROM", pid);
  if (g_instance) { CloseHandle(g_instance); g_instance = nullptr; }
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (CreateProcessW(path, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
  }
  // No static destructors: other threads still run.
  _exit(0);
}

void ht_win_sleep_ms(uint32_t ms) {
  // A high-resolution timer per thread: exact to about 0.5 ms, without
  // raising the whole system's timer any further.
  static thread_local HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
  if (!timer) { Sleep(ms); return; }
  LARGE_INTEGER due;
  due.QuadPart = -static_cast<LONGLONG>(ms) * 10000;
  if (!SetWaitableTimerEx(timer, &due, 0, nullptr, nullptr, nullptr, 0)) { Sleep(ms); return; }
  WaitForSingleObject(timer, INFINITE);
}

int setenv(const char* name, const char* value, int overwrite) {
  if (!name || !*name || strchr(name, '=') || !value) { errno = EINVAL; return -1; }
  if (!overwrite && getenv(name)) return 0;
  if (_putenv_s(name, value) != 0) { errno = ENOMEM; return -1; }
  if (!strcmp(name, "TZ")) ht_tz_set(value);
  return 0;
}

int unsetenv(const char* name) {
  if (!name || !*name || strchr(name, '=')) { errno = EINVAL; return -1; }
  _putenv_s(name, "");
  if (!strcmp(name, "TZ")) ht_tz_set("");
  return 0;
}

time_t timegm(struct tm* tm) { return _mkgmtime64(tm); }

// POSIX: the new name replaces a file that has it, in one step. Windows'
// rename() refuses, and every "write a copy, then rename it" save failed.
int rename(const char* from, const char* to) {
  if (!from || !to) { errno = EINVAL; return -1; }
  if (MoveFileExW(wide(from).c_str(), wide(to).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 0;
  switch (GetLastError()) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND: errno = ENOENT; break;
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION: errno = EACCES; break;
    case ERROR_NOT_SAME_DEVICE: errno = EXDEV; break;
    case ERROR_DIR_NOT_EMPTY: errno = ENOTEMPTY; break;
    default: errno = EIO;
  }
  return -1;
}

int fsync(int fd) { return _commit(fd); }

size_t strlcpy(char* to, const char* from, size_t size) {
  const size_t n = strlen(from);
  if (size) {
    const size_t copied = n < size - 1 ? n : size - 1;
    memcpy(to, from, copied);
    to[copied] = 0;
  }
  return n;
}

size_t strlcat(char* to, const char* from, size_t size) {
  const size_t have = strnlen(to, size);
  if (have == size) return size + strlen(from);
  return have + strlcpy(to + have, from, size - have);
}

// The C library's strptime() for the formats HomeTiles and the Arduino parts
// read (HTTP dates and the like): %a %A %b %B %h %d %e %m %y %Y %H %M %S %T
// %R %D %F %j %p %n %t %%, spaces matching any run of spaces. English names,
// as in the "C" locale.
char* strptime(const char* text, const char* format, struct tm* out) {
  static const char* const kDays[] = {"sunday", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday"};
  static const char* const kMonths[] = {"january", "february", "march", "april", "may", "june", "july",
                                        "august", "september", "october", "november", "december"};
  auto number = [&](int min, int max, int digits, int& value) {
    while (*text == ' ') ++text;
    int sign = 1;
    if (*text == '-' || *text == '+') { if (min >= 0) return false; sign = *text++ == '-' ? -1 : 1; }
    if (*text < '0' || *text > '9') return false;
    int v = 0;
    for (int i = 0; i < digits && *text >= '0' && *text <= '9'; ++i) v = v * 10 + (*text++ - '0');
    v *= sign;
    if (v < min || v > max) return false;
    value = v;
    return true;
  };
  auto name = [&](const char* const* names, int count, int& value) {
    for (int i = 0; i < count; ++i) {
      const size_t full = strlen(names[i]);
      if (!_strnicmp(text, names[i], full)) { text += full; value = i; return true; }
      if (!_strnicmp(text, names[i], 3)) { text += 3; value = i; return true; }
    }
    return false;
  };
  bool pm = false, have_pm = false;
  for (const char* f = format; *f; ++f) {
    if (*f == ' ' || *f == '\t' || *f == '\n') { while (*text == ' ' || *text == '\t' || *text == '\n') ++text; continue; }
    if (*f != '%') { if (*text != *f) return nullptr; ++text; continue; }
    int v = 0;
    switch (*++f) {
      case 'a': case 'A': if (!name(kDays, 7, v)) return nullptr; out->tm_wday = v; break;
      case 'b': case 'B': case 'h': if (!name(kMonths, 12, v)) return nullptr; out->tm_mon = v; break;
      case 'd': case 'e': if (!number(1, 31, 2, v)) return nullptr; out->tm_mday = v; break;
      case 'm': if (!number(1, 12, 2, v)) return nullptr; out->tm_mon = v - 1; break;
      case 'y': if (!number(0, 99, 2, v)) return nullptr; out->tm_year = v < 69 ? v + 100 : v; break;
      case 'Y': if (!number(-9999, 9999, 4, v)) return nullptr; out->tm_year = v - 1900; break;
      case 'H': if (!number(0, 23, 2, v)) return nullptr; out->tm_hour = v; break;
      case 'I': if (!number(1, 12, 2, v)) return nullptr; out->tm_hour = v % 12; break;
      case 'M': if (!number(0, 59, 2, v)) return nullptr; out->tm_min = v; break;
      case 'S': if (!number(0, 61, 2, v)) return nullptr; out->tm_sec = v; break;
      case 'j': if (!number(1, 366, 3, v)) return nullptr; out->tm_yday = v - 1; break;
      case 'p':
        if (!_strnicmp(text, "am", 2)) pm = false;
        else if (!_strnicmp(text, "pm", 2)) pm = true;
        else return nullptr;
        text += 2;
        have_pm = true;
        break;
      case 'T': if (!(text = strptime(text, "%H:%M:%S", out))) return nullptr; break;
      case 'R': if (!(text = strptime(text, "%H:%M", out))) return nullptr; break;
      case 'D': if (!(text = strptime(text, "%m/%d/%y", out))) return nullptr; break;
      case 'F': if (!(text = strptime(text, "%Y-%m-%d", out))) return nullptr; break;
      case 'n': case 't': while (*text == ' ' || *text == '\t' || *text == '\n') ++text; break;
      case '%': if (*text++ != '%') return nullptr; break;
      default: return nullptr;
    }
  }
  if (have_pm && pm && out->tm_hour < 12) out->tm_hour += 12;
  return const_cast<char*>(text);
}

// The panel never sets the PC's clock: Windows keeps it.
int settimeofday(const void*, const void*) { return 0; }

int statvfs(const char* path, struct statvfs* out) {
  ULARGE_INTEGER free_to_user, total, free_all;
  if (!GetDiskFreeSpaceExW(wide(path).c_str(), &free_to_user, &total, &free_all)) { errno = ENOENT; return -1; }
  *out = {};
  out->f_bsize = out->f_frsize = 4096;
  out->f_blocks = total.QuadPart / 4096;
  out->f_bfree = free_all.QuadPart / 4096;
  out->f_bavail = free_to_user.QuadPart / 4096;
  out->f_namemax = 255;
  return 0;
}

ssize_t getrandom(void* out, size_t length, unsigned int) {
  if (BCryptGenRandom(nullptr, static_cast<PUCHAR>(out), static_cast<ULONG>(length), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
    errno = EIO;
    return -1;
  }
  return static_cast<ssize_t>(length);
}

}  // extern "C"
