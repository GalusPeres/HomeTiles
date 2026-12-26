#pragma once
// FreeRTOS names on POSIX threads (platform/src/freertos.cpp). One tick is one
// millisecond, like CONFIG_FREERTOS_HZ=1000 in the firmware.
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "sdkconfig.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef int BaseType_t;
typedef unsigned int UBaseType_t;
typedef uint32_t TickType_t;
typedef uint8_t StackType_t;
typedef struct ht_task* TaskHandle_t;
typedef struct ht_queue* QueueHandle_t;
typedef struct ht_queue* SemaphoreHandle_t;
typedef struct { void* unused; } StaticTask_t;
// Room for the port's own queue object; xSemaphoreCreateMutexStatic places it here.
typedef struct { uint8_t room[256] __attribute__((aligned(16))); } ht_static_queue_t;
typedef ht_static_queue_t StaticSemaphore_t;
typedef ht_static_queue_t StaticQueue_t;

#define pdFALSE 0
#define pdTRUE 1
#define pdFAIL 0
#define pdPASS 1
#define errQUEUE_FULL 0
#define configTICK_RATE_HZ 1000
#define configMAX_PRIORITIES 25
#define configMINIMAL_STACK_SIZE 2048
#define portTICK_PERIOD_MS 1
#define portMAX_DELAY 0xffffffffUL
#define portNUM_PROCESSORS 2
#define configASSERT(x) do { if (!(x)) { fprintf(stderr, "assert %s at %s:%d\n", #x, __FILE__, __LINE__); abort(); } } while (0)
#define ARDUINO_RUNNING_CORE 1
#define tskNO_AFFINITY 0x7fffffff
#define tskIDLE_PRIORITY 0
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define pdTICKS_TO_MS(t) ((uint32_t)(t))

// A critical section is a short lock shared by the threads that use the same
// mux; nothing runs in interrupt context here.
typedef struct { volatile int owner; int count; } portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED {0, 0}
#define SPINLOCK_INITIALIZER portMUX_INITIALIZER_UNLOCKED
void ht_mux_init(portMUX_TYPE* mux);
void ht_mux_enter(portMUX_TYPE* mux);
void ht_mux_exit(portMUX_TYPE* mux);
#define portMUX_INITIALIZE(mux) ht_mux_init(mux)
#define spinlock_initialize(mux) ht_mux_init(mux)
#define portENTER_CRITICAL(mux) ht_mux_enter(mux)
#define portEXIT_CRITICAL(mux) ht_mux_exit(mux)
#define portENTER_CRITICAL_ISR(mux) ht_mux_enter(mux)
#define portEXIT_CRITICAL_ISR(mux) ht_mux_exit(mux)
#define portENTER_CRITICAL_SAFE(mux) ht_mux_enter(mux)
#define portEXIT_CRITICAL_SAFE(mux) ht_mux_exit(mux)
#define taskENTER_CRITICAL(mux) ht_mux_enter(mux)
#define taskEXIT_CRITICAL(mux) ht_mux_exit(mux)
#define portYIELD_FROM_ISR(...) ((void)0)
#define portYIELD() taskYIELD()

BaseType_t xPortGetCoreID(void);
BaseType_t xPortInIsrContext(void);

#ifdef __cplusplus
}
#endif
