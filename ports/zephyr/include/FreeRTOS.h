#ifndef ROPIXON_ZEPHYR_FREERTOS_H
#define ROPIXON_ZEPHYR_FREERTOS_H

/* Only the API used by the shared application is adapted here. No FreeRTOS
 * kernel or CMSIS RTOS implementation is linked into the Zephyr target. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/__assert.h>

typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef unsigned int UBaseType_t;

#define pdFALSE 0
#define pdTRUE 1
#define pdFAIL pdFALSE
#define pdPASS pdTRUE
#define portMAX_DELAY UINT32_MAX
#define portTICK_PERIOD_MS 1U
#define pdMS_TO_TICKS(milliseconds) ((TickType_t)(milliseconds))
#define configTICK_RATE_HZ 1000U
#define configASSERT(condition) __ASSERT_NO_MSG(condition)

/* Zephyr performs the required reschedule when leaving the interrupt. */
#define portYIELD_FROM_ISR(woken) ((void)(woken))

static inline k_timeout_t app_rtos_timeout(TickType_t ticks)
{
    if (k_is_in_isr() || ticks == 0U)
    {
        return K_NO_WAIT;
    }
    return ticks == portMAX_DELAY ? K_FOREVER : K_MSEC(ticks);
}

void *pvPortMalloc(size_t size);
void vPortFree(void *memory);
void vPortEnterCritical(void);
void vPortExitCritical(void);
void app_rtos_init(void);

#endif
