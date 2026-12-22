#ifndef PORT_ZEPHYR_H
#define PORT_ZEPHYR_H

#include "main.h"

#define MAX_UART_RX_BUFFER 550
#define MAX_UART_TX_BUFFER 550

typedef struct
{
    uint8_t *raw_data;
    uint16_t size;
} RAW_DATA_Storage_t;

typedef struct
{
    UART_HandleTypeDef *phuart;
    RAW_DATA_Storage_t rxStorage;
    RAW_DATA_Storage_t txStorage;
} SP_Context_t;

extern UART_HandleTypeDef huart1;

bool SP_PlatformInit(SP_Context_t *sp_ctx);
HAL_StatusTypeDef SP_HandleUARTError(SP_Context_t *sp_ctx);
bool SP_RxComplete(SP_Context_t *sp_ctx, uint16_t size);
void SP_SendString(const char *response);
void SP_FlushTx(uint32_t margin_ms);
/* Collect all writes of one reply and queue them in one piece at SP_ReplyEnd.
 * Call SP_ReplyEnd only when SP_ReplyBegin returned true. */
bool SP_ReplyBegin(void);
void SP_ReplyEnd(void);

#endif
