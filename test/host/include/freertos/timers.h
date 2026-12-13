#pragma once
#include "sim.h"
#ifdef __cplusplus
extern "C" {
#endif
TimerHandle_t xTimerCreate(const char* name, TickType_t period, UBaseType_t autoReload, void* id, TimerCallbackFunction_t cb);
void* pvTimerGetTimerID(TimerHandle_t t);
BaseType_t xTimerStart(TimerHandle_t t, TickType_t wait);
BaseType_t xTimerStop(TimerHandle_t t, TickType_t wait);
BaseType_t xTimerReset(TimerHandle_t t, TickType_t wait);
BaseType_t xTimerChangePeriod(TimerHandle_t t, TickType_t p, TickType_t wait);
BaseType_t xTimerDelete(TimerHandle_t t, TickType_t wait);
BaseType_t xTimerStopFromISR(TimerHandle_t t, BaseType_t* woken);
BaseType_t xTimerResetFromISR(TimerHandle_t t, BaseType_t* woken);

#ifdef __cplusplus
}
#endif