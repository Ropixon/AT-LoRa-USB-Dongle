#ifndef ROPIXON_ZEPHYR_TIMERS_H
#define ROPIXON_ZEPHYR_TIMERS_H

#include "FreeRTOS.h"
#include <zephyr/sys/slist.h>

struct app_timer;
typedef struct app_timer *TimerHandle_t;
typedef void (*TimerCallbackFunction_t)(TimerHandle_t timer);

typedef struct app_timer
{
    sys_snode_t node;
    TickType_t period;
    void *id;
    TimerCallbackFunction_t callback;
    int64_t deadline;
    uint64_t order;
    bool auto_reload;
    bool active;
} StaticTimer_t;

TimerHandle_t xTimerCreateStatic(const char *name, TickType_t period,
                                BaseType_t auto_reload, void *id,
                                TimerCallbackFunction_t callback,
                                StaticTimer_t *storage);
TimerHandle_t xTimerCreate(const char *name, TickType_t period,
                          BaseType_t auto_reload, void *id,
                          TimerCallbackFunction_t callback);
BaseType_t xTimerStart(TimerHandle_t timer, TickType_t timeout);
BaseType_t xTimerStop(TimerHandle_t timer, TickType_t timeout);
BaseType_t xTimerChangePeriod(TimerHandle_t timer, TickType_t period, TickType_t timeout);
void *pvTimerGetTimerID(TimerHandle_t timer);
void vTimerSetTimerID(TimerHandle_t timer, void *id);

#endif
