#ifndef AT_TEST_MAIN_H
#define AT_TEST_MAIN_H

/* portZephyr.h includes its adjacent hardware main.h. Supply the platform
 * interface here and prevent that header from pulling in the Zephyr kernel. */
#define ROPIXON_ZEPHYR_MAIN_H

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct
{
    const void *dev;
} UART_HandleTypeDef;

typedef enum
{
    HAL_OK,
    HAL_ERROR,
    HAL_BUSY,
    HAL_TIMEOUT
} HAL_StatusTypeDef;

typedef void *osMessageQueueId_t;

#define UNUSED(value) ((void)(value))

void Error_Handler(void);
void osDelay(uint32_t milliseconds);
void NVIC_SystemReset(void);
uint32_t HAL_GetUIDw0(void);
uint32_t HAL_GetUIDw1(void);
uint32_t HAL_GetUIDw2(void);

#include "hw_config.h"
#endif
