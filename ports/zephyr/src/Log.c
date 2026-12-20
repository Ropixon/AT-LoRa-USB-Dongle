#define LOG_LEVEL LOG_LEVEL_VERBOSE
#include "Log.h"

#include <zephyr/kernel.h>

K_MUTEX_DEFINE(log_mutex);
FILE *logOutputStream;

void LOG_Initialise(void)
{
    logOutputStream = stdout;
}

int LOG_StdoutLock(void)
{
    if (k_is_in_isr() || logOutputStream == NULL)
    {
        return 0;
    }
    return k_mutex_lock(&log_mutex, K_MSEC(3000)) == 0;
}

void LOG_StdoutUnlock(void)
{
    k_mutex_unlock(&log_mutex);
}

void LOG_GeneralEnable(void)
{
    logOutputStream = stdout;
}

void LOG_GeneralDisable(void)
{
    logOutputStream = NULL;
}

SystemTime get_log_timeStamp(void)
{
    unsigned long milliseconds = k_uptime_get_32();
    SystemTime time;
    time.hours = milliseconds / 3600000UL;
    milliseconds %= 3600000UL;
    time.minutes = milliseconds / 60000UL;
    milliseconds %= 60000UL;
    time.seconds = milliseconds / 1000UL;
    time.milliseconds = milliseconds % 1000UL;
    return time;
}
