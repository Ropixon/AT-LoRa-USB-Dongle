#ifndef ROPIXON_ZEPHYR_TASK_H
#define ROPIXON_ZEPHYR_TASK_H

#include "FreeRTOS.h"

TickType_t xTaskGetTickCount(void);
void vTaskSuspendAll(void);
BaseType_t xTaskResumeAll(void);

#endif
