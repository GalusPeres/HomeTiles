// Time, memory, restart, random numbers, timers and the Serial log.
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <set>
#include <thread>

#include <Arduino.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#include "esp_mac.h"
#include "esp_timer.h"
#include "ht_linux.h"
#include "nvs_flash.h"
#include "src/core/firmware/github_update.h"
#ifdef _WIN32
#include <unordered_set>

#include "ht_windows.h"
#endif

const std::string& ht_linux_data_dir() {
  static const std::string dir = [] {
    const char* set = getenv("HOMETILES_DATA");
    return std::string(set && *set ? set : "./data");
  }();
  return dir;
}

void ht_linux_mark(const char* what) {
#ifdef _WIN32
  printf("[Linux] %5.1f s since Windows started: %s\n", ht_win_uptime_s(), what);
#else
  timespec up{};
  clock_gettime(CLOCK_BOOTTIME, &up);
  printf("[Linux] %5.1f s since power on: %s\n", static_cast<double>(up.tv_sec) + static_cast<double>(up.tv_nsec) / 1e9, what);
#endif
  fflush(stdout);
}

namespace {

int64_t now_us() {
  timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return static_cast<int64_t>(now.tv_sec) * 1000000 + now.tv_nsec / 1000;
}
const int64_t g_start_us = now_us();

// Available memory in bytes as the kernel reports it, read at most every
// 200 ms: the firmware logs and checks it often.
size_t mem_info(const char* key) {
#ifdef _WIN32
  const unsigned long long bytes = ht_win_memory(!strcmp(key, "MemTotal"));
#else
  FILE* f = fopen("/proc/meminfo", "re");
  if (!f) return 256u * 1024 * 1024;
  char line[128];
  unsigned long long kb = 0;
  const size_t n = strlen(key);
  while (fgets(line, sizeof(line), f)) if (!strncmp(line, key, n) && line[n] == ':') { sscanf(line + n + 1, "%llu", &kb); break; }
  fclose(f);
  const unsigned long long bytes = kb * 1024;
#endif
  // 32-bit printing and sums in the shared code: never more than 1 GiB.
  return bytes > (1ull << 30) ? size_t{1} << 30 : static_cast<size_t>(bytes);
}

size_t free_bytes() {
  static std::atomic<int64_t> at{-1000000};
  static std::atomic<size_t> value{0};
  const int64_t now = now_us();
  if (now - at.load() > 200000) { value = mem_info("MemAvailable"); at = now; }
  return value.load();
}

std::atomic<size_t> g_min_free{SIZE_MAX};

}  // namespace

extern "C" {

unsigned long millis(void) { return static_cast<uint32_t>((now_us() - g_start_us) / 1000); }
unsigned long micros(void) { return static_cast<uint32_t>(now_us() - g_start_us); }
int64_t esp_timer_get_time(void) { return now_us() - g_start_us; }
// The sketch opens with two seconds for a serial monitor to attach; nobody
// waits for one here.
void delay(uint32_t ms) {
  static std::atomic<bool> opening{true};
  if (opening.exchange(false) && ms == 2000) return;
  vTaskDelay(ms);
}
void delayMicroseconds(uint32_t us) { usleep(us); }
void yield(void) { taskYIELD(); }
void pinMode(uint8_t, uint8_t) {}
void digitalWrite(uint8_t, uint8_t) {}
int digitalRead(uint8_t) { return 0; }
uint32_t getCpuFrequencyMhz(void) { return 1000; }
bool setCpuFrequencyMhz(uint32_t) { return true; }
uint32_t getXtalFrequencyMhz(void) { return 40; }
uint32_t getApbFrequency(void) { return 80000000; }
bool psramFound(void) { return true; }
bool psramInit(void) { return true; }
void* ps_malloc(size_t size) { return malloc(size); }
void* ps_calloc(size_t n, size_t size) { return calloc(n, size); }
void* ps_realloc(void* p, size_t size) { return realloc(p, size); }

float temperatureRead(void) {
  FILE* f = fopen("/sys/class/thermal/thermal_zone0/temp", "re");
  if (!f) return NAN;
  int milli = 0;
  const bool ok = fscanf(f, "%d", &milli) == 1;
  fclose(f);
  return ok ? milli / 1000.0f : NAN;
}

#ifdef _WIN32
// Windows has no posix_memalign(): its aligned blocks come from
// _aligned_malloc() and must go back through _aligned_free(). HomeTiles frees
// them with heap_caps_free(), so those blocks are remembered here. malloc()
// already gives 16 bytes.
namespace {
std::mutex g_aligned_mutex;
std::unordered_set<void*> g_aligned;
}  // namespace
void* heap_caps_malloc(size_t size, uint32_t) { return malloc(size); }
void* heap_caps_calloc(size_t n, size_t size, uint32_t) { return calloc(n, size); }
void* heap_caps_realloc(void* p, size_t size, uint32_t) {
  { std::lock_guard<std::mutex> lock(g_aligned_mutex); if (p && g_aligned.count(p)) return nullptr; }
  return realloc(p, size);
}
void heap_caps_free(void* p) {
  if (!p) return;
  {
    std::lock_guard<std::mutex> lock(g_aligned_mutex);
    if (g_aligned.erase(p)) { _aligned_free(p); return; }
  }
  free(p);
}
void* heap_caps_aligned_alloc(size_t alignment, size_t size, uint32_t) {
  if (alignment <= 16) return malloc(size ? size : 1);
  void* p = _aligned_malloc(size ? size : 1, alignment);
  if (p) { std::lock_guard<std::mutex> lock(g_aligned_mutex); g_aligned.insert(p); }
  return p;
}
#else
void* heap_caps_malloc(size_t size, uint32_t) { return malloc(size); }
void* heap_caps_calloc(size_t n, size_t size, uint32_t) { return calloc(n, size); }
void* heap_caps_realloc(void* p, size_t size, uint32_t) { return realloc(p, size); }
void heap_caps_free(void* p) { free(p); }
void* heap_caps_aligned_alloc(size_t alignment, size_t size, uint32_t) {
  void* p = nullptr;
  if (alignment < sizeof(void*)) alignment = sizeof(void*);
  return posix_memalign(&p, alignment, size ? size : 1) == 0 ? p : nullptr;
}
#endif
void* heap_caps_aligned_calloc(size_t alignment, size_t n, size_t size, uint32_t caps) {
  void* p = heap_caps_aligned_alloc(alignment, n * size, caps);
  if (p) memset(p, 0, n * size);
  return p;
}
void heap_caps_aligned_free(void* p) { heap_caps_free(p); }
void* heap_caps_malloc_prefer(size_t size, size_t, ...) { return malloc(size); }
void* heap_caps_calloc_prefer(size_t n, size_t size, size_t, ...) { return calloc(n, size); }
size_t heap_caps_get_free_size(uint32_t) {
  const size_t now = free_bytes();
  size_t low = g_min_free.load();
  while (now < low && !g_min_free.compare_exchange_weak(low, now)) {}
  return now;
}
size_t heap_caps_get_total_size(uint32_t) { static const size_t total = mem_info("MemTotal"); return total; }
size_t heap_caps_get_minimum_free_size(uint32_t caps) { heap_caps_get_free_size(caps); return g_min_free.load(); }
size_t heap_caps_get_largest_free_block(uint32_t caps) { return heap_caps_get_free_size(caps); }
size_t heap_caps_get_allocated_size(void*) { return 0; }
void heap_caps_get_info(multi_heap_info_t* info, uint32_t caps) {
  *info = {};
  info->total_free_bytes = info->largest_free_block = heap_caps_get_free_size(caps);
  info->minimum_free_bytes = heap_caps_get_minimum_free_size(caps);
  info->total_allocated_bytes = heap_caps_get_total_size(caps) - info->total_free_bytes;
}
void heap_caps_malloc_extmem_enable(size_t) {}
bool heap_caps_check_integrity_all(bool) { return true; }

void esp_fill_random(void* out, size_t length) {
  uint8_t* at = static_cast<uint8_t*>(out);
  while (length) {
    const ssize_t n = getrandom(at, length, 0);
    if (n < 0) { if (errno == EINTR) continue; abort(); }
    at += n;
    length -= static_cast<size_t>(n);
  }
}
uint32_t esp_random(void) { uint32_t v; esp_fill_random(&v, sizeof(v)); return v; }

// The supervisor (OpenRC in the image, the start script in Docker) starts the
// program again; code 0 after a wanted restart keeps it apart from a crash.
static const char* restart_mark() {
  static const std::string path = ht_linux_data_dir() + "/.restarted";
  return path.c_str();
}
esp_reset_reason_t esp_reset_reason(void) {
  static const esp_reset_reason_t reason = [] {
    const bool wanted = unlink(restart_mark()) == 0;
    return wanted ? ESP_RST_SW : ESP_RST_POWERON;
  }();
  return reason;
}
void esp_restart(void) {
  const int fd = open(restart_mark(), O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
  if (fd >= 0) close(fd);
  fflush(stdout);
#ifdef __EMSCRIPTEN__
  // The page keeps the data folder and loads the panel again (web/panel.js);
  // this thread waits for that.
  MAIN_THREAD_ASYNC_EM_ASM({ if (Module.htRestart) Module.htRestart(); });
  for (;;) sleep(60);
#elif defined(_WIN32)
  // No supervisor on a PC: the program starts itself again, then ends.
  ht_win_restart();
#else
  // No static destructors: other threads still run.
  _exit(0);
#endif
}
uint32_t esp_get_free_heap_size(void) { return static_cast<uint32_t>(heap_caps_get_free_size(0)); }
uint32_t esp_get_minimum_free_heap_size(void) { return static_cast<uint32_t>(heap_caps_get_minimum_free_size(0)); }
#ifdef __EMSCRIPTEN__
const char* esp_get_idf_version(void) { return "browser"; }
#elif defined(_WIN32)
const char* esp_get_idf_version(void) { return "windows"; }
#else
const char* esp_get_idf_version(void) { return "linux"; }
#endif

const char* esp_err_to_name(esp_err_t err) {
  switch (err) {
    case ESP_OK: return "ESP_OK";
    case ESP_FAIL: return "ESP_FAIL";
    case ESP_ERR_NO_MEM: return "ESP_ERR_NO_MEM";
    case ESP_ERR_INVALID_ARG: return "ESP_ERR_INVALID_ARG";
    case ESP_ERR_INVALID_STATE: return "ESP_ERR_INVALID_STATE";
    case ESP_ERR_INVALID_SIZE: return "ESP_ERR_INVALID_SIZE";
    case ESP_ERR_NOT_FOUND: return "ESP_ERR_NOT_FOUND";
    case ESP_ERR_NOT_SUPPORTED: return "ESP_ERR_NOT_SUPPORTED";
    case ESP_ERR_TIMEOUT: return "ESP_ERR_TIMEOUT";
    case ESP_ERR_NVS_NOT_FOUND: return "ESP_ERR_NVS_NOT_FOUND";
    case ESP_ERR_NVS_INVALID_LENGTH: return "ESP_ERR_NVS_INVALID_LENGTH";
    case ESP_ERR_NVS_NOT_ENOUGH_SPACE: return "ESP_ERR_NVS_NOT_ENOUGH_SPACE";
  }
  static thread_local char text[16];
  snprintf(text, sizeof(text), "0x%x", err);
  return text;
}

bool getLocalTime(struct tm* info, uint32_t ms) {
  const uint32_t start = millis();
  for (;;) {
    const time_t now = time(nullptr);
    localtime_r(&now, info);
    if (info->tm_year > 2016 - 1900) return true;
    if (millis() - start >= ms) return false;
    delay(10);
  }
}
// The operating system keeps the clock (chrony in the image); HomeTiles only
// chooses the time zone.
void configTzTime(const char* tz, const char*, const char*, const char*) { setenv("TZ", tz, 1); tzset(); }
void configTime(long, int, const char*, const char*, const char*) {}

}  // extern "C"

// One thread runs every timer callback, like ESP-IDF's timer task.
struct esp_timer {
  esp_timer_create_args_t args;
  int64_t due = 0;
  uint64_t period = 0;
  bool active = false;
};
namespace {
std::mutex g_timer_mutex;
std::condition_variable g_timer_cond;
std::set<esp_timer*> g_timers;
void timer_thread() {
  pthread_setname_np(pthread_self(), "esp_timer");
  std::unique_lock<std::mutex> lock(g_timer_mutex);
  for (;;) {
    esp_timer* next = nullptr;
    for (esp_timer* t : g_timers) if (t->active && (!next || t->due < next->due)) next = t;
    if (!next) { g_timer_cond.wait(lock); continue; }
    const int64_t wait = next->due - now_us();
    if (wait > 0) { g_timer_cond.wait_for(lock, std::chrono::microseconds(wait)); continue; }
    if (next->period) { next->due += static_cast<int64_t>(next->period); if (next->due < now_us()) next->due = now_us() + static_cast<int64_t>(next->period); }
    else next->active = false;
    const esp_timer_create_args_t args = next->args;
    lock.unlock();
    args.callback(args.arg);
    lock.lock();
  }
}
esp_err_t timer_start(esp_timer* t, uint64_t first, uint64_t period) {
  std::lock_guard<std::mutex> lock(g_timer_mutex);
  if (t->active) return ESP_ERR_INVALID_STATE;
  t->due = now_us() + static_cast<int64_t>(first);
  t->period = period;
  t->active = true;
  g_timer_cond.notify_all();
  return ESP_OK;
}
}  // namespace
extern "C" {
esp_err_t esp_timer_create(const esp_timer_create_args_t* args, esp_timer_handle_t* out) {
  static std::once_flag once;
  std::call_once(once, [] { std::thread(timer_thread).detach(); });
  esp_timer* t = new esp_timer();
  t->args = *args;
  std::lock_guard<std::mutex> lock(g_timer_mutex);
  g_timers.insert(t);
  *out = t;
  return ESP_OK;
}
esp_err_t esp_timer_start_periodic(esp_timer_handle_t t, uint64_t us) { return timer_start(t, us, us); }
esp_err_t esp_timer_start_once(esp_timer_handle_t t, uint64_t us) { return timer_start(t, us, 0); }
esp_err_t esp_timer_stop(esp_timer_handle_t t) {
  std::lock_guard<std::mutex> lock(g_timer_mutex);
  if (!t->active) return ESP_ERR_INVALID_STATE;
  t->active = false;
  return ESP_OK;
}
esp_err_t esp_timer_delete(esp_timer_handle_t t) {
  std::lock_guard<std::mutex> lock(g_timer_mutex);
  g_timers.erase(t);
  delete t;
  return ESP_OK;
}
bool esp_timer_is_active(esp_timer_handle_t t) { std::lock_guard<std::mutex> lock(g_timer_mutex); return t->active; }
}

HardwareSerial Serial;
size_t HardwareSerial::write(uint8_t c) { return write(&c, 1); }
size_t HardwareSerial::write(const uint8_t* data, size_t size) {
  const size_t n = fwrite(data, 1, size, stdout);
  if (size && data[size - 1] == '\n') fflush(stdout);
  return n;
}
void HardwareSerial::flush() { fflush(stdout); }
int HardwareSerial::available() { pollfd p{STDIN_FILENO, POLLIN, 0}; return isatty(STDIN_FILENO) && poll(&p, 1, 0) > 0 ? 1 : 0; }
int HardwareSerial::read() { uint8_t c; return available() && ::read(STDIN_FILENO, &c, 1) == 1 ? c : -1; }

EspClass ESP;
void EspClass::restart() { esp_restart(); }
uint32_t EspClass::getHeapSize() { return static_cast<uint32_t>(heap_caps_get_total_size(0)); }
uint32_t EspClass::getFreeHeap() { return esp_get_free_heap_size(); }
uint32_t EspClass::getMinFreeHeap() { return esp_get_minimum_free_heap_size(); }
uint32_t EspClass::getMaxAllocHeap() { return getFreeHeap(); }
uint32_t EspClass::getPsramSize() { return getHeapSize(); }
uint32_t EspClass::getFreePsram() { return getFreeHeap(); }
uint32_t EspClass::getMinFreePsram() { return getMinFreeHeap(); }
uint32_t EspClass::getMaxAllocPsram() { return getFreeHeap(); }
uint32_t EspClass::getFlashChipSize() { return 16 * 1024 * 1024; }
uint32_t EspClass::getFreeSketchSpace() { return 0; }
#ifdef _WIN32
uint32_t EspClass::getSketchSize() { return static_cast<uint32_t>(ht_win_program_size()); }
#else
uint32_t EspClass::getSketchSize() { struct stat st{}; return stat("/proc/self/exe", &st) == 0 ? static_cast<uint32_t>(st.st_size) : 0; }
#endif
uint32_t EspClass::getCpuFreqMHz() { return getCpuFrequencyMhz(); }
uint32_t EspClass::getCycleCount() { return static_cast<uint32_t>(now_us() * 1000); }
uint64_t EspClass::getEfuseMac() { uint8_t m[6]; esp_read_mac(m, ESP_MAC_BASE); uint64_t v = 0; memcpy(&v, m, 6); return v; }
#ifdef _WIN32
uint8_t EspClass::getChipCores() { return static_cast<uint8_t>(ht_win_cpu_count()); }
const char* EspClass::getChipModel() { return "Windows"; }
#else
uint8_t EspClass::getChipCores() { return static_cast<uint8_t>(sysconf(_SC_NPROCESSORS_ONLN)); }
const char* EspClass::getChipModel() { return "Linux"; }
#endif
const char* EspClass::getSdkVersion() { return esp_get_idf_version(); }

long random(long high) { return high <= 0 ? 0 : static_cast<long>(esp_random() % static_cast<uint32_t>(high)); }
long random(long low, long high) { return low >= high ? low : low + random(high - low); }
void randomSeed(unsigned long) {}
long map(long x, long in_min, long in_max, long out_min, long out_max) {
  const long run = in_max - in_min;
  return run == 0 ? -1 : (x - in_min) * (out_max - out_min) / run + out_min;
}

void GithubUpdate::openDownloadPage() {
  constexpr char kPage[] = "https://galusperes.github.io/windows/";
  Serial.printf("[Update] The new version: %s\n", kPage);
#ifdef _WIN32
  ht_win_open_page(kPage);
#endif
}
