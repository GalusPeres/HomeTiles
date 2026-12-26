#pragma once
#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*TaskFunction_t)(void*);
typedef enum { eNoAction = 0, eSetBits, eIncrement, eSetValueWithOverwrite, eSetValueWithoutOverwrite } eNotifyAction;
typedef enum { eRunning = 0, eReady, eBlocked, eSuspended, eDeleted, eInvalid } eTaskState;

// The stack size of the caller is a lower bound only: 64-bit code needs more
// than the ESP32's, and unused pages cost nothing.
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char* name, uint32_t stack, void* arg,
                                   UBaseType_t prio, TaskHandle_t* out, BaseType_t core);
BaseType_t xTaskCreate(TaskFunction_t fn, const char* name, uint32_t stack, void* arg,
                       UBaseType_t prio, TaskHandle_t* out);
void vTaskDelete(TaskHandle_t task);
void vTaskDelay(TickType_t ticks);
BaseType_t xTaskDelayUntil(TickType_t* previous, TickType_t increment);
#define vTaskDelayUntil(previous, increment) ((void)xTaskDelayUntil((previous), (increment)))
TickType_t xTaskGetTickCount(void);
TaskHandle_t xTaskGetCurrentTaskHandle(void);
TaskHandle_t xTaskGetHandle(const char* name);
const char* pcTaskGetName(TaskHandle_t task);
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t task);
UBaseType_t uxTaskPriorityGet(TaskHandle_t task);
void vTaskPrioritySet(TaskHandle_t task, UBaseType_t prio);
eTaskState eTaskGetState(TaskHandle_t task);
// Only what HomeTiles reads (core_share.cpp); a task's time is not counted here.
typedef struct { TaskHandle_t xHandle; uint32_t ulRunTimeCounter; } TaskStatus_t;
void vTaskGetInfo(TaskHandle_t task, TaskStatus_t* status, BaseType_t stack, eTaskState state);
TaskHandle_t xTaskGetIdleTaskHandleForCore(BaseType_t core);
void taskYIELD(void);

BaseType_t xTaskNotify(TaskHandle_t task, uint32_t value, eNotifyAction action);
BaseType_t xTaskNotifyGive(TaskHandle_t task);
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks);
BaseType_t xTaskNotifyWait(uint32_t clear_entry, uint32_t clear_exit, uint32_t* value, TickType_t ticks);
#define xTaskNotifyFromISR(task, value, action, woken) xTaskNotify((task), (value), (action))
#define vTaskNotifyGiveFromISR(task, woken) ((void)xTaskNotifyGive(task))

#ifdef __cplusplus
}
#endif

// As ESP-IDF does: whoever has the tasks has its additions, too.
#include "freertos/idf_additions.h"
