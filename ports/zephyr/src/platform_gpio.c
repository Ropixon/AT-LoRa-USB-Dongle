/* SPDX-License-Identifier: Apache-2.0 */
/* Ropixon board GPIO, deferred radio interrupt and watchdog. */
#include "main.h"
#include "RF_Task.h"
#include "platform_gpio.h"

#include <errno.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/kernel.h>

#define DONGLE_NODE DT_NODELABEL(dongle_hw)
#define RADIO_NODE DT_NODELABEL(sx1262)

GPIO_TypeDef platform_led_blue = GPIO_DT_SPEC_GET(DT_NODELABEL(led_blue), gpios);
GPIO_TypeDef platform_led_green = GPIO_DT_SPEC_GET(DT_NODELABEL(led_green), gpios);
GPIO_TypeDef platform_led_red = GPIO_DT_SPEC_GET(DT_NODELABEL(led_red), gpios);
GPIO_TypeDef platform_radio_reset = GPIO_DT_SPEC_GET(DONGLE_NODE, reset_gpios);
GPIO_TypeDef platform_radio_busy = GPIO_DT_SPEC_GET(DONGLE_NODE, busy_gpios);
GPIO_TypeDef platform_radio_dio1 = GPIO_DT_SPEC_GET(DONGLE_NODE, dio1_gpios);
GPIO_TypeDef platform_radio_rf_sw = GPIO_DT_SPEC_GET(DONGLE_NODE, rf_sw_gpios);
GPIO_TypeDef platform_radio_nss = SPI_CS_GPIOS_DT_SPEC_GET(RADIO_NODE);
SPI_HandleTypeDef hspi1 = { .dev = DEVICE_DT_GET(DT_BUS(RADIO_NODE)) };

static struct gpio_callback radio_dio1_callback;
static bool gpio_initialized;

#if defined(CONFIG_WATCHDOG) && DT_NODE_HAS_STATUS(DT_ALIAS(watchdog0), okay)
static const struct device *const watchdog = DEVICE_DT_GET(DT_ALIAS(watchdog0));
static int watchdog_channel = -1;

int platform_watchdog_start(void)
{
    const struct wdt_timeout_cfg config =
    {
        .window = { .min = 0, .max = 2500 },
        .callback = NULL,
        .flags = WDT_FLAG_RESET_SOC,
    };

    if (!device_is_ready(watchdog))
    {
        return -ENODEV;
    }

    watchdog_channel = wdt_install_timeout(watchdog, &config);
    if (watchdog_channel < 0)
    {
        return watchdog_channel;
    }

    return wdt_setup(watchdog, WDT_OPT_PAUSE_HALTED_BY_DBG);
}
#else
int platform_watchdog_start(void)
{
    return 0;
}
#endif

static void radio_dio1_irq(const struct device *port, struct gpio_callback *callback,
                          gpio_port_pins_t pins)
{
    dataQueue_t message = { .cmd = CMD_RF_IRQ_FIRED, .ptr = NULL };

    ARG_UNUSED(port);
    ARG_UNUSED(callback);
    ARG_UNUSED(pins);

    /* Reading/clearing SX1262 status belongs to TaskRF, never the GPIO ISR. */
    RT_SendDataToRFTask(&message, 0);
}

#define STARTUP_BLINK_COUNT 3
#define STARTUP_BLINK_PERIOD_MS 150

static void startup_blink_handler(struct k_work *work)
{
    static uint8_t step;

    /* Even steps light the LED, odd steps turn it off again. */
    gpio_pin_set_dt(&platform_led_blue, (step % 2) == 0);
    step++;
    if (step < 2 * STARTUP_BLINK_COUNT)
    {
        k_work_schedule(k_work_delayable_from_work(work), K_MSEC(STARTUP_BLINK_PERIOD_MS));
    }
}

static K_WORK_DELAYABLE_DEFINE(startup_blink_work, startup_blink_handler);

void platform_startup_blink(void)
{
    /* Runs in the system work queue, so radio and AT start-up are not delayed. */
    k_work_schedule(&startup_blink_work, K_NO_WAIT);
}

int platform_init(void)
{
    static const struct
    {
        GPIO_TypeDef *gpio;
        gpio_flags_t flags;
    } pins[] =
    {
        { &platform_led_blue, GPIO_OUTPUT_INACTIVE },
        { &platform_led_green, GPIO_OUTPUT_INACTIVE },
        { &platform_led_red, GPIO_OUTPUT_INACTIVE },
        { &platform_radio_nss, GPIO_OUTPUT_INACTIVE },
        { &platform_radio_reset, GPIO_OUTPUT_INACTIVE },
        { &platform_radio_busy, GPIO_INPUT },
        { &platform_radio_dio1, GPIO_INPUT },
        /* Board RF_SW connects to DRF1262 pin 3 (SW). Keep it HIGH in RX/TX
         * as in the STM32 driver; the module's internal DIO2 selects the path.
         */
        { &platform_radio_rf_sw, GPIO_OUTPUT_ACTIVE },
    };
    int result;

    if (gpio_initialized)
    {
        return 0;
    }

    if (!device_is_ready(hspi1.dev))
    {
        return -ENODEV;
    }

    for (size_t i = 0; i < ARRAY_SIZE(pins); i++)
    {
        if (!gpio_is_ready_dt(pins[i].gpio))
        {
            return -ENODEV;
        }

        result = gpio_pin_configure_dt(pins[i].gpio, pins[i].flags);
        if (result != 0)
        {
            return result;
        }
    }

    result = gpio_pin_interrupt_configure_dt(&platform_radio_dio1, GPIO_INT_DISABLE);
    if (result != 0)
    {
        return result;
    }

    gpio_init_callback(&radio_dio1_callback, radio_dio1_irq,
                       BIT(platform_radio_dio1.pin));
    result = gpio_add_callback(platform_radio_dio1.port, &radio_dio1_callback);
    if (result != 0)
    {
        return result;
    }

    gpio_initialized = true;
    return 0;
}

int platform_radio_irq_enable(void)
{
    int result;

    if (!gpio_initialized)
    {
        return -ENODEV;
    }

    result = gpio_pin_interrupt_configure_dt(&platform_radio_dio1, GPIO_INT_DISABLE);
    if (result != 0)
    {
        return result;
    }

    return gpio_pin_interrupt_configure_dt(&platform_radio_dio1,
                                           GPIO_INT_EDGE_TO_ACTIVE);
}

void platform_watchdog_feed(void)
{
#if defined(CONFIG_WATCHDOG) && DT_NODE_HAS_STATUS(DT_ALIAS(watchdog0), okay)
    if (watchdog_channel >= 0)
    {
        (void)wdt_feed(watchdog, watchdog_channel);
    }
#endif
}

void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint32_t pin, GPIO_PinState state)
{
    ARG_UNUSED(pin);

    if (port != NULL)
    {
        (void)gpio_pin_set_dt(port, state == GPIO_PIN_SET);
    }
}

void HAL_GPIO_TogglePin(GPIO_TypeDef *port, uint32_t pin)
{
    ARG_UNUSED(pin);

    if (port != NULL)
    {
        (void)gpio_pin_toggle_dt(port);
    }
}

GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint32_t pin)
{
    ARG_UNUSED(pin);

    return (port != NULL && gpio_pin_get_dt(port) > 0) ? GPIO_PIN_SET : GPIO_PIN_RESET;
}
