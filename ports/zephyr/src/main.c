#include "main.h"
#include "Main_task.h"
#include "RF_Task.h"
#include "NVMA.h"

#define LOG_LEVEL LOG_LEVEL_INFO
#include "Log.h"

#include <errno.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/sys/byteorder.h>

K_MSGQ_DEFINE(queueRadio, sizeof(dataQueue_t), 16, 4);
K_MSGQ_DEFINE(queueMain, sizeof(dataQueue_t), 16, 4);
osMessageQueueId_t queueRadioHandle = &queueRadio;
osMessageQueueId_t queueMainHandle = &queueMain;

K_THREAD_STACK_DEFINE(TaskCoreBuffer, 6144);
K_THREAD_STACK_DEFINE(TaskRFBuffer, 6144);
static struct k_thread TaskCoreControlBlock;
static struct k_thread TaskRFControlBlock;
osThreadId_t TaskMainHandle;
osThreadId_t TaskRFHandle;
static uint32_t device_uid[2];

static int cache_device_id(void)
{
    uint8_t bytes[8];
    ssize_t length = hwinfo_get_device_id(bytes, sizeof(bytes));
    if (length < 0)
    {
        return (int)length;
    }
    if ((size_t)length != sizeof(bytes))
    {
        return -EIO;
    }
    /* hwinfo returns the Nordic device ID in network byte order. */
    device_uid[0] = sys_get_be32(&bytes[4]);
    device_uid[1] = sys_get_be32(&bytes[0]);
    return 0;
}

uint32_t HAL_GetUIDw0(void)
{
    return device_uid[0];
}

uint32_t HAL_GetUIDw1(void)
{
    return device_uid[1];
}

uint32_t HAL_GetUIDw2(void)
{
    /* Retain the host's 24-hex-digit UID field for the 64-bit Nordic ID. */
    return 0;
}

void StartTaskCore(void *argument)
{
    ARG_UNUSED(argument);
    main_task();
}

void StartTaskRF(void *argument)
{
    ARG_UNUSED(argument);
    radio_task();
}

static void main_entry(void *argument, void *unused1, void *unused2)
{
    ARG_UNUSED(unused1);
    ARG_UNUSED(unused2);
    StartTaskCore(argument);
}

static void rf_entry(void *argument, void *unused1, void *unused2)
{
    ARG_UNUSED(unused1);
    ARG_UNUSED(unused2);
    StartTaskRF(argument);
}

void Error_Handler(void)
{
    k_panic();
}

int main(void)
{
    int result = platform_init();
    if (result != 0)
    {
        printk("Platform initialization failed: %d\n", result);
        return result;
    }
    LOG_Initialise();
    result = cache_device_id();
    if (result != 0)
    {
        printk("Device ID read failed: %d\n", result);
        return result;
    }

    /* Complete persistence initialization before either task accesses settings.
     * The shared MainTask repeats these idempotent calls before opening AT.
     * An unreadable record does not stop the start: AT stays available on
     * defaults (read-only) so the host can see it and run AT+FACTORY_RST. */
    NVMA_Init();
    (void)NVMA_InitDefaults();
    if (NVMA_IsReadOnly())
    {
        printk("Stored configuration unreadable, running read-only on defaults\n");
    }
    app_rtos_init();

    TaskMainHandle = k_thread_create(&TaskCoreControlBlock, TaskCoreBuffer,
                                    K_THREAD_STACK_SIZEOF(TaskCoreBuffer), main_entry,
                                    NULL, NULL, NULL, 5, 0, K_FOREVER);
    TaskRFHandle = k_thread_create(&TaskRFControlBlock, TaskRFBuffer,
                                  K_THREAD_STACK_SIZEOF(TaskRFBuffer), rf_entry,
                                  NULL, NULL, NULL, 5, 0, K_FOREVER);
    k_thread_name_set(TaskMainHandle, "TaskMain");
    k_thread_name_set(TaskRFHandle, "TaskRF");
    result = platform_watchdog_start();
    if (result != 0)
    {
        printk("Watchdog initialization failed: %d\n", result);
        return result;
    }
    k_thread_start(TaskMainHandle);
    k_thread_start(TaskRFHandle);
    return 0;
}
