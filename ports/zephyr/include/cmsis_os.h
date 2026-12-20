#ifndef ROPIXON_ZEPHYR_CMSIS_OS_H
#define ROPIXON_ZEPHYR_CMSIS_OS_H

#include "FreeRTOS.h"
#include "queue.h"
#include "semphr.h"
#include "timers.h"

typedef QueueHandle_t osMessageQId;
typedef QueueHandle_t osMessageQueueId_t;
typedef SemaphoreHandle_t osSemaphoreId;
typedef SemaphoreHandle_t osMutexId_t;
typedef k_tid_t osThreadId_t;

typedef enum
{
    osOK = 0,
    osError = -1,
    osErrorParameter = -4,
    osErrorResource = -3
} osStatus_t;

osStatus_t osDelay(uint32_t ticks);
osStatus_t osTimerStart(TimerHandle_t timer, uint32_t ticks);
uint32_t osKernelGetTickCount(void);

#endif
