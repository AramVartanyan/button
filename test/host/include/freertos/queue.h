#pragma once
#include "sim.h"
#ifdef __cplusplus
extern "C" {
#endif
QueueHandle_t xQueueCreate(UBaseType_t len, UBaseType_t item);
BaseType_t xQueueOverwrite(QueueHandle_t q, const void* item);
BaseType_t xQueueReceive(QueueHandle_t q, void* buf, TickType_t wait);
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q);
void vQueueDelete(QueueHandle_t q);

#ifdef __cplusplus
}
#endif