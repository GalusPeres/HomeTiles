#pragma once
#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

QueueHandle_t xQueueCreate(UBaseType_t length, UBaseType_t item_size);
void vQueueDelete(QueueHandle_t queue);
BaseType_t ht_queue_send(QueueHandle_t queue, const void* item, TickType_t ticks, int mode);
BaseType_t ht_queue_receive(QueueHandle_t queue, void* item, TickType_t ticks, int peek);
BaseType_t xQueueReset(QueueHandle_t queue);
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t queue);
UBaseType_t uxQueueSpacesAvailable(QueueHandle_t queue);
// mode: 0 back, 1 front, 2 overwrite
#define xQueueSend(q, item, ticks) ht_queue_send((q), (item), (ticks), 0)
#define xQueueSendToBack(q, item, ticks) ht_queue_send((q), (item), (ticks), 0)
#define xQueueSendToFront(q, item, ticks) ht_queue_send((q), (item), (ticks), 1)
#define xQueueOverwrite(q, item) ht_queue_send((q), (item), 0, 2)
#define xQueueSendFromISR(q, item, woken) ht_queue_send((q), (item), 0, 0)
#define xQueueOverwriteFromISR(q, item, woken) ht_queue_send((q), (item), 0, 2)
#define xQueueReceive(q, item, ticks) ht_queue_receive((q), (item), (ticks), 0)
#define xQueueReceiveFromISR(q, item, woken) ht_queue_receive((q), (item), 0, 0)
#define xQueuePeek(q, item, ticks) ht_queue_receive((q), (item), (ticks), 1)

#ifdef __cplusplus
}
#endif
