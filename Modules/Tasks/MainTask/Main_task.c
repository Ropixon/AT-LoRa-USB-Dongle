/*
 * main_task.c
 *
 *  Created on: Dec 13, 2023
 *      Author: Uzivatel
 */

#include "main.h"
#include "Main_task.h"
#include "projdefs.h"
#include "radio_user.h"
#include "semphr.h"
#include "AT_cmd.h"
#include "general_sys_cmd.h"
#include "NVMA.h"
#if HW_HAS_AUX_PINS
#include "auxPin_logic.h"
#endif
#include "iwdg.h"
#include <string.h>

#define LOG_LEVEL	LOG_LEVEL_NONE
#include "Log.h"
//#include "process_main_task.h"

// Struktura pro uložení statického semaforu
StaticSemaphore_t xSemaphoreBuffer_USART;
SemaphoreHandle_t xBinarySemaphore_USART;

extern UART_HandleTypeDef huart1;
extern osMessageQId queueMainHandle;

void main_task_off(main_ctx_t *ctx,dataQueue_t *rxd);
void main_task_on(main_ctx_t *ctx,dataQueue_t *rxd);

// Callback for periodic TX timer (defined in general_sys_cmd.c)
extern void PeriodicTxTimerCallback(TimerHandle_t xTimer);

volatile uint32_t GL_debug=0;

void (*main_task_states[2])(main_ctx_t *ctx, dataQueue_t *rxd) = {main_task_off, main_task_on};


static uint8_t rxBuffer_USART[MAX_UART_RX_BUFFER];
static uint8_t txBuffer_USART[MAX_UART_RX_BUFFER];

static uint8_t rxShadowBuffer_USART[MAX_UART_RX_BUFFER];


#define MAIN_HEARTBEAT_PERIOD_MS    1000    // watchdog limit is about 2.2 s (STM32) / 2.5 s (nRF)

#if HW_HAS_GREEN_LED
/**
 * @brief 
 * 
 * @param xTimer 
 */
static void _Main_Alive_Callback(TimerHandle_t xTimer)
{
    static uint8_t pattern_cnt = 0;

    // Definice patternu (čas v milisekundách) - odpovídá patternu X_X______
    const uint32_t pattern[] = {100,150,100,1000};
    const uint8_t pattern_length = sizeof(pattern) / sizeof(pattern[0]);

    xTimerChangePeriod(xTimer, pdMS_TO_TICKS(pattern[pattern_cnt]), portMAX_DELAY);

    HAL_GPIO_TogglePin(LED_GREEN_GPIO_Port, LED_GREEN_Pin);

    //Next step
    pattern_cnt = (pattern_cnt + 1) % pattern_length;
}
#endif

/**
 * @brief Construct a new main rx done callback object
 *
 * @param xTimer
 */
static void _Main_RX_AT_done_Callback(TimerHandle_t xTimer)
{
    (void)xTimer;
    HW_LED_AT_RX_OFF();
}


/**
 * @brief Periodic heartbeat tick. A message lost in a full queue only skips
 *        one cycle; the next tick starts a new one. The main task forwards
 *        the request to the RF task, so both tasks must be running.
 */
static void GeneralSys_IWDG_Callback(TimerHandle_t xTimer)
{
    (void)xTimer;
    dataQueue_t txm;
    memset(&txm, 0, sizeof(txm));

    txm.cmd = CMD_MAIN_IWDG_REFRESH;
    MT_SendDataToMainTask(&txm, 0);     // Non-blocking
}

/**
 * @brief Periodic TX of the saved packet continues after the result of the
 *        previous packet, whatever that result was.
 */
static void _Main_ContinuePeriodicTx(main_ctx_t *ctx)
{
    // Timer ID != NULL: periodic TX is active
    if (pvTimerGetTimerID(ctx->timers.Periodic_RF_TX.timer) != NULL)
    {
        // The period is read on every cycle, so it can change at run time
        uint32_t period;
        NVMA_Get_LR_TX_Period_TX(&period);
        if (xTimerChangePeriod(ctx->timers.Periodic_RF_TX.timer, pdMS_TO_TICKS(period), 0) != pdPASS ||
            xTimerStart(ctx->timers.Periodic_RF_TX.timer, 0) != pdPASS)
        {
            // Timer command queue full: stop instead of staying "active" forever
            vTimerSetTimerID(ctx->timers.Periodic_RF_TX.timer, NULL);
        }
    }
}

/**
 * @brief 
 * 
 * @param data 
 * @param atCmd 
 * @param size 
 * @return true 
 * @return false 
 */
bool AT_CustomCommandHandler(char *data,eATCommands atCmd, uint16_t size)
{
	dataQueue_t txm;
	txm.ptr = NULL;

	BaseType_t xHigherPriorityTaskWoken = pdFALSE;

	if(xSemaphoreTakeFromISR(xBinarySemaphore_USART, &xHigherPriorityTaskWoken) == pdTRUE)
	{
#ifdef __ZEPHYR__
        /* The parser passes a pointer to parameters with the original line size.
         * Bound the copy to the remaining, terminated parameter string. */
        size = strnlen(data, sizeof(rxShadowBuffer_USART) - 1);
        memcpy(rxShadowBuffer_USART, data, size);
        rxShadowBuffer_USART[size] = '\0';
#else
		memcpy(rxShadowBuffer_USART, data, size);
#endif
		txm.cmd = CMD_MAIN_AT_RX_PACKET;
		txm.tmp_8 = (uint8_t) atCmd;
		txm.tmp_16 = size;

		if (!MT_SendDataToMainTask(&txm, 0))
		{
			// Fronta plna - main task zpravu nedostane a semafor by nikdy neuvolnil
			xSemaphoreGiveFromISR(xBinarySemaphore_USART, &xHigherPriorityTaskWoken);
			portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
			return false;
		}

		portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
	}
	else
	{
		return false;
	}

	return true;
}


/**
 * @brief +RX:<len>,<data>,RSSI:<dBm>[,SNR:<dB>] - SNR jen od modemu, ktery ho meri (LoRa)
 */
static void AT_SendRfPacketResponse(uint8_t *packet, int16_t rssi, int8_t snr, bool hasSnr, uint16_t length)
{
    uint8_t response[600]={0}; 
    uint8_t rxFormat;

    uint16_t response_size = 0;
    int ret;
    
    // Get configured output format
    NVMA_Get_RX_Format(&rxFormat);

    // Přidání prefixu a délky
    ret = snprintf((char *)&response[response_size], sizeof(response) - response_size, "+RX:%u,", length);
    if (ret < 0 || ret >= (int)(sizeof(response) - response_size))
    {
        // Chyba při formátování nebo nedostatek místa v bufferu
        return;
    }
    response_size += ret;

    if (rxFormat == RX_FORMAT_ASCII)
    {
        // ASCII format - copy printable chars, replace non-printable with '.'
        for (uint16_t i = 0; i < length; i++)
        {
            if (response_size + 1 >= (uint16_t)sizeof(response))
            {
                return;
            }
            uint8_t byte = packet[i];
            // Print printable ASCII chars (32-126), replace others with '.'
            response[response_size++] = (byte >= 32 && byte <= 126) ? byte : '.';
        }
    }
    else
    {
        // HEX format (default)
        static const char hex_digits[] = "0123456789ABCDEF";
        for (uint16_t i = 0; i < length; i++)
        {
            if (response_size + 2 >= (uint16_t)sizeof(response))
            {
                return;
            }
            uint8_t byte = packet[i];
            response[response_size++] = hex_digits[(byte >> 4) & 0x0F];
            response[response_size++] = hex_digits[byte & 0x0F];
        }
    }

    // Přidání RSSI a SNR na konec
    if (hasSnr)
    {
        ret = snprintf((char *)&response[response_size], sizeof(response) - response_size, ",RSSI:%d,SNR:%d", rssi, snr);
    }
    else
    {
        ret = snprintf((char *)&response[response_size], sizeof(response) - response_size, ",RSSI:%d", rssi);
    }
    if (ret < 0 || ret >= (int)(sizeof(response) - response_size))
    {
        // Chyba nebo nedostatek místa v bufferu
        return;
    }
    response_size += ret;

    // Přidání odřádkování
    if ((unsigned int)response_size + 2 >= sizeof(response))
    {
        // Nedostatek místa v bufferu
        return;
    }
    response[response_size++] = '\r';
    response[response_size++] = '\n';

    // Odeslání odpovědi
    AT_SendStringResponse((char *)response);
}




/**
 * @brief 
 * 
 * @param ctx 
 * @param rxd 
 */
void main_task_off(main_ctx_t *ctx,dataQueue_t *rxd)
{
    (void)ctx;
    (void)rxd;
}



/**
 * @brief 
 * 
 * @param ctx 
 * @param rxd 
 */
void main_task_on(main_ctx_t *ctx, dataQueue_t *rxd)
{
	packet_info_t	*rx_pkt;
	bool 	AtCmdProcessed;

	switch (rxd->cmd)
	{
		case CMD_MAIN_RF_RX_PACKET:
			rx_pkt = rxd->ptr;
			
			AT_SendRfPacketResponse(rx_pkt->packet, rx_pkt->rx_rssi, rx_pkt->rx_snr, rx_pkt->rx_has_snr, rx_pkt->size);
			vPortFree(rx_pkt->packet);
			rx_pkt->packet=NULL;

			break;

        case CMD_MAIN_RF_TX_DONE:
            // Asynchronni notifikace o dokonceni vysilani
            AT_SendStringResponse("+TX:DONE\r\n");
            _Main_ContinuePeriodicTx(ctx);
            break;

        case CMD_MAIN_RF_TX_BUSY:
            // Paket se neodeslal: kanal zustal obsazeny (LBT), radio prave
            // vysilalo jiny paket, nebo bylo vysilani zruseno jinym prikazem
            AT_SendStringResponse("+TX:BUSY\r\n");
            _Main_ContinuePeriodicTx(ctx);
            break;

        case CMD_MAIN_RF_CAD_RESULT:
            // Vysledek AT+RF_CAD
            if (rxd->data == CAD_RESULT_FREE)
            {
                AT_SendStringResponse("+CAD:FREE\r\n");
            }
            else if (rxd->data == CAD_RESULT_BUSY)
            {
                AT_SendStringResponse("+CAD:BUSY\r\n");
            }
            else
            {
                AT_SendStringResponse("+CAD:ERROR\r\n");
            }
            break;

        case CMD_MAIN_RF_RADIO_ERROR:
            // Radio se nepodarilo inicializovat / nereaguje - info pro uzivatele, bez resetu
            AT_SendStringResponse("+RADIO:ERROR\r\n");
            _Main_ContinuePeriodicTx(ctx);
            break;

		case CMD_MAIN_AT_RX_PACKET:
		{
#ifdef __ZEPHYR__
			// The reply may consist of several writes; queue it in one piece
			bool reply = SP_ReplyBegin();
#endif
			AtCmdProcessed = GSC_ProcessCommand((eATCommands) rxd->tmp_8, rxShadowBuffer_USART, rxd->tmp_16);
#ifdef __ZEPHYR__
			if (reply)
			{
				SP_ReplyEnd();
			}
#endif
            if(AtCmdProcessed)
            {
                HW_LED_AT_RX_ON();
                osTimerStart(ctx->timers.LED_AT_RX_done.timer, pdMS_TO_TICKS(100));
            }
            
			xSemaphoreGive(xBinarySemaphore_USART);

			break;
		}

		case CMD_MAIN_IWDG_REFRESH:
		{
			// Main task is alive; ask the RF task. A new cycle replaces an
			// unanswered one, so one lost message cannot stop the refreshes.
			dataQueue_t txm;
			memset(&txm, 0, sizeof(txm));
			txm.cmd = CMD_RF_HB_REQUEST;

			ctx->heartbeat.rf_task_alive = false;
			ctx->heartbeat.hb_pending = RT_SendDataToRFTask(&txm, 0);   // Non-blocking
			break;
		}

		case CMD_MAIN_HB_RESPONSE_RF:
			// RF task responded
			ctx->heartbeat.rf_task_alive = true;
			
			// Check if all tasks responded
			if (ctx->heartbeat.hb_pending && ctx->heartbeat.rf_task_alive)
			{
				// All tasks alive - refresh IWDG
				refresh_iwdg();
				ctx->heartbeat.hb_pending = false;
				ctx->heartbeat.rf_task_alive = false;
			}
			break;

		default:
			break;
	}

}

/**
 * @brief Posle zpravu do fronty main tasku. Lze volat z tasku i z ISR.
 *
 * FreeRTOS fronty jsou thread/ISR-safe, zadny dalsi zamek neni potreba.
 *
 * @param data    zprava (kopiruje se do fronty)
 * @param timeout max. doba cekani na misto ve fronte (v ISR se ignoruje, nikdy neblokuje)
 * @return true   zprava zarazena do fronty
 * @return false  fronta plna - pokud data->ptr nese alokovanou pamet, musi ji uvolnit volajici
 */
bool MT_SendDataToMainTask(dataQueue_t *data, TickType_t timeout)
{
    if (__get_IPSR())
    {
        BaseType_t xHigherPriorityTaskWoken = pdFALSE;
        BaseType_t result = xQueueSendFromISR(queueMainHandle, data, &xHigherPriorityTaskWoken);
        portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
        return (result == pdTRUE);
    }

    return (xQueueSend(queueMainHandle, data, timeout) == pdTRUE);
}


/**
 * @brief 
 * 
 */
void main_task(void)
{
	dataQueue_t	rxd;
	BaseType_t ret;
	main_ctx_t ctx;
	memset(&ctx, 0, sizeof(ctx));
	ctx.task_state = MAIN_TASK_ON;
	ctx.heartbeat.hb_pending = false;
	ctx.heartbeat.rf_task_alive = false;

	// Initialize all LEDs (turn off)
	HW_LED_INIT();

#if HW_HAS_GREEN_LED
    ctx.timers.LED_alive.timer = xTimerCreateStatic("LED alive timer", pdMS_TO_TICKS(100), pdFALSE, NULL, 
                                                         _Main_Alive_Callback,  &ctx.timers.LED_alive.timerPlace);
#endif

    ctx.timers.LED_AT_RX_done.timer = xTimerCreateStatic("LED RX done", pdMS_TO_TICKS(100), pdFALSE, NULL, 
                                                        _Main_RX_AT_done_Callback,  &ctx.timers.LED_AT_RX_done.timerPlace);

#if HW_HAS_GREEN_LED
	osTimerStart(ctx.timers.LED_alive.timer, pdMS_TO_TICKS(100));
#endif

	/* init and start recieve*/
	if (xBinarySemaphore_USART == NULL)
    {
        // Vytvoření semaforu
        xBinarySemaphore_USART = xSemaphoreCreateBinaryStatic(&xSemaphoreBuffer_USART);

        if (xBinarySemaphore_USART != NULL)
        {
            xSemaphoreGive(xBinarySemaphore_USART);
        }
    }

	NVMA_Init();
	
	// Initialize EEPROM with defaults if not already done
	if (!NVMA_InitDefaults())
	{
	    LOG_ERROR("EEPROM initialization failed!");
	}

	AT_cmd_t at_ctx;
	at_ctx.sp_ctx.rxStorage.raw_data = rxBuffer_USART;
	at_ctx.sp_ctx.rxStorage.size = MAX_UART_RX_BUFFER;
	at_ctx.sp_ctx.txStorage.raw_data = txBuffer_USART;
	at_ctx.sp_ctx.txStorage.size = MAX_UART_TX_BUFFER;
	at_ctx.sp_ctx.phuart = &huart1;
	// Assign the custom command handler to be called when data is received from ISR
	at_ctx.onDataReceivedFromISR = AT_CustomCommandHandler;
    AT_Init(&at_ctx);

#if HW_HAS_AUX_PINS
    AUX_InitTimers();
#endif
    
	LOG_DEBUG("Main task started");

    uint8_t rxUart;
    dataQueue_t txm;
    memset(&txm, 0, sizeof(txm));
    NVMA_Get_RX_TO_UART(&rxUart);
    
    txm.cmd = CMD_RF_RADIO_RX_TO_UART;
    txm.data = rxUart;
    RT_SendDataToRFTask(&txm, portMAX_DELAY);

    /* periodic heartbeat: every tick starts a new cycle, see GeneralSys_IWDG_Callback */
    ctx.timers.IWDG_timer.timer = xTimerCreateStatic("IWDG timer", pdMS_TO_TICKS(MAIN_HEARTBEAT_PERIOD_MS), pdTRUE, NULL, 
                                                         GeneralSys_IWDG_Callback,  &ctx.timers.IWDG_timer.timerPlace);
    
    ctx.timers.Periodic_RF_TX.timer = xTimerCreateStatic("RF Periodic timer", pdMS_TO_TICKS(1000), pdFALSE, NULL,
     PeriodicTxTimerCallback, &ctx.timers.Periodic_RF_TX.timerPlace);

    // Nastavení timer handle pro Start/StopPeriodicTx() v general_sys_cmd.c
    GSC_SetPeriodicTxTimer(ctx.timers.Periodic_RF_TX.timer);

    xTimerStart(ctx.timers.IWDG_timer.timer, 0);

	for(;;)
	{
		ret = xQueueReceive(queueMainHandle, &rxd, portMAX_DELAY);
		if (ret == pdPASS)
		{
			main_task_states[ctx.task_state](&ctx, &rxd);

			/* Clear malloc */
			vPortFree(rxd.ptr);
			rxd.ptr=NULL;
		}

	}
}

