#pragma once
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
// Every allocation is ordinary memory here, so the capabilities are ignored.
#define xTaskCreatePinnedToCoreWithCaps(fn, name, stack, arg, prio, out, core, caps) \
  xTaskCreatePinnedToCore((fn), (name), (stack), (arg), (prio), (out), (core))
#define xTaskCreateWithCaps(fn, name, stack, arg, prio, out, caps) \
  xTaskCreate((fn), (name), (stack), (arg), (prio), (out))
#define vTaskDeleteWithCaps(task) vTaskDelete(task)
#define xQueueCreateWithCaps(length, size, caps) xQueueCreate((length), (size))
#define vQueueDeleteWithCaps(queue) vQueueDelete(queue)
#define xSemaphoreCreateBinaryWithCaps(caps) xSemaphoreCreateBinary()
#define xSemaphoreCreateMutexWithCaps(caps) xSemaphoreCreateMutex()
#define vSemaphoreDeleteWithCaps(sem) vQueueDelete(sem)
