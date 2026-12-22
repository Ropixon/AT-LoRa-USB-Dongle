#ifndef ROPIXON_ZEPHYR_HW_CONFIG_H
#define ROPIXON_ZEPHYR_HW_CONFIG_H

#include <zephyr/devicetree.h>
#include "platform_gpio.h"

#define HW_RF_BASE_FREQ DT_PROP(DT_NODELABEL(dongle_hw), rf_base_frequency)
#if HW_RF_BASE_FREQ < 900000000
#define HW_RF_FREQ_BAND "868 MHz"
#else
#define HW_RF_FREQ_BAND "915 MHz"
#endif
#define HW_USE_TCXO (DT_PROP(DT_NODELABEL(sx1262), tcxo_voltage) != 0)
#if HW_USE_TCXO
#define HW_RF_OSC_TYPE "TCXO"
#else
#define HW_RF_OSC_TYPE "XTAL"
#endif
#define HW_BOARD_VERSION_STRING "v2.0 nRF54L05"
/* Board rev 2 has no AUX pins wired: the AUX commands are not built at all. */
#define HW_HAS_AUX_PINS 0
/* Board rev 2 has no green heartbeat LED (only red and blue are fitted). */
#define HW_HAS_GREEN_LED 0
/* The SX1262 also runs GFSK: separate TX/RX modem selection and settings. */
#define HW_HAS_GFSK 1

#define HW_LED_AT_RX_ON() HAL_GPIO_WritePin(&platform_led_red, 1, GPIO_PIN_SET)
#define HW_LED_AT_RX_OFF() HAL_GPIO_WritePin(&platform_led_red, 1, GPIO_PIN_RESET)
#define HW_LED_RF_EVENT_ON() HAL_GPIO_WritePin(&platform_led_blue, 1, GPIO_PIN_SET)
#define HW_LED_RF_EVENT_OFF() HAL_GPIO_WritePin(&platform_led_blue, 1, GPIO_PIN_RESET)
/* Board rev 2 has no green heartbeat LED: blue blinks once the radio is up. */
#define HW_LED_STARTUP_BLINK() platform_startup_blink()
#define HW_LED_INIT() do \
{ \
    HW_LED_AT_RX_OFF(); \
    HW_LED_RF_EVENT_OFF(); \
} while (0)

#endif
