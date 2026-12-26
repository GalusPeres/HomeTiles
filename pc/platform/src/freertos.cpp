// FreeRTOS tasks, queues, semaphores and notifications on POSIX threads.
// Priorities and core numbers are kept for the logs only: the Linux scheduler
// decides, and no code may depend on one task starving another.
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef _WIN32
#include "ht_windows.h"
#else
#include <sys/syscall.h>
#endif

#include <mutex>
#include <new>
#include <string>
#include <vector>

#include "freertos/idf_additions.h"

namespace {

constexpr size_t kMinStack = 1024 * 1024;

#ifdef _WIN32
// Windows' POSIX threads time their waits by the wall clock only.
constexpr clockid_t kWaitClock = CLOCK_REALTIME;
#else
constexpr clockid_t kWaitClock = CLOCK_MONOTONIC;
#endif

timespec deadline_after(TickType_t ticks) {
  timespec at;
  clock_gettime(kWaitClock, &at);
  at.tv_sec += ticks / 1000;
  at.tv_nsec += static_cast<long>(ticks % 1000) * 1000000L;
  if (at.tv_nsec >= 1000000000L) { at.tv_sec++; at.tv_nsec -= 1000000000L; }
  return at;
}

void init_cond(pthread_cond_t* cond) {
  pthread_condattr_t attr;
  pthread_condattr_init(&attr);
  pthread_condattr_setclock(&attr, kWaitClock);
  pthread_cond_init(cond, &attr);
  pthread_condattr_destroy(&attr);
}

// Waits until ready() holds. The mutex is held on entry and on return.
template <typename Ready>
bool wait_until(pthread_cond_t* cond, pthread_mutex_t* mutex, TickType_t ticks, Ready ready) {
  if (ready()) return true;
  if (ticks == 0) return false;
  if (ticks == portMAX_DELAY) {
    while (!ready()) pthread_cond_wait(cond, mutex);
    return true;
  }
  const timespec at = deadline_after(ticks);
  while (!ready()) {
    if (pthread_cond_timedwait(cond, mutex, &at) == ETIMEDOUT) return ready();
  }
  return true;
}

}  // namespace

struct ht_task {
  pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
  pthread_cond_t cond;
  std::string name;
  TaskFunction_t fn = nullptr;
  void* arg = nullptr;
  UBaseType_t prio = 1;
  uint32_t value = 0;
  bool notified = false;
  bool deleted = false;
  ht_task() { init_cond(&cond); }
};

struct ht_queue {
  pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
  pthread_cond_t readable;
  pthread_cond_t writable;
  uint8_t* items = nullptr;
  UBaseType_t length = 0;
  UBaseType_t item_size = 0;
  UBaseType_t head = 0;
  UBaseType_t count = 0;
  // Mutexes only.
  bool is_mutex = false;
  ht_task* holder = nullptr;
  UBaseType_t depth = 0;
  bool placed = false;
  ht_queue() { init_cond(&readable); init_cond(&writable); }
};
static_assert(sizeof(ht_queue) <= sizeof(StaticSemaphore_t), "static semaphore room");

namespace {

thread_local ht_task* t_self = nullptr;
std::mutex g_tasks_mutex;
// Task objects live on: a late notification to an ended task must stay
// harmless, and only a handful of tasks end during a run.
std::vector<ht_task*> g_tasks;

ht_task* self() {
  if (!t_self) {
    t_self = new ht_task();
    t_self->name = "main";
    std::lock_guard<std::mutex> lock(g_tasks_mutex);
    g_tasks.push_back(t_self);
  }
  return t_self;
}

void* task_entry(void* arg) {
  t_self = static_cast<ht_task*>(arg);
  char shown[16];
  strncpy(shown, t_self->name.c_str(), sizeof(shown) - 1);
  shown[sizeof(shown) - 1] = 0;
  pthread_setname_np(pthread_self(), shown);
  t_self->fn(t_self->arg);
  t_self->deleted = true;
  return nullptr;
}

#ifdef __EMSCRIPTEN__
// No system call numbers in a browser; never 0, which means "free" below.
int thread_id() { return static_cast<int>(gettid()); }
#elif defined(_WIN32)
int thread_id() { return ht_win_thread_id(); }
#else
int thread_id() { return static_cast<int>(syscall(SYS_gettid)); }
#endif

ht_queue* make_mutex(void* room) {
  ht_queue* q = room ? new (room) ht_queue() : new ht_queue();
  q->is_mutex = true;
  q->placed = room != nullptr;
  q->length = 1;
  q->count = 1;
  return q;
}

}  // namespace

extern "C" {

void ht_mux_init(portMUX_TYPE* mux) { mux->owner = 0; mux->count = 0; }

void ht_mux_enter(portMUX_TYPE* mux) {
  const int me = thread_id();
  if (__atomic_load_n(&mux->owner, __ATOMIC_RELAXED) == me) { mux->count++; return; }
  int expected = 0;
  unsigned spins = 0;
  while (!__atomic_compare_exchange_n(&mux->owner, &expected, me, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
    expected = 0;
    if (++spins > 200) sched_yield();
  }
  mux->count = 1;
}

void ht_mux_exit(portMUX_TYPE* mux) {
  if (--mux->count == 0) __atomic_store_n(&mux->owner, 0, __ATOMIC_RELEASE);
}

#ifdef _WIN32
BaseType_t xPortGetCoreID(void) { return ht_win_current_cpu() & 1; }
#elif defined(__EMSCRIPTEN__)
BaseType_t xPortGetCoreID(void) { return 0; }  // a page does not know
#else
BaseType_t xPortGetCoreID(void) { return sched_getcpu() & 1; }
#endif
BaseType_t xPortInIsrContext(void) { return pdFALSE; }

BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char* name, uint32_t stack, void* arg,
                                   UBaseType_t prio, TaskHandle_t* out, BaseType_t) {
  ht_task* task = new ht_task();
  task->fn = fn;
  task->arg = arg;
  task->name = name ? name : "task";
  task->prio = prio;
  {
    std::lock_guard<std::mutex> lock(g_tasks_mutex);
    g_tasks.push_back(task);
  }
  // Before the thread runs: tasks read their own handle variable.
  if (out) *out = task;
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&attr, stack * 4u > kMinStack ? stack * 4u : kMinStack);
  pthread_t thread;
  const int err = pthread_create(&thread, &attr, task_entry, task);
  pthread_attr_destroy(&attr);
  if (err != 0) {
    task->deleted = true;
    if (out) *out = nullptr;
    return pdFAIL;
  }
  return pdPASS;
}

BaseType_t xTaskCreate(TaskFunction_t fn, const char* name, uint32_t stack, void* arg, UBaseType_t prio, TaskHandle_t* out) {
  return xTaskCreatePinnedToCore(fn, name, stack, arg, prio, out, tskNO_AFFINITY);
}

void vTaskDelete(TaskHandle_t task) {
  // The firmware's tasks only end themselves. Ending another thread from
  // outside would leave its locks held, so that stays a loud error.
  if (task && task != self()) {
    fprintf(stderr, "[Linux] vTaskDelete of another task (%s) is not supported\n", task->name.c_str());
    abort();
  }
  self()->deleted = true;
  pthread_exit(nullptr);
}

void vTaskDelay(TickType_t ticks) {
  if (ticks == 0) { sched_yield(); return; }
#ifdef _WIN32
  ht_win_sleep_ms(ticks);
#else
  const timespec at = deadline_after(ticks);
  while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &at, nullptr) == EINTR) {}
#endif
}

TickType_t xTaskGetTickCount(void) {
  timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  static const time_t start = now.tv_sec;
  return static_cast<TickType_t>((now.tv_sec - start) * 1000 + now.tv_nsec / 1000000);
}

BaseType_t xTaskDelayUntil(TickType_t* previous, TickType_t increment) {
  const TickType_t next = *previous + increment;
  const int32_t wait = static_cast<int32_t>(next - xTaskGetTickCount());
  *previous = next;
  if (wait <= 0) return pdFALSE;
  vTaskDelay(static_cast<TickType_t>(wait));
  return pdTRUE;
}

TaskHandle_t xTaskGetCurrentTaskHandle(void) { return self(); }

TaskHandle_t xTaskGetHandle(const char* name) {
  std::lock_guard<std::mutex> lock(g_tasks_mutex);
  for (ht_task* task : g_tasks) if (!task->deleted && task->name == name) return task;
  return nullptr;
}

const char* pcTaskGetName(TaskHandle_t task) { return (task ? task : self())->name.c_str(); }
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t) { return kMinStack; }
UBaseType_t uxTaskPriorityGet(TaskHandle_t task) { return (task ? task : self())->prio; }
void vTaskPrioritySet(TaskHandle_t task, UBaseType_t prio) { (task ? task : self())->prio = prio; }
eTaskState eTaskGetState(TaskHandle_t task) { return !task ? eInvalid : task->deleted ? eDeleted : eReady; }
void taskYIELD(void) { sched_yield(); }
void vTaskGetInfo(TaskHandle_t task, TaskStatus_t* status, BaseType_t, eTaskState) { *status = {task, 0}; }
TaskHandle_t xTaskGetIdleTaskHandleForCore(BaseType_t) { return nullptr; }

BaseType_t xTaskNotify(TaskHandle_t task, uint32_t value, eNotifyAction action) {
  if (!task) return pdFAIL;
  BaseType_t ok = pdPASS;
  pthread_mutex_lock(&task->mutex);
  switch (action) {
    case eSetBits: task->value |= value; break;
    case eIncrement: task->value++; break;
    case eSetValueWithOverwrite: task->value = value; break;
    case eSetValueWithoutOverwrite: if (task->notified) ok = pdFAIL; else task->value = value; break;
    case eNoAction: break;
  }
  task->notified = true;
  pthread_cond_broadcast(&task->cond);
  pthread_mutex_unlock(&task->mutex);
  return ok;
}

BaseType_t xTaskNotifyGive(TaskHandle_t task) { return xTaskNotify(task, 0, eIncrement); }

uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks) {
  ht_task* me = self();
  pthread_mutex_lock(&me->mutex);
  wait_until(&me->cond, &me->mutex, ticks, [&] { return me->value != 0; });
  const uint32_t value = me->value;
  if (value) me->value = clear ? 0 : value - 1;
  me->notified = false;
  pthread_mutex_unlock(&me->mutex);
  return value;
}

BaseType_t xTaskNotifyWait(uint32_t clear_entry, uint32_t clear_exit, uint32_t* value, TickType_t ticks) {
  ht_task* me = self();
  pthread_mutex_lock(&me->mutex);
  if (!me->notified) me->value &= ~clear_entry;
  const bool got = wait_until(&me->cond, &me->mutex, ticks, [&] { return me->notified; });
  if (value) *value = me->value;
  if (got) me->value &= ~clear_exit;
  me->notified = false;
  pthread_mutex_unlock(&me->mutex);
  return got ? pdTRUE : pdFALSE;
}

QueueHandle_t xQueueCreate(UBaseType_t length, UBaseType_t item_size) {
  ht_queue* q = new ht_queue();
  q->length = length;
  q->item_size = item_size;
  if (item_size) q->items = static_cast<uint8_t*>(calloc(length, item_size));
  return q;
}

void vQueueDelete(QueueHandle_t q) {
  if (!q) return;
  free(q->items);
  pthread_cond_destroy(&q->readable);
  pthread_cond_destroy(&q->writable);
  pthread_mutex_destroy(&q->mutex);
  if (q->placed) q->~ht_queue(); else delete q;
}

BaseType_t ht_queue_send(QueueHandle_t q, const void* item, TickType_t ticks, int mode) {
  if (!q) return pdFAIL;
  pthread_mutex_lock(&q->mutex);
  if (mode == 2) {
    if (q->count == q->length) q->count--;
  } else if (!wait_until(&q->writable, &q->mutex, ticks, [&] { return q->count < q->length; })) {
    pthread_mutex_unlock(&q->mutex);
    return errQUEUE_FULL;
  }
  UBaseType_t slot;
  if (mode == 1) { q->head = (q->head + q->length - 1) % q->length; slot = q->head; }
  else slot = (q->head + q->count) % q->length;
  if (q->item_size) memcpy(q->items + static_cast<size_t>(slot) * q->item_size, item, q->item_size);
  q->count++;
  pthread_cond_signal(&q->readable);
  pthread_mutex_unlock(&q->mutex);
  return pdTRUE;
}

BaseType_t ht_queue_receive(QueueHandle_t q, void* item, TickType_t ticks, int peek) {
  if (!q) return pdFAIL;
  pthread_mutex_lock(&q->mutex);
  if (!wait_until(&q->readable, &q->mutex, ticks, [&] { return q->count > 0; })) {
    pthread_mutex_unlock(&q->mutex);
    return pdFALSE;
  }
  if (q->item_size) memcpy(item, q->items + static_cast<size_t>(q->head) * q->item_size, q->item_size);
  if (peek) {
    pthread_cond_signal(&q->readable);
  } else {
    q->head = (q->head + 1) % q->length;
    q->count--;
    pthread_cond_signal(&q->writable);
  }
  pthread_mutex_unlock(&q->mutex);
  return pdTRUE;
}

BaseType_t xQueueReset(QueueHandle_t q) {
  pthread_mutex_lock(&q->mutex);
  q->head = q->count = 0;
  pthread_cond_broadcast(&q->writable);
  pthread_mutex_unlock(&q->mutex);
  return pdPASS;
}

UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q) {
  pthread_mutex_lock(&q->mutex);
  const UBaseType_t n = q->count;
  pthread_mutex_unlock(&q->mutex);
  return n;
}

UBaseType_t uxQueueSpacesAvailable(QueueHandle_t q) { return q->length - uxQueueMessagesWaiting(q); }

SemaphoreHandle_t xSemaphoreCreateMutex(void) { return make_mutex(nullptr); }
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t* room) { return make_mutex(room); }
SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void) { return make_mutex(nullptr); }
SemaphoreHandle_t xSemaphoreCreateBinary(void) { return xSemaphoreCreateCounting(1, 0); }

SemaphoreHandle_t xSemaphoreCreateCounting(UBaseType_t max, UBaseType_t initial) {
  ht_queue* q = new ht_queue();
  q->length = max;
  q->count = initial;
  return q;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t q, TickType_t ticks) {
  if (!q) return pdFAIL;
  pthread_mutex_lock(&q->mutex);
  const bool got = wait_until(&q->readable, &q->mutex, ticks, [&] { return q->count > 0; });
  if (got) {
    q->count--;
    if (q->is_mutex) { q->holder = self(); q->depth = 1; }
  }
  pthread_mutex_unlock(&q->mutex);
  return got ? pdTRUE : pdFALSE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t q) {
  if (!q) return pdFAIL;
  pthread_mutex_lock(&q->mutex);
  const bool ok = q->count < q->length;
  if (ok) {
    q->count++;
    q->holder = nullptr;
    q->depth = 0;
    pthread_cond_signal(&q->readable);
  }
  pthread_mutex_unlock(&q->mutex);
  return ok ? pdTRUE : pdFALSE;
}

BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t q, TickType_t ticks) {
  pthread_mutex_lock(&q->mutex);
  const bool mine = q->holder == self();
  if (mine) q->depth++;
  pthread_mutex_unlock(&q->mutex);
  return mine ? pdTRUE : xSemaphoreTake(q, ticks);
}

BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t q) {
  pthread_mutex_lock(&q->mutex);
  const bool mine = q->holder == self();
  const bool last = mine && --q->depth == 0;
  pthread_mutex_unlock(&q->mutex);
  if (!mine) return pdFAIL;
  return last ? xSemaphoreGive(q) : pdTRUE;
}

TaskHandle_t xSemaphoreGetMutexHolder(SemaphoreHandle_t q) { return q->holder; }

}  // extern "C"
