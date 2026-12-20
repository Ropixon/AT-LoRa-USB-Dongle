/* Shared application messages and timer resources; no MCU dependencies. */
#ifndef APP_COMMON_H
#define APP_COMMON_H

#include <stdbool.h>
#include <stdint.h>
#include "timers.h"

#define CONST_1_SEC		(1000)
#define CONST_1_MIN		(60*CONST_1_SEC)
#define CONST_1_HR		(60*CONST_1_MIN)

typedef struct
{
	uint32_t	cmd;        // Command identifier or code
	uint32_t	data;       // Main data value
	uint32_t	tmp_32;     // Temporary storage for 32-bit data
	uint16_t	tmp_16;     // Temporary storage for 16-bit data
	uint8_t		tmp_8;      // Temporary storage for 8-bit data
	bool		  tmp_bool;   // Temporary boolean for flags or conditions

	void 		*ptr;       // Pointer to additional data if needed

} dataQueue_t;


typedef struct
{
	TimerHandle_t	timer;
	StaticTimer_t	timerPlace;

}TimerResource_t;



/**
 * @brief Command identifiers for the RF task
 *
 */
#define CMD_RF_TURN_ON			  254
#define CMD_RF_TURN_OFF			  253
#define CMD_RF_IRQ_FIRED		  252
#define CMD_RF_SEND_PACKET		251


/**
 * @brief Command identifiers for the main task
 *
 */
#define CMD_MAIN_RF_IS_ON				      254
#define CMD_MAIN_RF_IS_OFF			      253
#define CMD_MAIN_RF_RX_PACKET		      252
#define CMD_MAIN_AT_RX_PACKET		      251
#define CMD_MAIN_IWDG_REFRESH		      250   // Start heartbeat collection
#define CMD_MAIN_HB_RESPONSE_RF       249   // RF task heartbeat response
#define CMD_MAIN_RF_TX_DONE           248
#define CMD_MAIN_RF_RADIO_ERROR       247   // Radio neinicializovano / nereaguje
#define CMD_MAIN_RF_TX_BUSY           246   // LBT: paket zahozen, kanal obsazeny / TX zrusen
#define CMD_MAIN_RF_CAD_RESULT        245   // AT+RF_CAD: vysledek v .data (CAD_RESULT_x)

#define CAD_RESULT_FREE               0
#define CAD_RESULT_BUSY               1
#define CAD_RESULT_ERROR              2     // CAD_DONE neprisel / zrusen jinym prikazem / bezi LBT

#define CMD_RF_TURN_ON			    254
#define CMD_RF_TURN_OFF			    253
#define CMD_RF_IRQ_FIRED		    252
#define CMD_RF_SEND_DATA_NOW		251
#define CMD_RF_SEND_DATA_LBT		250
#define CMD_RF_RADIO_HB         249
#define CMD_RF_RADIO_RX_TO_UART 248
#define CMD_RF_RADIO_RECONFIG_RX 247
#define CMD_RF_HB_REQUEST       246   // Heartbeat request from main task
#define CMD_RF_TX_CW            245   // Start/Stop TX CW mode
#define CMD_RF_LBT_RETRY        244   // LBT: vyprsel backoff / pojistka CAD
#define CMD_RF_CAD_CHECK        243   // AT+RF_CAD: samostatny CAD bez vysilani



#define CMD_CORE_RF_IS_ON			254
#define CMD_CORE_RF_IS_OFF			253
#define CMD_CORE_SEND_TO_UART		252
#define CMD_CORE_CHECK_UART_RX		251
#define CMD_CORE_RF_RX_DONE			250





#endif
