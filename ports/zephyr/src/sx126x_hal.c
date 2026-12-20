/* SPDX-License-Identifier: Apache-2.0 */
/* Ropixon Zephyr transport for the shared Semtech SX126x driver. */
#include "sx126x_hal.h"
#include "platform_gpio.h"

#include <zephyr/drivers/spi.h>
#include <zephyr/kernel.h>

#define SX126X_BUSY_TIMEOUT_MS 100
#define SX126X_BUSY_SPIN_US 1000

/* No CPOL/CPHA flags: SPI mode 0, MSB first. Frequency and GPIO CS come
 * from the board's sx1262 node. One API call keeps NSS low for all buffers.
 */
static const struct spi_dt_spec radio_spi = SPI_DT_SPEC_GET(DT_NODELABEL(sx1262),
    SPI_OP_MODE_MASTER | SPI_WORD_SET(8) | SPI_TRANSFER_MSB, 0);
static bool radio_sleeping = true;

static sx126x_hal_status_t wait_on_busy(void)
{
    const int64_t start_ms = k_uptime_get();
    const uint32_t start_cycles = k_cycle_get_32();

    for (;;)
    {
        int busy = gpio_pin_get_dt(&platform_radio_busy);

        if (busy < 0)
        {
            return SX126X_HAL_STATUS_ERROR;
        }
        if (busy == 0)
        {
            return SX126X_HAL_STATUS_OK;
        }
        if (k_uptime_get() - start_ms > SX126X_BUSY_TIMEOUT_MS)
        {
            return SX126X_HAL_STATUS_ERROR;
        }

        if (k_cyc_to_us_floor32(k_cycle_get_32() - start_cycles) >= SX126X_BUSY_SPIN_US)
        {
            k_msleep(1);
        }
        else
        {
            k_busy_wait(1);
        }
    }
}

static sx126x_hal_status_t check_device_ready(void)
{
    sx126x_hal_status_t status;

    if (!spi_is_ready_dt(&radio_spi) || k_is_in_isr())
    {
        return SX126X_HAL_STATUS_ERROR;
    }

    if (!radio_sleeping)
    {
        return wait_on_busy();
    }

    /* SX1262 wakes on the falling edge of NSS; allow its oscillator to start
     * before sampling BUSY. gpio_pin_set_dt uses CS's active-low polarity.
     */
    if (gpio_pin_set_dt(&platform_radio_nss, 1) != 0)
    {
        return SX126X_HAL_STATUS_ERROR;
    }
    k_busy_wait(200);
    status = wait_on_busy();
    if (gpio_pin_set_dt(&platform_radio_nss, 0) != 0)
    {
        status = SX126X_HAL_STATUS_ERROR;
    }

    if (status == SX126X_HAL_STATUS_OK)
    {
        radio_sleeping = false;
    }
    return status;
}

sx126x_hal_status_t sx126x_hal_write(const void *context, const uint8_t *command,
                                    uint16_t command_length, const uint8_t *data,
                                    uint16_t data_length)
{
    const struct spi_buf buffers[] =
    {
        { .buf = (void *)command, .len = command_length },
        { .buf = (void *)data, .len = data_length },
    };
    const struct spi_buf_set transmit =
    {
        .buffers = buffers,
        .count = ARRAY_SIZE(buffers),
    };

    ARG_UNUSED(context);

    if (command == NULL || command_length == 0 || (data_length > 0 && data == NULL))
    {
        return SX126X_HAL_STATUS_ERROR;
    }
    if (check_device_ready() != SX126X_HAL_STATUS_OK)
    {
        return SX126X_HAL_STATUS_ERROR;
    }
    if (spi_write_dt(&radio_spi, &transmit) != 0)
    {
        return SX126X_HAL_STATUS_ERROR;
    }

    if (command[0] == SX126X_SET_SLEEP)
    {
        radio_sleeping = true;
        /* SX1262 must finish saving its context before NSS is asserted again. */
        k_busy_wait(500);
        return SX126X_HAL_STATUS_OK;
    }

    return wait_on_busy();
}

sx126x_hal_status_t sx126x_hal_read(const void *context, const uint8_t *command,
                                   uint16_t command_length, uint8_t *data,
                                   uint16_t data_length)
{
    const struct spi_buf tx_buffers[] =
    {
        { .buf = (void *)command, .len = command_length },
        { .buf = NULL, .len = data_length },
    };
    const struct spi_buf rx_buffers[] =
    {
        { .buf = NULL, .len = command_length },
        { .buf = data, .len = data_length },
    };
    const struct spi_buf_set transmit =
    {
        .buffers = tx_buffers,
        .count = ARRAY_SIZE(tx_buffers),
    };
    const struct spi_buf_set receive =
    {
        .buffers = rx_buffers,
        .count = ARRAY_SIZE(rx_buffers),
    };

    ARG_UNUSED(context);

    if (command == NULL || command_length == 0 || (data_length > 0 && data == NULL))
    {
        return SX126X_HAL_STATUS_ERROR;
    }
    if (check_device_ready() != SX126X_HAL_STATUS_OK)
    {
        return SX126X_HAL_STATUS_ERROR;
    }

    return spi_transceive_dt(&radio_spi, &transmit, &receive) == 0 ?
        SX126X_HAL_STATUS_OK : SX126X_HAL_STATUS_ERROR;
}

sx126x_hal_status_t sx126x_hal_reset(const void *context)
{
    ARG_UNUSED(context);

    if (k_is_in_isr() || gpio_pin_set_dt(&platform_radio_nss, 0) != 0 ||
        gpio_pin_set_dt(&platform_radio_reset, 0) != 0)
    {
        return SX126X_HAL_STATUS_ERROR;
    }
    k_msleep(5);
    if (gpio_pin_set_dt(&platform_radio_reset, 1) != 0)
    {
        return SX126X_HAL_STATUS_ERROR;
    }
    k_msleep(5);
    if (gpio_pin_set_dt(&platform_radio_reset, 0) != 0)
    {
        return SX126X_HAL_STATUS_ERROR;
    }
    k_msleep(5);
    radio_sleeping = false;

    return wait_on_busy();
}

sx126x_hal_status_t sx126x_hal_wakeup(const void *context)
{
    ARG_UNUSED(context);

    return check_device_ready();
}
