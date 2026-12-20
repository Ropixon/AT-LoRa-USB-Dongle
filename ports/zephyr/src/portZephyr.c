/* Ropixon AT UART transport. DMA callbacks only collect bytes and wake the
 * serial worker: parser handlers may sleep, use NVS, or restart the system. */
#include "portZephyr.h"
#include "AT_cmd.h"
#include "NVMA.h"

#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/ring_buffer.h>

LOG_MODULE_REGISTER(at_serial, LOG_LEVEL_INF);

#define SP_DMA_BUFFER_SIZE 256
#define SP_RX_TIMEOUT_US 1000
#define SP_IDLE_TIMEOUT_MS 2

UART_HandleTypeDef huart1 =
{
    .dev = DEVICE_DT_GET(DT_CHOSEN(ropixon_at_uart))
};

K_MUTEX_DEFINE(tx_mutex);
K_SEM_DEFINE(rx_ready, 0, 1);
RING_BUF_DECLARE(rx_ring, 2048);

static uint8_t dma_buffers[2][SP_DMA_BUFFER_SIZE] __aligned(4);
static bool dma_buffer_owned[2];
static SP_Context_t *serial_context;
static atomic_t rx_error;
static atomic_t rx_disabled;
static bool transport_started;

static void SP_UartCallback(const struct device *dev, struct uart_event *event,
                            void *user_data)
{
    (void)user_data;

    switch (event->type)
    {
        case UART_RX_RDY:
        {
            const uint8_t *data = event->data.rx.buf + event->data.rx.offset;
            uint32_t length = event->data.rx.len;

            if (ring_buf_put(&rx_ring, data, length) != length)
            {
                atomic_set(&rx_error, 1);
            }
            k_sem_give(&rx_ready);
            break;
        }

        case UART_RX_BUF_REQUEST:
        {
            bool supplied = false;
            for (size_t i = 0; i < ARRAY_SIZE(dma_buffers); i++)
            {
                if (!dma_buffer_owned[i])
                {
                    dma_buffer_owned[i] = true;
                    if (uart_rx_buf_rsp(dev, dma_buffers[i], sizeof(dma_buffers[i])) != 0)
                    {
                        dma_buffer_owned[i] = false;
                        atomic_set(&rx_error, 1);
                        k_sem_give(&rx_ready);
                    }
                    else
                    {
                        supplied = true;
                    }
                    break;
                }
            }
            if (!supplied)
            {
                atomic_set(&rx_error, 1);
                k_sem_give(&rx_ready);
            }
            break;
        }

        case UART_RX_BUF_RELEASED:
            for (size_t i = 0; i < ARRAY_SIZE(dma_buffers); i++)
            {
                if (event->data.rx_buf.buf == dma_buffers[i])
                {
                    dma_buffer_owned[i] = false;
                }
            }
            break;

        case UART_RX_STOPPED:
            atomic_set(&rx_error, 1);
            k_sem_give(&rx_ready);
            break;

        case UART_RX_DISABLED:
            /* The transport never deliberately disables RX. Treat a gap
             * caused by exhausted buffers as a damaged command. */
            atomic_set(&rx_error, 1);
            atomic_set(&rx_disabled, 1);
            k_sem_give(&rx_ready);
            break;

        default:
            break;
    }
}

static int SP_StartReceive(void)
{
    /* UART_RX_DISABLED follows release of both DMA buffers. This is called
     * only at startup or by the worker after that event. */
    dma_buffer_owned[0] = true;
    dma_buffer_owned[1] = false;

    int result = uart_rx_enable(huart1.dev, dma_buffers[0], sizeof(dma_buffers[0]),
                                SP_RX_TIMEOUT_US);
    if (result != 0)
    {
        dma_buffer_owned[0] = false;
    }
    return result;
}

static void SP_ParseFrame(uint16_t length)
{
    if (length == 0)
    {
        return;
    }

    serial_context->rxStorage.raw_data[length] = '\0';
    /* Simple handlers formerly ran completely inside the UART ISR. Hold the
     * recursive mutex across all their writes so an RF event cannot split
     * IDENTIFY's prefix, UID and CRLF, or a help response. */
    k_mutex_lock(&tx_mutex, K_FOREVER);
    AT_HandleATCommand(length);
    k_mutex_unlock(&tx_mutex);
}

static void SP_SerialWorker(void *unused1, void *unused2, void *unused3)
{
    (void)unused1;
    (void)unused2;
    (void)unused3;
    uint16_t length = 0;
    bool discard = false;

    for (;;)
    {
        k_timeout_t timeout = (length != 0 || discard) ? K_MSEC(SP_IDLE_TIMEOUT_MS) : K_FOREVER;
        int result = k_sem_take(&rx_ready, timeout);

        if (result != 0)
        {
            /* Keep the legacy idle-delimited command support, including
             * terminals that omit CR/LF. CRLF commands are handled at once. */
            if (discard)
            {
                discard = false;
                AT_HandleUartError();
            }
            else
            {
                SP_ParseFrame(length);
            }
            length = 0;
            continue;
        }

        if (atomic_set(&rx_error, 0) != 0)
        {
            length = 0;
            discard = true;
        }

        if (atomic_set(&rx_disabled, 0) != 0)
        {
            int restart_result = SP_StartReceive();
            if (restart_result != 0)
            {
                LOG_ERR("Cannot restart AT UART RX: %d", restart_result);
                k_panic();
            }
        }

        uint8_t byte;
        while (ring_buf_get(&rx_ring, &byte, 1) == 1)
        {
            if (atomic_set(&rx_error, 0) != 0)
            {
                length = 0;
                discard = true;
            }

            if (byte == '\r' || byte == '\n')
            {
                if (discard)
                {
                    discard = false;
                    AT_HandleUartError();
                }
                else
                {
                    SP_ParseFrame(length);
                }
                length = 0;
            }
            else if (!discard)
            {
                if (length + 1U >= serial_context->rxStorage.size)
                {
                    length = 0;
                    discard = true;
                }
                else
                {
                    serial_context->rxStorage.raw_data[length++] = byte;
                }
            }
        }
    }
}

/* Below TaskMain and TaskRF: a parser reply cannot overtake the MainTask
 * processing of a previously forwarded command. */
K_THREAD_DEFINE(serial_worker, 2304, SP_SerialWorker, NULL, NULL, NULL, 6, 0, 0);

bool SP_PlatformInit(SP_Context_t *sp_ctx)
{
    if (sp_ctx == NULL || sp_ctx->phuart == NULL ||
        sp_ctx->rxStorage.raw_data == NULL || sp_ctx->rxStorage.size < 2)
    {
        return false;
    }
    if (transport_started)
    {
        return serial_context == sp_ctx;
    }
    if (!device_is_ready(sp_ctx->phuart->dev))
    {
        LOG_ERR("AT UART is not ready");
        k_panic();
    }

    struct uart_config config =
    {
        .parity = UART_CFG_PARITY_NONE,
        .stop_bits = UART_CFG_STOP_BITS_1,
        .data_bits = UART_CFG_DATA_BITS_8,
        .flow_ctrl = UART_CFG_FLOW_CTRL_NONE
    };
    NVMA_Get_UART_Baud(&config.baudrate);

    int result = uart_configure(sp_ctx->phuart->dev, &config);
    if (result == 0)
    {
        result = uart_callback_set(sp_ctx->phuart->dev, SP_UartCallback, NULL);
    }
    if (result != 0)
    {
        LOG_ERR("Cannot initialize AT UART: %d", result);
        k_panic();
    }

    serial_context = sp_ctx;
    memset(sp_ctx->rxStorage.raw_data, 0, sp_ctx->rxStorage.size);
    result = SP_StartReceive();
    if (result != 0)
    {
        LOG_ERR("Cannot start AT UART RX: %d", result);
        k_panic();
    }
    transport_started = true;
    return true;
}

HAL_StatusTypeDef SP_HandleUARTError(SP_Context_t *sp_ctx)
{
    if (sp_ctx == NULL || sp_ctx->phuart == NULL)
    {
        return HAL_ERROR;
    }
    return uart_err_check(sp_ctx->phuart->dev) == 0 ? HAL_OK : HAL_ERROR;
}

bool SP_RxComplete(SP_Context_t *sp_ctx, uint16_t size)
{
    (void)size;
    /* Continuous DMA receive does not need rearming after each command. */
    return transport_started && sp_ctx == serial_context;
}

void SP_SendString(const char *response)
{
    if (response == NULL)
    {
        return;
    }
    if (k_is_in_isr())
    {
        /* AT handlers must run in the worker or an application task. */
        k_panic();
    }

    k_mutex_lock(&tx_mutex, K_FOREVER);
    while (*response != '\0')
    {
        uart_poll_out(huart1.dev, (unsigned char)*response++);
    }
    k_mutex_unlock(&tx_mutex);
}
