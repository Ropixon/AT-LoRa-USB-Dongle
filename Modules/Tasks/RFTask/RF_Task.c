/*
 * RF1_Task.c
 *
 *  Created on: Nov 14, 2023
 *      Author: Uzivatel
 */

#include "main.h"
#include "RF_Task.h"
#include "radio_user.h"
#include "Main_task.h"
#include <string.h>


extern osMessageQueueId_t queueRadioHandle;

void radio_task_off(radio_context_t *ctx,dataQueue_t *rxd);
void radio_task_on(radio_context_t *ctx,dataQueue_t *rxd);
void (*radio_states[2])(radio_context_t *ctx, dataQueue_t *rxd) = {radio_task_off, radio_task_on};


#define RF_RECOVERY_ATTEMPTS		3
#define RF_RESET_REPORT_DELAY_MS	100

/**
 * @brief Nahlasi uzivateli, ze radio je mimo provoz (+RADIO:ERROR).
 *        Pri TX je to dulezite - host jinak ceka na +TX:DONE, ktere nikdy neprijde.
 */
static void _RF_ReportRadioError(void)
{
	dataQueue_t sd;
	memset(&sd, 0, sizeof(sd));
	sd.cmd = CMD_MAIN_RF_RADIO_ERROR;
	MT_SendDataToMainTask(&sd, portMAX_DELAY);
}

/**
 * @brief Inicializace radia. Pri selhani neresetujeme dongle - jen nahlasime chybu uzivateli
 *        a dal na radio nesahame, dokud se init nepovede (AT prikazy i watchdog bezi dal).
 *
 * @param ctx
 * @return true radio OK
 */
static bool _RF_InitRadio(radio_context_t *ctx)
{
	ctx->radio_ok = ru_radioInit(ctx);

	if (ctx->radio_ok == false)
	{
		_RF_ReportRadioError();
	}

	return ctx->radio_ok;
}

/**
 * @brief Operace s SX1262 selhala. Cekajici pozadavky dostanou vysledek,
 *        host +RADIO:ERROR a radio se znovu inicializuje. Kdyz to nepomuze
 *        a radio od startu uz fungovalo, restartuje se MCU (obnovi i SPI).
 *        Kdyz radio nefungovalo ani po startu, dalsi restart by jen opakoval
 *        totez: AT zustava dostupne a radio_ok == false.
 */
static void _RF_RecoverRadio(radio_context_t *ctx)
{
	ctx->radio_fault = false;
	ru_radio_abort_pending(ctx);
	_RF_ReportRadioError();

	for (uint8_t attempt = 0; attempt < RF_RECOVERY_ATTEMPTS; attempt++)
	{
		if (ru_radioInit(ctx) && ru_radio_start_rx(ctx))
		{
			ctx->radio_ok = true;
			ctx->radio_fault = false;
			return;
		}
		ctx->radio_fault = false;
	}

	ctx->radio_ok = false;
	if (ctx->radio_started)
	{
		osDelay(RF_RESET_REPORT_DELAY_MS);	// at +RADIO:ERROR stihne odejit
		NVIC_SystemReset();
	}
}

static void _RF_EventLed_Callback(TimerHandle_t timer)
{
	UNUSED(timer);
	HW_LED_RF_EVENT_OFF();
}


/**
 * @brief Paket se neodesle (radio prave vysila jiny paket nebo nefunguje):
 *        dostane +TX:BUSY. Strukturu packet_info_t uvolni radio_task.
 */
static void _RF_RejectBusyTxPacket(dataQueue_t *rxd)
{
	dataQueue_t sd;

	vPortFree(((packet_info_t*)rxd->ptr)->packet);

	memset(&sd, 0, sizeof(sd));
	sd.cmd = CMD_MAIN_RF_TX_BUSY;
	MT_SendDataToMainTask(&sd, portMAX_DELAY);
}

/**
 * @brief Radio nefunguje: paket dostane +TX:BUSY jako svuj vysledek
 *        a host se dozvi i stav radia (+RADIO:ERROR).
 */
static void _RF_RejectTxPacket(dataQueue_t *rxd)
{
	_RF_RejectBusyTxPacket(rxd);
	_RF_ReportRadioError();
}

/*
 *
 */
void radio_task_off(radio_context_t *ctx,dataQueue_t *rxd)
{
	dataQueue_t	sd;
	sd.ptr = NULL;

	switch (rxd->cmd)
	{
		case CMD_RF_TURN_ON:

			if (_RF_InitRadio(ctx))
			{
				ru_radio_process_commands(RADIO_CMD_START_RX, ctx, rxd);
			}

			sd.cmd = CMD_CORE_RF_IS_ON;
			MT_SendDataToMainTask(&sd, portMAX_DELAY);

			ctx->rfTaskState.previousState = ctx->rfTaskState.currentState;
			ctx->rfTaskState.currentState = RF_TASK_ON;

			break;

		case CMD_RF_TURN_OFF:
			ru_radio_process_commands(RADIO_CMD_SLEEP,ctx,rxd);

			sd.cmd = CMD_CORE_RF_IS_OFF;
			MT_SendDataToMainTask(&sd, portMAX_DELAY);

			ctx->rfTaskState.previousState = ctx->rfTaskState.currentState;
			ctx->rfTaskState.currentState = RF_TASK_OFF;
			break;

		case CMD_RF_SEND_DATA_NOW:
		case CMD_RF_SEND_DATA_LBT:
			_RF_RejectTxPacket(rxd);
			break;

		case CMD_RF_CAD_CHECK:
			_RF_ReportRadioError();
			break;

		default:
			break;
	}
}


/*
 *
 */
void radio_task_on(radio_context_t *ctx, dataQueue_t *rxd)
{
	dataQueue_t	sd;
	sd.ptr = NULL;

	// Radio neinicializovano - na SX1262 nesahame, jen odpovidame na heartbeat a hlasime chybu
	if (ctx->radio_ok == false)
	{
		switch (rxd->cmd)
		{
			case CMD_RF_TURN_ON:
				break;	// zkusime init znovu (nize)

			case CMD_RF_HB_REQUEST:
				sd.cmd = CMD_MAIN_HB_RESPONSE_RF;
				MT_SendDataToMainTask(&sd, 0);  // Non-blocking
				return;

			case CMD_RF_SEND_DATA_NOW:
			case CMD_RF_SEND_DATA_LBT:
				_RF_RejectTxPacket(rxd);
				return;

			case CMD_RF_TX_CW:
			case CMD_RF_CAD_CHECK:
				_RF_ReportRadioError();
				return;

			case CMD_RF_RADIO_RX_TO_UART:
				ctx->rx_to_uart = (rxd->data == 1);
				return;

			default:
				return;
		}
	}

	switch (rxd->cmd)
	{
		case CMD_RF_TURN_ON:
			ru_radio_cancel_tx(ctx);
			ru_radio_process_commands(RADIO_CMD_STOP_TX_AND_DISCARD, ctx, rxd);

			if (_RF_InitRadio(ctx))
			{
				ru_radio_process_commands(RADIO_CMD_START_RX, ctx, rxd);
			}

			sd.cmd = CMD_CORE_RF_IS_ON;
			MT_SendDataToMainTask(&sd, portMAX_DELAY);

			ctx->rfTaskState.previousState = ctx->rfTaskState.currentState;
			ctx->rfTaskState.currentState = RF_TASK_ON;
			break;

		case CMD_RF_TURN_OFF:
			ru_radio_cancel_tx(ctx);
			ru_radio_process_commands(RADIO_CMD_STOP_TX_AND_DISCARD, ctx, rxd);
			ru_radio_process_commands(RADIO_CMD_SLEEP,ctx,rxd);

			sd.cmd = CMD_CORE_RF_IS_OFF;
			MT_SendDataToMainTask(&sd, portMAX_DELAY);

			ctx->rfTaskState.previousState = ctx->rfTaskState.currentState;
			ctx->rfTaskState.currentState = RF_TASK_OFF;
			break;

		case CMD_RF_IRQ_FIRED:
			ru_radio_process_IRQ(ctx);
			break;

		case CMD_RF_SEND_DATA_NOW:
			if (ru_radio_is_sending_packet(ctx))
			{
				_RF_RejectBusyTxPacket(rxd);
				break;
			}
			ru_radio_process_commands(RADIO_CMD_STOP_TX_AND_DISCARD, ctx, rxd);
			ru_radio_process_commands(RADIO_CMD_SEND_UNIVERSAL_PAYLOAD_NOW,ctx,rxd);
			break;

		case CMD_RF_SEND_DATA_LBT:
			ru_radio_process_commands(RADIO_CMD_SEND_UNIVERSAL_PAYLOAD_LBT, ctx, rxd);
			rxd->ptr = NULL;	// paket prevzalo LBT, radio_task ho nesmi uvolnit
			break;

		case CMD_RF_CAD_CHECK:
			ru_radio_process_commands(RADIO_CMD_START_CAD, ctx, rxd);
			break;

		case CMD_RF_RADIO_RX_TO_UART:
			if (rxd->data == 1)
			{
				ru_radio_process_commands(RADIO_CMD_START_RX,ctx,rxd);
				ctx->rx_to_uart = true;
			}
			else
			{
				/* code */
				ctx->rx_to_uart = false;
			}
			
			break;

		case CMD_RF_RADIO_RECONFIG_RX:
			ru_radio_process_commands(RADIO_CMD_START_RX,ctx,rxd);
			break;

		case CMD_RF_HB_REQUEST:
			// Respond to heartbeat request from main task
			sd.cmd = CMD_MAIN_HB_RESPONSE_RF;
			MT_SendDataToMainTask(&sd, 0);  // Non-blocking
			break;

		case CMD_RF_TX_CW:
			ru_radio_cancel_tx(ctx);
			ru_radio_process_commands(RADIO_CMD_STOP_TX_AND_DISCARD, ctx, rxd);

			if (rxd->data == 1)
			{
				// Start TX CW mode
				ru_radio_process_commands(RADIO_CMD_TX_CW, ctx, rxd);
			}
			else
			{
				// Stop TX CW mode - go to standby
				ru_radio_process_commands(RADIO_CMD_STANDBY, ctx, rxd);
			}
			break;

		default:
			break;
	}

}


/**
 * @brief Posle zpravu do fronty RF tasku. Lze volat z tasku i z ISR.
 *
 * @param data    zprava (kopiruje se do fronty)
 * @param timeout max. doba cekani na misto ve fronte (v ISR se ignoruje, nikdy neblokuje)
 * @return true   zprava zarazena do fronty
 * @return false  fronta plna - pokud data->ptr nese alokovanou pamet, musi ji uvolnit volajici
 */
bool RT_SendDataToRFTask(dataQueue_t *data, TickType_t timeout)
{
	if (__get_IPSR())
	{
		BaseType_t xHigherPriorityTaskWoken = pdFALSE;
		BaseType_t result = xQueueSendFromISR(queueRadioHandle, data, &xHigherPriorityTaskWoken);
		portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
		return (result == pdTRUE);
	}

	return (xQueueSend(queueRadioHandle, data, timeout) == pdTRUE);
}


/**
 * @brief
 *
 */
void radio_task(void)
{	
	dataQueue_t rxd;
	radio_context_t ctx;

	// Zadna polozka kontextu nesmi zaviset na obsahu zasobniku
	memset(&ctx, 0, sizeof(ctx));
	ctx.rfTaskState.currentState = RF_TASK_ON;
	ctx.rfTaskState.previousState = RF_TASK_ON;

	ctx.timers.rfEventLedTimer.timer = xTimerCreateStatic("RF_Event_LED", pdMS_TO_TICKS(RF_EVENT_LED_TIMEOUT_MS), 
							pdFALSE, NULL, _RF_EventLed_Callback, &ctx.timers.rfEventLedTimer.timerPlace);

	ru_sx1262_assign(&ctx);

	ctx.rx_to_uart = true;
	if (_RF_InitRadio(&ctx) && ru_radio_start_rx(&ctx))
	{
		ctx.radio_started = true;
#ifdef HW_LED_STARTUP_BLINK
		HW_LED_STARTUP_BLINK();
#endif
	}

	for(;;)
	{
		if (ctx.radio_fault)
		{
			_RF_RecoverRadio(&ctx);
		}

		// Terminy LBT/CAD a pojistka TX se hlidaji tady, bez casovacu posilajicich zpravy
		if (xQueueReceive(queueRadioHandle, &rxd, ru_radio_next_wait(&ctx)) == pdPASS)
		{
			radio_states[ctx.rfTaskState.currentState](&ctx, &rxd);
			/* Clear malloc */
			vPortFree(rxd.ptr);
			rxd.ptr=NULL;
		}

		if (!ctx.radio_ok || ctx.radio_fault || ctx.rfTaskState.currentState != RF_TASK_ON)
		{
			continue;
		}

		// Radio uz jednou prijimalo (i po pozdejsim CMD_RF_TURN_ON): neobnovitelna
		// chyba pak smi restartovat MCU, viz _RF_RecoverRadio
		if (ru_get_radio_last_status(&ctx) == RF_MODE_RX)
		{
			ctx.radio_started = true;
		}

		// Zprava o preruseni se mohla ztratit (plna fronta); DIO1 zustava aktivni.
		// Zpracuje se drive nez terminy, aby vysilani nevyprselo s TX_DONE v radiu.
		if (ru_radio_irq_pin_active(&ctx))
		{
			ru_radio_process_IRQ(&ctx);
		}

		if (!ctx.radio_fault)
		{
			ru_radio_deadline_event(&ctx);
		}
	}
}
