#ifndef ROPIXON_ZEPHYR_QUEUE_H
#define ROPIXON_ZEPHYR_QUEUE_H

#include "FreeRTOS.h"

typedef struct k_msgq *QueueHandle_t;

BaseType_t xQueueSend(QueueHandle_t queue, const void *item, TickType_t timeout);
BaseType_t xQueueReceive(QueueHandle_t queue, void *item, TickType_t timeout);
BaseType_t xQueueSendFromISR(QueueHandle_t queue, const void *item, BaseType_t *woken);

#endif
