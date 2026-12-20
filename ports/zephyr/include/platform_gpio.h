/* SPDX-License-Identifier: Apache-2.0 */
/* Ropixon board GPIO adapter for the shared application interfaces. */
#ifndef PLATFORM_GPIO_H
#define PLATFORM_GPIO_H

#include <stdint.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>

/* Each legacy port points to one complete Devicetree GPIO specification.
 * Its legacy pin mask is unused; polarity comes from Devicetree.
 */
typedef const struct gpio_dt_spec GPIO_TypeDef;

typedef struct
{
    const struct device *dev;
} SPI_HandleTypeDef;

typedef enum
{
    GPIO_PIN_RESET = 0,
    GPIO_PIN_SET = 1,
} GPIO_PinState;

extern GPIO_TypeDef platform_led_blue;
extern GPIO_TypeDef platform_led_green;
extern GPIO_TypeDef platform_led_red;

void platform_startup_blink(void);
extern GPIO_TypeDef platform_radio_reset;
extern GPIO_TypeDef platform_radio_busy;
extern GPIO_TypeDef platform_radio_dio1;
extern GPIO_TypeDef platform_radio_nss;
extern GPIO_TypeDef platform_radio_rf_sw;
extern SPI_HandleTypeDef hspi1;

int platform_init(void);
int platform_radio_irq_enable(void);
int platform_watchdog_start(void);
void platform_watchdog_feed(void);

void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint32_t pin, GPIO_PinState state);
void HAL_GPIO_TogglePin(GPIO_TypeDef *port, uint32_t pin);
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint32_t pin);

#endif
