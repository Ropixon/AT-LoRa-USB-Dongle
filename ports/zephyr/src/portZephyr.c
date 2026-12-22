/* Ropixon AT UART transport. DMA callbacks only collect bytes and wake the
 * serial worker: parser handlers may sleep, use NVS, or restart the system.
 * Responses go through a RAM ring sent by asynchronous DMA, so a slow line
 * delays the output, not the task that writes it. */
#include "portZephyr.h"
#include "AT_cmd.h"
#include "NVMA.h"
#include "platform_gpio.h"

#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/ring_buffer.h>

LOG_MODULE_REGISTER(at_serial, LOG_LEVEL_INF);

#define SP_DMA_BUFFER_SIZE 256
#define SP_RX_TIMEOUT_US 1000
#define SP_IDLE_TIMEOUT_MS 2
#define SP_BITS_PER_CHAR 10
#define SP_TX_RING_SIZE 4096
/* One DMA transfer at most: ring space frees in steps of about 0.27 s even at
 * 9600 baud, so a waiting reply is not stuck behind a 4 s transfer. */
#define SP_TX_DMA_CHUNK 256
/* Longest time one response may wait for the mutex and ring space before it
 * is dropped. Keeps MainTask well inside the 2.5 s watchdog. */
#define SP_TX_WAIT_MS 1000

UART_HandleTypeDef huart1 =
{
    .dev = DEVICE_DT_GET(DT_CHOSEN(ropixon_at_uart))
};

K_MUTEX_DEFINE(tx_mutex);
K_SEM_DEFINE(rx_ready, 0, 1);
K_SEM_DEFINE(tx_space, 0, 1);
RING_BUF_DECLARE(rx_ring, 2048);
RING_BUF_DECLARE(tx_ring, SP_TX_RING_SIZE);

static uint8_t dma_buffers[2][SP_DMA_BUFFER_SIZE] __aligned(4);
static bool dma_buffer_owned[2];
static SP_Context_t *serial_context;
static atomic_t rx_disabled;
static atomic_t rx_last_event_full;
static bool transport_started;
static uint32_t line_baudrate;

/* Receive errors are tied to their position in the byte stream, so complete
 * lines received before the loss are still executed. Each entry is a range of
 * stream positions; when the queue is full the last range grows to the newest
 * error, so everything in between is dropped rather than executed. */
#define SP_RX_ERROR_QUEUE 8

typedef struct
{
    uint32_t start;     // first position after the lost bytes
    uint32_t end;       // newest error merged into this entry
} sp_rx_error_t;

static struct k_spinlock rx_lock;
static uint32_t rx_bytes_written;
static uint32_t rx_bytes_consumed;
static sp_rx_error_t rx_errors[SP_RX_ERROR_QUEUE];
static uint8_t rx_error_head;
static uint8_t rx_error_count;

static bool rx_stopping;     // UART_RX_STOPPED seen, data until RX_DISABLED is suspect

static struct k_spinlock tx_lock;
static bool tx_busy;
static uint32_t tx_in_flight;   // bytes of the running DMA transfer (claimed, not in ring size)
static uint32_t tx_dropped;

/* A reply built from several writes (IDENTIFY, HELP, KEY:value lists) is
 * collected here and queued in one piece, so it is sent whole or not at all.
 * Only the thread holding tx_mutex fills it. */
static char reply_buf[SP_TX_RING_SIZE];
static uint32_t reply_len;
static k_tid_t reply_owner;
static uint8_t reply_depth;

static void SP_RecordRxErrorLocked(void)
{
    if (rx_error_count == SP_RX_ERROR_QUEUE)
    {
        uint8_t last = (uint8_t)((rx_error_head + rx_error_count - 1U) % SP_RX_ERROR_QUEUE);
        rx_errors[last].end = rx_bytes_written;
        return;
    }

    uint8_t tail = (uint8_t)((rx_error_head + rx_error_count) % SP_RX_ERROR_QUEUE);
    rx_errors[tail].start = rx_bytes_written;
    rx_errors[tail].end = rx_bytes_written;
    rx_error_count++;
}

static void SP_RecordRxError(void)
{
    k_spinlock_key_t key = k_spin_lock(&rx_lock);
    SP_RecordRxErrorLocked();
    k_spin_unlock(&rx_lock, key);
}

typedef enum
{
    SP_RX_NONE,         // no byte and no error at the current position
    SP_RX_BYTE,         // *byte is valid
    SP_RX_ERROR         // bytes were lost here; drop until *dropUntil, then to CR/LF
} sp_rx_item_t;

/* Worker: the next item of the stream. The error check and the byte read run
 * in one critical section, so an error recorded in between cannot be missed. */
static sp_rx_item_t SP_RxNext(uint8_t *byte, uint32_t *dropUntil)
{
    sp_rx_item_t item = SP_RX_NONE;
    k_spinlock_key_t key = k_spin_lock(&rx_lock);

    if (rx_error_count != 0 && rx_errors[rx_error_head].start == rx_bytes_consumed)
    {
        *dropUntil = rx_errors[rx_error_head].end;
        rx_error_head = (uint8_t)((rx_error_head + 1U) % SP_RX_ERROR_QUEUE);
        rx_error_count--;
        item = SP_RX_ERROR;
    }
    else if (ring_buf_get(&rx_ring, byte, 1) == 1)
    {
        rx_bytes_consumed++;
        item = SP_RX_BYTE;
    }
    k_spin_unlock(&rx_lock, key);
    return item;
}

/* Start the next DMA transfer from the TX ring unless one is running. A
 * transfer that cannot start is dropped and the next part is tried, so the
 * ring never stays full without a transfer that would empty it. */
static void SP_TxKick(void)
{
    for (;;)
    {
        uint8_t *data;
        k_spinlock_key_t key = k_spin_lock(&tx_lock);

        if (tx_busy)
        {
            k_spin_unlock(&tx_lock, key);
            return;
        }

        uint32_t length = ring_buf_get_claim(&tx_ring, &data, SP_TX_DMA_CHUNK);
        if (length == 0)
        {
            k_spin_unlock(&tx_lock, key);
            return;
        }
        tx_busy = true;
        tx_in_flight = length;
        k_spin_unlock(&tx_lock, key);

        if (uart_tx(huart1.dev, data, length, SYS_FOREVER_US) == 0)
        {
            return;
        }

        key = k_spin_lock(&tx_lock);
        ring_buf_get_finish(&tx_ring, length);
        tx_busy = false;
        tx_in_flight = 0;
        tx_dropped += length;
        k_spin_unlock(&tx_lock, key);
        k_sem_give(&tx_space);
    }
}

static void SP_TxFinished(size_t length)
{
    k_spinlock_key_t key = k_spin_lock(&tx_lock);
    ring_buf_get_finish(&tx_ring, length);
    tx_busy = false;
    tx_in_flight = 0;
    k_spin_unlock(&tx_lock, key);

    k_sem_give(&tx_space);
    SP_TxKick();
}

static void SP_UartCallback(const struct device *dev, struct uart_event *event,
                            void *user_data)
{
    (void)user_data;

    switch (event->type)
    {
        case UART_TX_DONE:
        case UART_TX_ABORTED:
            /* The ring keeps the bytes valid until the transfer ends. */
            SP_TxFinished(event->data.tx.len);
            break;

        case UART_RX_RDY:
        {
            const uint8_t *data = event->data.rx.buf + event->data.rx.offset;
            uint32_t length = event->data.rx.len;

            /* A full DMA buffer does not mean the line went quiet. */
            atomic_set(&rx_last_event_full,
                       (event->data.rx.offset + length) >= SP_DMA_BUFFER_SIZE);

            k_spinlock_key_t key = k_spin_lock(&rx_lock);
            /* After UART_RX_STOPPED the driver still reports what it had
             * received; a framing error or overrun may lie inside it, so it is
             * dropped. The loss was recorded at UART_RX_STOPPED. */
            uint32_t stored = rx_stopping ? 0 : ring_buf_put(&rx_ring, data, length);
            rx_bytes_written += stored;
            if (stored != length && !rx_stopping)
            {
                SP_RecordRxErrorLocked();
            }
            k_spin_unlock(&rx_lock, key);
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
                SP_RecordRxError();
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
        {
            /* Line error: the line in progress is damaged from here on. */
            k_spinlock_key_t key = k_spin_lock(&rx_lock);
            SP_RecordRxErrorLocked();
            rx_stopping = true;
            k_spin_unlock(&rx_lock, key);
            k_sem_give(&rx_ready);
            break;
        }

        case UART_RX_DISABLED:
        {
            /* The transport never deliberately disables RX. Treat a gap
             * caused by exhausted buffers as a damaged command. */
            k_spinlock_key_t key = k_spin_lock(&rx_lock);
            rx_stopping = false;
            SP_RecordRxErrorLocked();
            k_spin_unlock(&rx_lock, key);
            atomic_set(&rx_disabled, 1);
            k_sem_give(&rx_ready);
            break;
        }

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
    /* One reply in one piece: an RF event cannot split IDENTIFY's prefix,
     * UID and CRLF, or a help response, and a full ring cannot cut it. */
    bool reply = SP_ReplyBegin();
    AT_HandleATCommand(length);
    if (reply)
    {
        SP_ReplyEnd();
    }
}

/* Quiet line that ends a command without CR/LF: a few character times. */
static k_timeout_t SP_IdleTimeout(void)
{
    uint32_t char_ms = DIV_ROUND_UP(3U * SP_BITS_PER_CHAR * 1000U, line_baudrate);
    uint32_t idle_ms = SP_IDLE_TIMEOUT_MS + char_ms;

    if (atomic_get(&rx_last_event_full))
    {
        /* The next bytes fill the other DMA buffer and are reported only when
         * it is full or the line goes quiet; wait for that report. */
        idle_ms += DIV_ROUND_UP(SP_DMA_BUFFER_SIZE * SP_BITS_PER_CHAR * 1000U, line_baudrate);
    }
    return K_MSEC(idle_ms);
}

static void SP_SerialWorker(void *unused1, void *unused2, void *unused3)
{
    (void)unused1;
    (void)unused2;
    (void)unused3;
    uint16_t length = 0;
    bool discard = false;
    uint32_t dropUntil = 0;

    for (;;)
    {
        k_timeout_t timeout = (length != 0 || discard) ? SP_IdleTimeout() : K_FOREVER;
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
        for (;;)
        {
            /* Lines completed before the lost bytes are still executed; the
             * damaged line is dropped up to its CR/LF, never run in part. */
            uint32_t errorEnd;
            sp_rx_item_t item = SP_RxNext(&byte, &errorEnd);
            if (item == SP_RX_NONE)
            {
                break;
            }
            if (item == SP_RX_ERROR)
            {
                length = 0;
                discard = true;
                dropUntil = errorEnd;
                continue;
            }

            if (byte == '\r' || byte == '\n')
            {
                /* Merged errors: every line up to the newest loss is damaged. */
                if (discard && (int32_t)(rx_bytes_consumed - dropUntil) <= 0)
                {
                    continue;
                }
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
    line_baudrate = config.baudrate;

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

/* Queue data in one piece, waiting for ring space until the deadline. Longer
 * data than the ring (none exists today) is queued in parts. */
static bool SP_EnqueueWhole(const uint8_t *data, uint32_t remaining, int64_t deadline)
{
    while (remaining != 0)
    {
        uint32_t part = MIN(remaining, (uint32_t)SP_TX_RING_SIZE);
        bool queued = false;

        for (;;)
        {
            k_spinlock_key_t key = k_spin_lock(&tx_lock);
            if (ring_buf_space_get(&tx_ring) >= part)
            {
                ring_buf_put(&tx_ring, data, part);
                queued = true;
            }
            k_spin_unlock(&tx_lock, key);

            if (queued)
            {
                break;
            }
            SP_TxKick();
            int64_t wait_ms = deadline - k_uptime_get();
            if (wait_ms <= 0 || k_sem_take(&tx_space, K_MSEC(wait_ms)) != 0)
            {
                tx_dropped += remaining;
                LOG_WRN("AT output dropped: %u B (total %u)", remaining, tx_dropped);
                return false;
            }
        }
        data += part;
        remaining -= part;
        SP_TxKick();
    }
    return true;
}

static void SP_ReplyCommit(void)
{
    if (reply_len != 0)
    {
        SP_EnqueueWhole((const uint8_t *)reply_buf, reply_len, k_uptime_get() + SP_TX_WAIT_MS);
        reply_len = 0;
    }
}

bool SP_ReplyBegin(void)
{
    if (!transport_started || k_mutex_lock(&tx_mutex, K_MSEC(SP_TX_WAIT_MS)) != 0)
    {
        return false;   // writes then go to the ring one by one
    }
    if (reply_depth++ == 0)
    {
        reply_owner = k_current_get();
        reply_len = 0;
    }
    return true;
}

void SP_ReplyEnd(void)
{
    if (--reply_depth == 0)
    {
        SP_ReplyCommit();
        reply_owner = NULL;
    }
    k_mutex_unlock(&tx_mutex);
}

void SP_SendString(const char *response)
{
    if (response == NULL || *response == '\0')
    {
        return;
    }
    if (k_is_in_isr())
    {
        /* AT handlers must run in the worker or an application task. */
        k_panic();
    }

    const uint8_t *data = (const uint8_t *)response;
    uint32_t remaining = strlen(response);

    if (reply_owner == k_current_get())
    {
        /* Part of a reply being assembled by this thread (it holds tx_mutex). */
        if (reply_len + remaining > sizeof(reply_buf))
        {
            SP_ReplyCommit();
        }
        if (remaining > sizeof(reply_buf))
        {
            SP_EnqueueWhole(data, remaining, k_uptime_get() + SP_TX_WAIT_MS);
            return;
        }
        memcpy(&reply_buf[reply_len], data, remaining);
        reply_len += remaining;
        return;
    }

    int64_t deadline = k_uptime_get() + SP_TX_WAIT_MS;
    if (k_mutex_lock(&tx_mutex, K_MSEC(SP_TX_WAIT_MS)) != 0)
    {
        tx_dropped += remaining;
        LOG_WRN("AT output dropped: %u B (total %u)", remaining, tx_dropped);
        return;
    }

    if (!transport_started)
    {
        /* Before the DMA transport starts, write directly. */
        while (remaining-- != 0)
        {
            uart_poll_out(huart1.dev, *data++);
        }
    }
    else
    {
        SP_EnqueueWhole(data, remaining, deadline);
    }
    k_mutex_unlock(&tx_mutex);
}

/* Wait until queued replies are on the line, e.g. OK before a restart. The
 * limit follows the queued amount, including the running DMA transfer, at the
 * current baud rate (4 KiB take about 4.3 s at 9600 baud). The watchdog is fed
 * meanwhile because a restart follows. */
void SP_FlushTx(uint32_t margin_ms)
{
    if (reply_owner == k_current_get())
    {
        SP_ReplyCommit();   // the restarting handler's own reply, e.g. OK
    }

    k_spinlock_key_t key = k_spin_lock(&tx_lock);
    uint32_t pending = ring_buf_size_get(&tx_ring) + tx_in_flight;
    k_spin_unlock(&tx_lock, key);

    uint32_t baud = (line_baudrate != 0) ? line_baudrate : 9600U;
    int64_t deadline = k_uptime_get() + margin_ms +
                       DIV_ROUND_UP((uint64_t)pending * SP_BITS_PER_CHAR * 1000U, baud);

    while (k_uptime_get() < deadline)
    {
        key = k_spin_lock(&tx_lock);
        bool idle = !tx_busy && ring_buf_is_empty(&tx_ring);
        k_spin_unlock(&tx_lock, key);
        if (idle)
        {
            return;
        }
        platform_watchdog_feed();
        k_msleep(1);
    }
}
