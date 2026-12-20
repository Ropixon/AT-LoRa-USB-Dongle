#include "FreeRTOS.h"
#include "cmsis_os.h"
#include "queue.h"
#include "semphr.h"
#include "timers.h"

#include <zephyr/irq_offload.h>
#include <zephyr/ztest.h>

struct queue_item
{
    uint32_t command;
    uint32_t data;
};

K_MSGQ_DEFINE(messages, sizeof(struct queue_item), 16, 4);

struct irq_result
{
    struct queue_item item;
    SemaphoreHandle_t semaphore;
    BaseType_t queue_result;
    BaseType_t semaphore_result;
    bool was_isr;
};

static void interrupt_send(const void *argument)
{
    struct irq_result *result = (struct irq_result *)argument;
    BaseType_t woken = pdFALSE;
    result->was_isr = k_is_in_isr();
    result->queue_result = xQueueSendFromISR(&messages, &result->item, &woken);
    result->semaphore_result = xSemaphoreGiveFromISR(result->semaphore, &woken);
    portYIELD_FROM_ISR(woken);
}

ZTEST(rtos_adapter, test_queue_copy_fifo_capacity_and_isr)
{
    struct queue_item item;
    for (uint32_t i = 0; i < 16; ++i)
    {
        item.command = i;
        item.data = i + 100;
        zassert_equal(xQueueSend(&messages, &item, 0), pdTRUE);
    }
    item.command = UINT32_MAX;
    zassert_equal(xQueueSend(&messages, &item, 0), pdFALSE);

    StaticSemaphore_t storage;
    SemaphoreHandle_t semaphore = xSemaphoreCreateBinaryStatic(&storage);
    struct irq_result result =
    {
        .item = {.command = 42, .data = 43},
        .semaphore = semaphore
    };
    irq_offload(interrupt_send, &result);
    zassert_true(result.was_isr);
    zassert_equal(result.queue_result, pdFALSE, "ISR must reject a full queue");
    zassert_equal(result.semaphore_result, pdTRUE);
    zassert_equal(xSemaphoreTake(semaphore, 0), pdTRUE);

    for (uint32_t i = 0; i < 16; ++i)
    {
        zassert_equal(xQueueReceive(&messages, &item, 0), pdTRUE);
        zassert_equal(item.command, i);
        zassert_equal(item.data, i + 100);
    }
    irq_offload(interrupt_send, &result);
    zassert_equal(result.queue_result, pdTRUE);
    result.item.command = 0;
    zassert_equal(xQueueReceive(&messages, &item, 0), pdTRUE);
    zassert_equal(item.command, 42, "Queue must copy the message");
    zassert_equal(item.data, 43);
    zassert_equal(xQueueReceive(&messages, &item, 0), pdFALSE);
}

ZTEST(rtos_adapter, test_queue_timeout_and_binary_semaphore)
{
    struct queue_item item;
    int64_t started = k_uptime_get();
    zassert_equal(xQueueReceive(&messages, &item, 25), pdFALSE);
    zassert_true(k_uptime_get() - started >= 25, "Timeout is measured in milliseconds");

    StaticSemaphore_t storage;
    SemaphoreHandle_t semaphore = xSemaphoreCreateBinaryStatic(&storage);
    zassert_not_null(semaphore);
    zassert_equal(xSemaphoreTake(semaphore, 0), pdFALSE);
    xSemaphoreGive(semaphore);
    xSemaphoreGive(semaphore);
    zassert_equal(xSemaphoreTake(semaphore, 0), pdTRUE);
    zassert_equal(xSemaphoreTake(semaphore, 0), pdFALSE, "Binary semaphore must saturate at one");
}

struct mutex_result
{
    SemaphoreHandle_t mutex;
    struct k_sem done;
    BaseType_t unlock_result;
    BaseType_t take_result;
    int64_t elapsed;
};

K_THREAD_STACK_DEFINE(mutex_waiter_stack, 2048);
static struct k_thread mutex_waiter;

static void mutex_competitor(void *argument, void *unused1, void *unused2)
{
    ARG_UNUSED(unused1);
    ARG_UNUSED(unused2);
    struct mutex_result *result = argument;
    result->unlock_result = xSemaphoreGive(result->mutex);
    int64_t started = k_uptime_get();
    result->take_result = xSemaphoreTake(result->mutex, 25);
    result->elapsed = k_uptime_get() - started;
    k_sem_give(&result->done);
}

ZTEST(rtos_adapter, test_mutex_ownership_and_contention)
{
    struct mutex_result result = {.mutex = xSemaphoreCreateMutex()};
    k_sem_init(&result.done, 0, 1);
    zassert_not_null(result.mutex);
    zassert_equal(xSemaphoreTake(result.mutex, 0), pdTRUE);
    k_tid_t tid = k_thread_create(&mutex_waiter, mutex_waiter_stack,
                                K_THREAD_STACK_SIZEOF(mutex_waiter_stack), mutex_competitor,
                                &result, NULL, NULL, 2, 0, K_NO_WAIT);
    zassert_equal(k_sem_take(&result.done, K_MSEC(250)), 0);
    zassert_equal(result.unlock_result, pdFALSE, "Only the owner may unlock a mutex");
    zassert_equal(result.take_result, pdFALSE);
    zassert_true(result.elapsed >= 25);
    zassert_equal(xSemaphoreGive(result.mutex), pdTRUE);
    zassert_equal(k_thread_join(tid, K_MSEC(250)), 0);
    vPortFree(result.mutex);
}

struct timer_context
{
    StaticTimer_t storage;
    TimerHandle_t timer;
    uint32_t count;
    uint32_t rearm_count;
};

struct timer_event
{
    struct timer_context *context;
    uint32_t count;
    int64_t fired_at;
    k_tid_t thread;
    bool in_isr;
    BaseType_t rearm_result;
};

K_MSGQ_DEFINE(timer_events, sizeof(struct timer_event), 16, 4);
static atomic_t dropped_events;

static void record_timer(TimerHandle_t timer)
{
    struct timer_context *context = pvTimerGetTimerID(timer);
    struct timer_event event =
    {
        .context = context,
        .count = ++context->count,
        .fired_at = k_uptime_get(),
        .thread = k_current_get(),
        .in_isr = k_is_in_isr(),
        .rearm_result = pdTRUE
    };
    if (context->count < context->rearm_count)
    {
        event.rearm_result = xTimerChangePeriod(timer, 10, portMAX_DELAY);
    }
    if (k_msgq_put(&timer_events, &event, K_NO_WAIT) != 0)
    {
        atomic_inc(&dropped_events);
    }
}

static void create_timer(struct timer_context *context, TickType_t period)
{
    context->timer = xTimerCreateStatic("Test one-shot", period, pdFALSE,
                                      context, record_timer, &context->storage);
    zassert_not_null(context->timer);
}

static struct timer_event wait_timer(struct timer_context *context, uint32_t timeout)
{
    struct timer_event event;
    zassert_equal(k_msgq_get(&timer_events, &event, K_MSEC(timeout)), 0);
    zassert_equal_ptr(event.context, context);
    zassert_false(event.in_isr, "Timer callbacks must run in a thread");
    zassert_not_equal(event.thread, k_current_get());
    zassert_equal(event.rearm_result, pdTRUE);
    zassert_equal(atomic_get(&dropped_events), 0);
    return event;
}

static void expect_no_timer(uint32_t timeout)
{
    struct timer_event event;
    zassert_not_equal(k_msgq_get(&timer_events, &event, K_MSEC(timeout)), 0);
}

ZTEST(rtos_adapter, test_change_period_arms_one_shot)
{
    static struct timer_context context;
    create_timer(&context, 1000);
    zassert_equal_ptr(pvTimerGetTimerID(context.timer), &context);
    int64_t started = k_uptime_get();
    zassert_equal(xTimerChangePeriod(context.timer, 30, 0), pdTRUE);
    struct timer_event event = wait_timer(&context, 250);
    zassert_equal(event.count, 1);
    zassert_true(event.fired_at - started >= 30);
    expect_no_timer(50);

    zassert_equal(xTimerStart(context.timer, 0), pdTRUE);
    event = wait_timer(&context, 250);
    zassert_equal(event.count, 2);
    expect_no_timer(50);
}

ZTEST(rtos_adapter, test_callback_rearms_on_the_same_service_thread)
{
    static struct timer_context context;
    create_timer(&context, 10);
    context.rearm_count = 3;
    zassert_equal(osTimerStart(context.timer, 10), osOK);
    struct timer_event first = wait_timer(&context, 250);
    struct timer_event second = wait_timer(&context, 250);
    struct timer_event third = wait_timer(&context, 250);
    zassert_equal(first.count, 1);
    zassert_equal(second.count, 2);
    zassert_equal(third.count, 3);
    zassert_equal_ptr(first.thread, second.thread);
    zassert_equal_ptr(second.thread, third.thread);
    zassert_true(second.fired_at - first.fired_at >= 10);
    zassert_true(third.fired_at - second.fired_at >= 10);
    expect_no_timer(30);
}

ZTEST(rtos_adapter, test_timer_commands_preserve_fifo_order)
{
    static struct timer_context context;
    create_timer(&context, 1000);
    /* The test thread has higher priority than TimerService. All three
     * commands are queued before it runs; Stop must not cancel the last Start. */
    zassert_equal(xTimerChangePeriod(context.timer, 20, 0), pdTRUE);
    zassert_equal(xTimerStop(context.timer, 0), pdTRUE);
    zassert_equal(xTimerStart(context.timer, 0), pdTRUE);
    wait_timer(&context, 250);

    zassert_equal(xTimerStart(context.timer, 0), pdTRUE);
    zassert_equal(xTimerStop(context.timer, 0), pdTRUE);
    expect_no_timer(50);
    zassert_equal(xTimerChangePeriod(context.timer, 0, 0), pdFALSE);
}

K_SEM_DEFINE(gate_entered, 0, 1);
K_SEM_DEFINE(gate_release, 0, 1);
static StaticTimer_t gate_storage;
static TimerHandle_t gate_timer;

static void gate_callback(TimerHandle_t timer)
{
    ARG_UNUSED(timer);
    k_sem_give(&gate_entered);
    /* A finite wait prevents a failed assertion from wedging the suite. */
    k_sem_take(&gate_release, K_MSEC(2000));
}

static void block_service(void)
{
    if (gate_timer == NULL)
    {
        gate_timer = xTimerCreateStatic("Blocked callback", 1, pdFALSE, NULL,
                                       gate_callback, &gate_storage);
    }
    zassert_not_null(gate_timer);
    zassert_equal(xTimerStart(gate_timer, 0), pdTRUE);
    zassert_equal(k_sem_take(&gate_entered, K_MSEC(250)), 0);
}

ZTEST(rtos_adapter, test_delayed_start_and_change_period_use_distinct_time_origins)
{
    static struct timer_context context;
    create_timer(&context, 20);
    block_service();
    zassert_equal(xTimerStart(context.timer, 0), pdTRUE);
    k_msleep(60);
    int64_t released = k_uptime_get();
    k_sem_give(&gate_release);
    struct timer_event event = wait_timer(&context, 250);
    zassert_true(event.fired_at - released < 20,
                 "Start must expire immediately when its submission-time deadline passed");

    block_service();
    zassert_equal(xTimerChangePeriod(context.timer, 30, 0), pdTRUE);
    k_msleep(60);
    released = k_uptime_get();
    k_sem_give(&gate_release);
    event = wait_timer(&context, 250);
    zassert_true(event.fired_at - released >= 30,
                 "ChangePeriod must count from command processing, not submission");
}

ZTEST(rtos_adapter, test_timer_command_queue_rejects_overflow)
{
    static struct timer_context context;
    create_timer(&context, 1000);
    for (uint32_t i = 0; i < 20; ++i)
    {
        zassert_equal(xTimerStart(context.timer, 0), pdTRUE);
    }
    zassert_equal(xTimerStart(context.timer, 0), pdFALSE);
    k_msleep(2);
    zassert_equal(xTimerStop(context.timer, 0), pdTRUE);
    expect_no_timer(30);
}

static void *suite_setup(void)
{
    app_rtos_init();
    return NULL;
}

static void before_test(void *fixture)
{
    ARG_UNUSED(fixture);
    /* Drain commands left by a prior stop before testing the fixed capacity. */
    k_msleep(2);
    k_msgq_purge(&messages);
    k_msgq_purge(&timer_events);
    atomic_clear(&dropped_events);
}

ZTEST_SUITE(rtos_adapter, NULL, suite_setup, before_test, NULL, NULL);
