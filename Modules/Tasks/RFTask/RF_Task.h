/*
 * RF1_Task.h
 *
 *  Created on: Nov 15, 2023
 *      Author: Uzivatel
 */

#ifndef INC_RF1_TASK_H_
#define INC_RF1_TASK_H_

#include "main.h"
#include "hw_config.h"
#include "ralf_defs.h"
#include "ralf.h"


#define RF_CNT			1

typedef enum
{
	RF_MODE_NONE	=	0,
	RF_MODE_RX		=	1,
	RF_MODE_TX		=	2,
	RF_MODE_CAD		=	3,
	RF_MODE_IDLE	=	4,
	RF_MODE_LBT_CAD	=	5,
	RF_MODE_TX_CW	=	6,		// nemodulovana nosna, nekonci zadnym IRQ

}radio_modes_e;

/*
 * Termin zpracovany primo v RF tasku (ceka na frontu nejvyse do nej)
 */
typedef struct
{
	bool			active;
	TickType_t		due;
}radio_deadline_t;





typedef struct{
	uint8_t	*payload;
	uint8_t	 size;

}payloadSend_t;

/*
 *
 */
typedef struct
{
	uint8_t 	*packet;
	uint8_t		size;
	int16_t		rx_rssi;
	int8_t		rx_snr;
	bool		rx_has_snr;	//false: modem nehlasi SNR (GFSK), +RX bez SNR
	uint8_t		rad;		//zatim nepotrebujem urcuje ktere radio patri k paketu
}packet_info_t;

/*
 * Stav cekajiciho LBT vysilani
 */
typedef struct
{
	packet_info_t	*pkt;			//NULL = zadne LBT nebezi, jinak LBT vlastni paket
	TickType_t		deadline;		//nejzazsi cas startu TX
	uint32_t		tcad_ms;		//odhad delky jednoho CAD
	bool			tx_on_timeout;	//po deadlinu odeslat i do obsazeneho kanalu
	bool			cad_only;		//bezi samostatny CAD (AT+RF_CAD), ceka se na vysledek
	radio_deadline_t timer;			//backoff a pojistka proti ztracenemu CAD_DONE
}lbt_ctx_t;

/*
 *
 */
typedef struct
{
	uint32_t 		pin;
	GPIO_TypeDef	*port;

}pin_struct_t;

typedef struct {

	pin_struct_t 			pin_NSS;				/* SPI Select pin */
	pin_struct_t			pin_BUSY;				/* BUSY pin */
	pin_struct_t			pin_RESET;				/* Reset pin */
	pin_struct_t			pin_DIO1;				/* DIO1 - IRQ 1 pin */
    pin_struct_t		    pin_RF_SWITCH_1;			/* RF switch */
	pin_struct_t		    pin_RF_SWITCH_2;			/* RF switch */
	SPI_HandleTypeDef	    *target;				/* SPI target */
#if (RF_USE_DMA==1)
	osSemaphoreId		RFBinarySPISemaphore;
	uint8_t				Gl_RF_RX_SPI_DMA_Buffer[100];
	uint8_t				Gl_RF_TX_SPI_DMA_Buffer[100];
	void (*RF_TX_DMATransferComplete(void));
	void (*RF_RX_DMATransferComplete(void));
#endif
	bool 				TCXO_is_used;
    bool                DIO2_AS_RF_SWITCH;
	void (*AtomicActionEnter)(void);				/* pointer na funkci - vstup do Atomicke oblasti  */
	void (*AtomicActionExit)(void);					/* pointer na funkci - vystup do Atomicke oblasti */
//	void (*RadioRFSwitch) (Enum_RF_switch state);

}radio_hal_cfg_t;

typedef struct
{
	radio_hal_cfg_t		radioHal;
    ralf_params_lora_t 	loraParam_rx;
	ralf_params_lora_t 	loraParam_tx;
#if HW_HAS_GFSK
	ralf_params_gfsk_t	gfskParam_rx;
	ralf_params_gfsk_t	gfskParam_tx;
	uint8_t				gfskSync_rx[8];		//sync word, na ktery ukazuje gfskParam_rx
	uint8_t				gfskSync_tx[8];
	bool				rxGfsk;				//modem bezici RX konfigurace (pro cteni stavu paketu)
#endif
	radio_modes_e		lastMode;
	ralf_t				ralf;

}radioConfig_t;

typedef struct
{
	bool			txDone;
	bool 			rxDone;
	uint8_t			packetsize;
	void 			*ptrPacket;

}rfTemp;



typedef enum
{
	RF_TASK_OFF = 0,
	RF_TASK_ON = 1,

}radio_task_state_e;


/*
 *
 */
typedef struct RF_StateAutomat
{
	radio_task_state_e currentState;
	radio_task_state_e previousState;
} radio_states_t;


typedef struct
{
	TimerResource_t rfEventLedTimer; // LED indikace udalosti (RX/TX)

}RFTimers_t;

typedef struct
{
	radioConfig_t		rfConfig;
	radio_states_t		rfTaskState;
	RFTimers_t			timers;
	bool				rx_to_uart;		//true, false
	bool				radio_ok;		//false = init SX1262 selhal, na radio nesahame
	bool				radio_fault;	//operace s SX1262 selhala, RF task radio obnovi
	bool				radio_started;	//radio od startu MCU aspon jednou fungovalo
	bool				txInterrupted;	//chyba prerusila vysilani paketu, dluzime mu +TX:BUSY
	lbt_ctx_t			lbt;
	radio_deadline_t	txTimeout;		//pojistka proti ztracenemu TX_DONE
	uint32_t			rxDropped;		//prijate pakety zahozene pro nedostatek pameti/mista

} radio_context_t;

void radio_task(void);
bool RT_SendDataToRFTask(dataQueue_t *data, TickType_t timeout);



#endif /* INC_RF1_TASK_H_ */
