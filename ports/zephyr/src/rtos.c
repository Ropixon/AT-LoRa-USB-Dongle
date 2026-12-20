#include "FreeRTOS.h"
#include "cmsis_os.h"
#include "queue.h"
#include "semphr.h"
#include "task.h"
#include "timers.h"

#include <string.h>

enum timer_command_type
{
    TIMER_START,
    TIMER_STOP,
    TIMER_CHANGE_PERIOD
};

struct timer_command
{
    TimerHandle_t timer;
    enum timer_command_type type;
    TickType_t period;
    int64_t issued_at;
};

/* Match the original FreeRTOS timer command queue capacity. Commands and all
 * timer callbacks run on one thread; callbacks may block on task queues and
 * must never execute from a Zephyr timer interrupt. */
K_MSGQ_DEFINE(timer_commands, sizeof(struct timer_command), 20, 4);
K_THREAD_STACK_DEFINE(timer_stack, 3072);
static struct k_thread timer_thread;
static sys_slist_t timers = SYS_SLIST_STATIC_INIT(&timers);
static struct k_spinlock timer_lock;
static uint64_t timer_order;
static unsigned int critical_depth;
static unsigned int critical_key;

void *pvPortMalloc(size_t size)
{
    return k_malloc(size);
}

void vPortFree(void *memory)
{
    k_free(memory);
}

void vPortEnterCritical(void)
{
    unsigned int key = irq_lock();
    if (critical_depth++ == 0U)
    {
        critical_key = key;
    }
}

void vPortExitCritical(void)
{
    __ASSERT_NO_MSG(critical_depth != 0U);
    if (--critical_depth == 0U)
    {
        irq_unlock(critical_key);
    }
}

TickType_t xTaskGetTickCount(void)
{
    return k_uptime_get_32();
}

void vTaskSuspendAll(void)
{
    k_sched_lock();
}

BaseType_t xTaskResumeAll(void)
{
    k_sched_unlock();
    return pdFALSE;
}

BaseType_t xQueueSend(QueueHandle_t queue, const void *item, TickType_t timeout)
{
    return k_msgq_put(queue, item, app_rtos_timeout(timeout)) == 0 ? pdTRUE : pdFALSE;
}

BaseType_t xQueueReceive(QueueHandle_t queue, void *item, TickType_t timeout)
{
    return k_msgq_get(queue, item, app_rtos_timeout(timeout)) == 0 ? pdTRUE : pdFALSE;
}

BaseType_t xQueueSendFromISR(QueueHandle_t queue, const void *item, BaseType_t *woken)
{
    if (woken != NULL)
    {
        *woken = pdFALSE;
    }
    return xQueueSend(queue, item, 0);
}

SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *storage)
{
    if (storage == NULL)
    {
        return NULL;
    }
    storage->is_mutex = false;
    k_sem_init(&storage->object.binary, 0, 1);
    return storage;
}

SemaphoreHandle_t xSemaphoreCreateBinary(void)
{
    return xSemaphoreCreateBinaryStatic(k_malloc(sizeof(StaticSemaphore_t)));
}

SemaphoreHandle_t xSemaphoreCreateRecursiveMutexStatic(StaticSemaphore_t *storage)
{
    if (storage == NULL)
    {
        return NULL;
    }
    storage->is_mutex = true;
    k_mutex_init(&storage->object.mutex);
    return storage;
}

SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    return xSemaphoreCreateRecursiveMutexStatic(k_malloc(sizeof(StaticSemaphore_t)));
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t timeout)
{
    if (semaphore == NULL)
    {
        return pdFALSE;
    }
    int result;
    if (semaphore->is_mutex)
    {
        if (k_is_in_isr())
        {
            return pdFALSE;
        }
        result = k_mutex_lock(&semaphore->object.mutex, app_rtos_timeout(timeout));
    }
    else
    {
        result = k_sem_take(&semaphore->object.binary, app_rtos_timeout(timeout));
    }
    return result == 0 ? pdTRUE : pdFALSE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore)
{
    if (semaphore == NULL)
    {
        return pdFALSE;
    }
    if (semaphore->is_mutex)
    {
        if (k_is_in_isr())
        {
            return pdFALSE;
        }
        return k_mutex_unlock(&semaphore->object.mutex) == 0 ? pdTRUE : pdFALSE;
    }
    k_sem_give(&semaphore->object.binary);
    return pdTRUE;
}

BaseType_t xSemaphoreTakeFromISR(SemaphoreHandle_t semaphore, BaseType_t *woken)
{
    if (woken != NULL)
    {
        *woken = pdFALSE;
    }
    return xSemaphoreTake(semaphore, 0);
}

BaseType_t xSemaphoreGiveFromISR(SemaphoreHandle_t semaphore, BaseType_t *woken)
{
    if (woken != NULL)
    {
        *woken = pdFALSE;
    }
    return xSemaphoreGive(semaphore);
}

TimerHandle_t xTimerCreateStatic(const char *name, TickType_t period,
                                BaseType_t auto_reload, void *id,
                                TimerCallbackFunction_t callback,
                                StaticTimer_t *storage)
{
    ARG_UNUSED(name);
    if (storage == NULL || period == 0U || callback == NULL)
    {
        return NULL;
    }
    memset(storage, 0, sizeof(*storage));
    storage->period = period;
    storage->auto_reload = auto_reload != pdFALSE;
    storage->id = id;
    storage->callback = callback;
    k_spinlock_key_t key = k_spin_lock(&timer_lock);
    sys_slist_append(&timers, &storage->node);
    k_spin_unlock(&timer_lock, key);
    return storage;
}

TimerHandle_t xTimerCreate(const char *name, TickType_t period,
                          BaseType_t auto_reload, void *id,
                          TimerCallbackFunction_t callback)
{
    StaticTimer_t *storage = k_malloc(sizeof(*storage));
    TimerHandle_t timer = xTimerCreateStatic(name, period, auto_reload, id, callback, storage);
    if (timer == NULL)
    {
        k_free(storage);
    }
    return timer;
}

static BaseType_t timer_submit(TimerHandle_t timer, enum timer_command_type type,
                              TickType_t period, TickType_t timeout)
{
    if (timer == NULL || (type == TIMER_CHANGE_PERIOD && period == 0U))
    {
        return pdFALSE;
    }
    struct timer_command command =
    {
        .timer = timer,
        .type = type,
        .period = period,
        .issued_at = k_uptime_get()
    };
    /* A callback cannot wait for this same thread to drain its own queue. */
    if (k_current_get() == &timer_thread)
    {
        timeout = 0;
    }
    return k_msgq_put(&timer_commands, &command, app_rtos_timeout(timeout)) == 0 ? pdTRUE : pdFALSE;
}

BaseType_t xTimerStart(TimerHandle_t timer, TickType_t timeout)
{
    return timer_submit(timer, TIMER_START, 0, timeout);
}

BaseType_t xTimerStop(TimerHandle_t timer, TickType_t timeout)
{
    return timer_submit(timer, TIMER_STOP, 0, timeout);
}

BaseType_t xTimerChangePeriod(TimerHandle_t timer, TickType_t period, TickType_t timeout)
{
    return timer_submit(timer, TIMER_CHANGE_PERIOD, period, timeout);
}

void *pvTimerGetTimerID(TimerHandle_t timer)
{
    if (timer == NULL)
    {
        return NULL;
    }
    k_spinlock_key_t key = k_spin_lock(&timer_lock);
    void *id = timer->id;
    k_spin_unlock(&timer_lock, key);
    return id;
}

void vTimerSetTimerID(TimerHandle_t timer, void *id)
{
    if (timer != NULL)
    {
        k_spinlock_key_t key = k_spin_lock(&timer_lock);
        timer->id = id;
        k_spin_unlock(&timer_lock, key);
    }
}

static void timer_expire(TimerHandle_t timer)
{
    if (timer->auto_reload)
    {
        timer->deadline += timer->period;
        timer->order = ++timer_order;
    }
    else
    {
        timer->active = false;
    }
    timer->callback(timer);
}

static void timer_apply(const struct timer_command *command)
{
    TimerHandle_t timer = command->timer;
    if (command->type == TIMER_STOP)
    {
        timer->active = false;
        return;
    }
    if (command->type == TIMER_CHANGE_PERIOD)
    {
        timer->period = command->period;
        timer->deadline = k_uptime_get() + timer->period;
    }
    else
    {
        timer->deadline = command->issued_at + timer->period;
    }
    timer->active = true;
    timer->order = ++timer_order;
    /* A delayed start still measures its period from command submission.
     * FreeRTOS invokes an already expired start while processing the command. */
    if (timer->deadline <= k_uptime_get())
    {
        timer_expire(timer);
    }
}

static TimerHandle_t timer_next(void)
{
    TimerHandle_t next = NULL;
    TimerHandle_t timer;
    k_spinlock_key_t key = k_spin_lock(&timer_lock);
    SYS_SLIST_FOR_EACH_CONTAINER(&timers, timer, node)
    {
        if (timer->active &&
            (next == NULL || timer->deadline < next->deadline ||
             (timer->deadline == next->deadline && timer->order < next->order)))
        {
            next = timer;
        }
    }
    k_spin_unlock(&timer_lock, key);
    return next;
}

static void timer_service(void *argument, void *unused1, void *unused2)
{
    ARG_UNUSED(argument);
    ARG_UNUSED(unused1);
    ARG_UNUSED(unused2);
    struct timer_command command;

    for (;;)
    {
        TimerHandle_t next = timer_next();
        int64_t remaining = next != NULL ? next->deadline - k_uptime_get() : INT64_MAX;
        if (next != NULL && remaining <= 0)
        {
            /* Process the next expiry before draining pending commands, as the
             * original timer daemon does. A stop cannot erase an expiry whose
             * callback has already become due and started running. */
            timer_expire(next);
            while (k_msgq_get(&timer_commands, &command, K_NO_WAIT) == 0)
            {
                timer_apply(&command);
            }
            continue;
        }
        k_timeout_t timeout = next == NULL ? K_FOREVER : K_MSEC(remaining);
        if (k_msgq_get(&timer_commands, &command, timeout) == 0)
        {
            do
            {
                timer_apply(&command);
            }
            while (k_msgq_get(&timer_commands, &command, K_NO_WAIT) == 0);
        }
    }
}

void app_rtos_init(void)
{
    k_tid_t tid = k_thread_create(&timer_thread, timer_stack,
                                K_THREAD_STACK_SIZEOF(timer_stack), timer_service,
                                NULL, NULL, NULL, 1, 0, K_FOREVER);
    k_thread_name_set(tid, "TimerService");
    k_thread_start(tid);
}

osStatus_t osDelay(uint32_t ticks)
{
    if (k_is_in_isr())
    {
        return osError;
    }
    k_msleep(ticks);
    return osOK;
}

osStatus_t osTimerStart(TimerHandle_t timer, uint32_t ticks)
{
    return xTimerChangePeriod(timer, ticks, 0) == pdTRUE ? osOK : osErrorResource;
}

uint32_t osKernelGetTickCount(void)
{
    return k_uptime_get_32();
}
