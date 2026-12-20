#ifndef ROPIXON_ZEPHYR_IWDG_H
#define ROPIXON_ZEPHYR_IWDG_H
#include "platform_gpio.h"
#define hiwdg 0
#define HAL_IWDG_Refresh(handle) platform_watchdog_feed()
static inline void refresh_iwdg(void)
{
    platform_watchdog_feed();
}
#endif
