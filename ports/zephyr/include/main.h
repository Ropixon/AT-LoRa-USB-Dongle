#ifndef ROPIXON_ZEPHYR_MAIN_H
#define ROPIXON_ZEPHYR_MAIN_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/reboot.h>
#include <cmsis_core.h>
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "timers.h"
#include "cmsis_os.h"
#include "app_common.h"
#include "platform_gpio.h"
#include "Constrain.h"

typedef struct
{
    const struct device *dev;
} UART_HandleTypeDef;

typedef enum
{
    HAL_OK,
    HAL_ERROR,
    HAL_BUSY,
    HAL_TIMEOUT
} HAL_StatusTypeDef;

#define UNUSED(value) ((void)(value))
#define HAL_MAX_DELAY UINT32_MAX
#define DATA_EEPROM_BASE 0
#define LED_BLUE_GPIO_Port (&platform_led_blue)
#define LED_RED_GPIO_Port (&platform_led_red)
#define LED_BLUE_Pin 1
#define LED_RED_Pin 1

uint32_t HAL_GetUIDw0(void);
uint32_t HAL_GetUIDw1(void);
uint32_t HAL_GetUIDw2(void);
static inline uint32_t HAL_GetTick(void)
{
    return k_uptime_get_32();
}
static inline void HAL_Delay(uint32_t milliseconds)
{
    k_msleep(milliseconds);
}
void SP_FlushTx(uint32_t margin_ms);
#undef NVIC_SystemReset
#define NVIC_SystemReset platform_system_reset
static inline void platform_system_reset(void)
{
    /* Let the last reply (OK before a restart or baud change) leave the DMA ring. */
    SP_FlushTx(100);
    sys_reboot(SYS_REBOOT_COLD);
}
void Error_Handler(void);

#include "hw_config.h"
#endif
