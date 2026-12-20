#ifndef AT_TEST_SEMPHR_H
#define AT_TEST_SEMPHR_H

typedef int *SemaphoreHandle_t;
SemaphoreHandle_t xSemaphoreCreateBinary(void);
int xSemaphoreGive(SemaphoreHandle_t semaphore);

#endif
