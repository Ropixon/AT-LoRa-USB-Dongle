/*
 * radioUser.c
 *
 *  Created on: Nov 15, 2023
 *      Author: Uzivatel
 */

#include "cmsis_os2.h"
#include "main.h"
#include "RF_Config.h"
#include "radio_user.h"
#include "ral.h"
#include "ralf.h"
#include "ralf_sx126x.h"
#include "ral_sx126x.h"
#include "ral_defs.h"
#include "sx126x.h"
#include "NVMA.h"
#include "Main_task.h"



#define LOG_TAG "[RADIO-USER]"
#define LOG_LEVEL LOG_LEVEL_NONE
#include "Log.h"

extern SPI_HandleTypeDef hspi1;


// Mapování hodnot 0-9 na šířky pásma v ral_lora_bw_t
static const ral_lora_bw_t BW_MAP[] = {
    RAL_LORA_BW_007_KHZ,   // BW 0 -> 7.81 kHz
    RAL_LORA_BW_010_KHZ,   // BW 1 -> 10.42 kHz
    RAL_LORA_BW_015_KHZ,   // BW 2 -> 15.63 kHz
    RAL_LORA_BW_020_KHZ,   // BW 3 -> 20.83 kHz
    RAL_LORA_BW_031_KHZ,   // BW 4 -> 31.25 kHz
    RAL_LORA_BW_041_KHZ,   // BW 5 -> 41.67 kHz
    RAL_LORA_BW_062_KHZ,   // BW 6 -> 62.5 kHz
    RAL_LORA_BW_125_KHZ,   // BW 7 -> 125 kHz (default for SX1262)
    RAL_LORA_BW_250_KHZ,   // BW 8 -> 250 kHz
    RAL_LORA_BW_500_KHZ    // BW 9 -> 500 kHz
};


/**
 * @brief Get the lora bw from user value object
 * 
 * @param user_value 
 * @return ral_lora_bw_t 
 */
ral_lora_bw_t get_lora_bw_from_user_value(uint8_t user_value)
{
    if (user_value >= sizeof(BW_MAP) / sizeof(BW_MAP[0]))
    {
        return RAL_LORA_BW_125_KHZ;
    }

    return BW_MAP[user_value];
}


ral_lora_cr_t get_lora_cr_from_user_value(uint8_t user_value)
{
	switch (user_value)
	{
		case 45:
			return RAL_LORA_CR_4_5;
		case 46:
			return RAL_LORA_CR_4_6;
		case 47:
			return RAL_LORA_CR_4_7;
		case 48:
			return RAL_LORA_CR_4_8;
		default:
			return RAL_LORA_CR_4_5; // Default to 4/5 if invalid value
	}
}


/**
 * @brief Operace s SX1262 selhala. RF task po zpracovani zpravy radio obnovi
 *        a nahlasi +RADIO:ERROR.
 */
static void _ru_fault(radio_context_t *ctx, const char *operation)
{
	(void)operation;	// jen pro log, ktery muze byt vypnuty
	LOG_INFO("Radio fault: %s", operation);
	if (ctx->rfConfig.lastMode == RF_MODE_TX)
	{
		ctx->txInterrupted = true;	// paket dostane +TX:BUSY z obnovy radia
	}
	ctx->radio_fault = true;
	ctx->rfConfig.lastMode = RF_MODE_IDLE;
}

static void _ru_deadline_set(radio_deadline_t *deadline, uint32_t delay_ms)
{
	// 64-bit: pdMS_TO_TICKS overflows for very long transmissions (SF12, long
	// preamble). Half the tick range keeps the signed due-time comparison valid.
	uint64_t ticks64 = ((uint64_t)delay_ms * configTICK_RATE_HZ) / 1000u;
	TickType_t ticks = (ticks64 > (UINT32_MAX / 2u)) ? (TickType_t)(UINT32_MAX / 2u) : (TickType_t)ticks64;

	deadline->due = xTaskGetTickCount() + ((ticks == 0) ? 1 : ticks);
	deadline->active = true;
}

static void _ru_deadline_clear(radio_deadline_t *deadline)
{
	deadline->active = false;
}

static bool _ru_deadline_due(const radio_deadline_t *deadline, TickType_t now)
{
	return deadline->active && (int32_t)(now - deadline->due) >= 0;
}

/**
 * @brief Prave se vysila paket a ceka se na jeho TX_DONE.
 */
bool ru_radio_is_sending_packet(radio_context_t *ctx)
{
	return ctx->rfConfig.lastMode == RF_MODE_TX;
}

/**
 * @brief Vlastni vysilani obsazuje kanal (paket nebo nosna).
 */
static bool _ru_is_transmitting(radio_context_t *ctx)
{
	return ctx->rfConfig.lastMode == RF_MODE_TX || ctx->rfConfig.lastMode == RF_MODE_TX_CW;
}

/**
 * @brief Jiny prikaz prerusuje vysilani paketu: paket dostane +TX:BUSY,
 *        aby kazdy prijaty pozadavek mel prave jeden vysledek. Na radio nesaha.
 */
void ru_radio_cancel_tx(radio_context_t *ctx)
{
	dataQueue_t txm;

	if (!ru_radio_is_sending_packet(ctx))
	{
		return;
	}

	_ru_deadline_clear(&ctx->txTimeout);
	ctx->rfConfig.lastMode = RF_MODE_IDLE;

	memset(&txm, 0, sizeof(txm));
	txm.cmd = CMD_MAIN_RF_TX_BUSY;
	MT_SendDataToMainTask(&txm, portMAX_DELAY);
}

/**
 * @brief Jak dlouho smi RF task cekat na dalsi zpravu (nejblizsi termin).
 */
TickType_t ru_radio_next_wait(radio_context_t *ctx)
{
	const radio_deadline_t *deadlines[] = { &ctx->txTimeout, &ctx->lbt.timer };
	TickType_t now = xTaskGetTickCount();
	TickType_t wait = portMAX_DELAY;

	for (size_t i = 0; i < sizeof(deadlines) / sizeof(deadlines[0]); i++)
	{
		if (deadlines[i]->active)
		{
			int32_t remaining = (int32_t)(deadlines[i]->due - now);
			TickType_t ticks = (remaining > 0) ? (TickType_t)remaining : 0;
			if (ticks < wait)
			{
				wait = ticks;
			}
		}
	}
	return wait;
}

/**
 * @brief Je DIO1 aktivni? Zachyti preruseni, jehoz zprava se ztratila.
 */
bool ru_radio_irq_pin_active(radio_context_t *ctx)
{
	return HAL_GPIO_ReadPin(ctx->rfConfig.radioHal.pin_DIO1.port,
	                        ctx->rfConfig.radioHal.pin_DIO1.pin) == GPIO_PIN_SET;
}

/**
 * @brief 
 * 
 * @param ctx 
 */
void ru_sx1262_assign( radio_context_t	*ctx)
{
	ctx->rfConfig.radioHal.TCXO_is_used = RF_USE_TCXO;

	ctx->rfConfig.radioHal.AtomicActionEnter=vPortEnterCritical;
	ctx->rfConfig.radioHal.AtomicActionExit=vPortExitCritical;
#ifdef __ZEPHYR__
    ctx->rfConfig.radioHal.pin_BUSY.port = &platform_radio_busy;
    ctx->rfConfig.radioHal.pin_BUSY.pin = 1;
    ctx->rfConfig.radioHal.pin_RESET.port = &platform_radio_reset;
    ctx->rfConfig.radioHal.pin_RESET.pin = 1;
    ctx->rfConfig.radioHal.pin_DIO1.port = &platform_radio_dio1;
    ctx->rfConfig.radioHal.pin_DIO1.pin = 1;
    ctx->rfConfig.radioHal.pin_NSS.port = &platform_radio_nss;
    ctx->rfConfig.radioHal.pin_NSS.pin = 1;
    ctx->rfConfig.radioHal.pin_RF_SWITCH_1.port = &platform_radio_rf_sw;
    ctx->rfConfig.radioHal.pin_RF_SWITCH_1.pin = 1;
    ctx->rfConfig.radioHal.DIO2_AS_RF_SWITCH =
        DT_PROP_OR(DT_NODELABEL(sx1262), dio2_as_rf_switch, false);
#else
	ctx->rfConfig.radioHal.pin_BUSY.port=SX1262_BUSY_GPIO_Port;
	ctx->rfConfig.radioHal.pin_BUSY.pin=SX1262_BUSY_Pin;
	ctx->rfConfig.radioHal.pin_RESET.port=SX1262_RESET_GPIO_Port;
	ctx->rfConfig.radioHal.pin_RESET.pin=SX1262_RESET_Pin;
	ctx->rfConfig.radioHal.pin_DIO1.port=SX1262_DIO1_GPIO_Port;
	ctx->rfConfig.radioHal.pin_DIO1.pin=SX1262_DIO1_Pin;
	ctx->rfConfig.radioHal.pin_NSS.port=SX1262_NSS_GPIO_Port;
	ctx->rfConfig.radioHal.pin_NSS.pin=SX1262_NSS_Pin;
	ctx->rfConfig.radioHal.pin_RF_SWITCH_1.port=SX1262_RF_SW_GPIO_Port;
	ctx->rfConfig.radioHal.pin_RF_SWITCH_1.pin=SX1262_RF_SW_Pin;
	ctx->rfConfig.radioHal.DIO2_AS_RF_SWITCH=true;
#endif
	ctx->rfConfig.radioHal.pin_RF_SWITCH_2.port=0;
	ctx->rfConfig.radioHal.pin_RF_SWITCH_2.pin=0;
	ctx->rfConfig.radioHal.target=&hspi1;
	//ctx->rfConfig.radioHal.AtomicActionEnter=vTaskSuspendAll;
	//ctx->rfConfig.radioHal.AtomicActionExit=xTaskResumeAll;

	/* config rx */
	ctx->rfConfig.loraParam_rx.mod_params.bw=RF_RX_BW;
	ctx->rfConfig.loraParam_rx.mod_params.cr=RF_RX_CODERATE;
	ctx->rfConfig.loraParam_rx.mod_params.ldro=0;
	ctx->rfConfig.loraParam_rx.mod_params.sf=RF_RX_SF;
	ctx->rfConfig.loraParam_rx.output_pwr_in_dbm = 0;
	ctx->rfConfig.loraParam_rx.rf_freq_in_hz=RF_RX_FREQUENCY;
	ctx->rfConfig.loraParam_rx.pkt_params.crc_is_on=RF_RX_CRC_ON;
	ctx->rfConfig.loraParam_rx.pkt_params.header_type=RAL_LORA_PKT_EXPLICIT;
	ctx->rfConfig.loraParam_rx.pkt_params.invert_iq_is_on=RF_RX_IQ_INVERT;
	ctx->rfConfig.loraParam_rx.pkt_params.preamble_len_in_symb=8;
	ctx->rfConfig.loraParam_rx.pkt_params.pld_len_in_bytes = RF_RX_PACKET_LEN;
	ctx->rfConfig.loraParam_rx.sync_word = 0x12;	
	ctx->rfConfig.loraParam_rx.symb_nb_timeout = 0;	// kontinualni RX bez symbolove pojistky

	/* config tx */
	ctx->rfConfig.loraParam_tx.mod_params.bw=RF_TX_BW;
	ctx->rfConfig.loraParam_tx.mod_params.cr=RF_TX_CODERATE;
	ctx->rfConfig.loraParam_tx.mod_params.ldro=0;
	ctx->rfConfig.loraParam_tx.mod_params.sf=RF_TX_SF;
	ctx->rfConfig.loraParam_tx.output_pwr_in_dbm = RF_TX_POWER;
	ctx->rfConfig.loraParam_tx.rf_freq_in_hz=RF_TX_FREQUENCY;
	ctx->rfConfig.loraParam_tx.pkt_params.crc_is_on=RF_TX_CRC_ON;
	ctx->rfConfig.loraParam_tx.pkt_params.header_type=RAL_LORA_PKT_EXPLICIT;
	ctx->rfConfig.loraParam_tx.pkt_params.invert_iq_is_on=RF_TX_IQ_INVERT;
	ctx->rfConfig.loraParam_tx.pkt_params.preamble_len_in_symb=8;
	ctx->rfConfig.loraParam_tx.pkt_params.pld_len_in_bytes = 1;
	ctx->rfConfig.loraParam_tx.sync_word = 0x12;	
	ctx->rfConfig.loraParam_tx.symb_nb_timeout = 0;


	ctx->rfConfig.ralf = ( ralf_t ) RALF_SX126X_INSTANTIATE( &ctx->rfConfig.radioHal );

	//Dorji module must have SW pin always high - we do it in init
	if(ctx->rfConfig.radioHal.pin_RF_SWITCH_1.port != NULL)		HAL_GPIO_WritePin(ctx->rfConfig.radioHal.pin_RF_SWITCH_1.port, ctx->rfConfig.radioHal.pin_RF_SWITCH_1.pin, GPIO_PIN_SET);

}

/**
 * @brief 
 * 
 * @param ctx 
 * @return true 
 * @return false 
 */
bool ru_radioInit(radio_context_t *ctx)
{
	ral_status_t ret=RAL_STATUS_OK;
	ral_t* ral;
	ralf_t* ralf;
	ral = &ctx->rfConfig.ralf.ral;
	ralf = &ctx->rfConfig.ralf;	

	ret+=ral_reset(ral);
	ret+=ral_wakeup(ral);
	ret+=ral_init(ral);
	ret+=ralf_setup_lora(ralf, &ctx->rfConfig.loraParam_rx);
	ret+=ral_set_standby(ral, RAL_STANDBY_CFG_RC);

	ret+=ral_set_dio_irq_params(ral, RAL_IRQ_ALL); //RAL_IRQ_TX_DONE | RAL_IRQ_RX_DONE | RAL_IRQ_RX_CRC_ERROR);
	ret+=ral_clear_irq_status(ral, RAL_IRQ_ALL);
	ret+=ral_set_rx_tx_fallback_mode(ral, RAL_FALLBACK_STDBY_RC);

	if(ret!=RAL_STATUS_OK) return false;

	/* zkouska pripojeni */
	uint8_t read = 0;
	if (ral_read_reg(ral, 0x08AC, &read, 1) != RAL_STATUS_OK || read != 0x94)
	{
		return false;
	}

	if(ral_set_standby(ral,RAL_STANDBY_CFG_RC)!=RAL_STATUS_OK) return false;

	//ru_read_all_regs(ctx);

#ifdef __ZEPHYR__
    if (platform_radio_irq_enable() != 0)
    {
        return false;
    }
#else
	HAL_NVIC_DisableIRQ(RF_DIO1_NVIC);
	HAL_NVIC_ClearPendingIRQ(RF_DIO1_NVIC);

	// disable irq
	CLEAR_BIT(EXTI->IMR, RF_DIO1_EXTI_LINE);
	// clear irq flag
	WRITE_REG(EXTI->PR, RF_DIO1_EXTI_LINE);
	// enable irq
	SET_BIT(EXTI->IMR, RF_DIO1_EXTI_LINE);

	HAL_NVIC_EnableIRQ(RF_DIO1_NVIC);
#endif

	ctx->rfConfig.lastMode = RF_MODE_IDLE;
	return true;

}



/**
 * @brief 
 * 
 * @param loraParam 
 * @return true 
 * @return false 
 */
bool ru_load_radio_config_tx(ralf_params_lora_t *loraParam)
{	
	uint8_t bw;
	uint8_t cr;
	uint8_t ldro;
	NVMA_Get_LR_CRC_TX((uint8_t*)&loraParam->pkt_params.crc_is_on);
	NVMA_Get_LR_HeaderMode_TX(&loraParam->pkt_params.header_type);
	NVMA_Get_LR_TX_IQ((uint8_t*)&loraParam->pkt_params.invert_iq_is_on);
	NVMA_Get_LR_PreamSize_TX(&loraParam->pkt_params.preamble_len_in_symb);
	NVMA_Get_LR_TX_SF(&loraParam->mod_params.sf);

	NVMA_Get_LR_TX_CR(&cr);
	cr = get_lora_cr_from_user_value(cr);
	loraParam->mod_params.cr = cr;

	NVMA_Get_LR_Freq_TX(&loraParam->rf_freq_in_hz);
	NVMA_Get_LR_TX_Power((uint8_t *)&loraParam->output_pwr_in_dbm);

	NVMA_Get_LR_TX_BW(&bw);
	bw = get_lora_bw_from_user_value(bw);
	loraParam->mod_params.bw = bw;

	// LDRO: 0=off, 1=on, 2=auto
	NVMA_Get_LR_TX_LDRO(&ldro);
	if (ldro == 2) {
		// Auto: compute based on SF and BW
		loraParam->mod_params.ldro = ral_compute_lora_ldro(loraParam->mod_params.sf, loraParam->mod_params.bw);
	} else {
		loraParam->mod_params.ldro = ldro;
	}

	NVMA_Get_LR_SyncWord_TX((uint8_t *)&loraParam->sync_word);
	
	return true;
}

/**
 * @brief Calculate Time on Air for TX packet from NVMA settings
 * 
 * @param packetSize Size of packet in bytes
 * @return uint32_t Time on air in milliseconds
 */
uint32_t ru_calculate_toa_ms(uint8_t packetSize)
{
	ralf_params_lora_t loraParam;
	memset(&loraParam, 0, sizeof(loraParam));
	
	loraParam.pkt_params.pld_len_in_bytes = packetSize;
	ru_load_radio_config_tx(&loraParam);
	
	return ral_sx126x_get_lora_time_on_air_in_ms(&loraParam.pkt_params, &loraParam.mod_params);
}

/**
 * @brief Convert ral_lora_bw_t to sx126x_lora_bw_t
 * 
 * @param ral_bw RAL bandwidth value
 * @return sx126x_lora_bw_t SX126x bandwidth value
 */
static inline sx126x_lora_bw_t ru_convert_ral_to_sx126x_bw( ral_lora_bw_t ral_bw )
{
	switch( ral_bw )
	{
	case RAL_LORA_BW_007_KHZ:
		return SX126X_LORA_BW_007;
	case RAL_LORA_BW_010_KHZ:
		return SX126X_LORA_BW_010;
	case RAL_LORA_BW_015_KHZ:
		return SX126X_LORA_BW_015;
	case RAL_LORA_BW_020_KHZ:
		return SX126X_LORA_BW_020;
	case RAL_LORA_BW_031_KHZ:
		return SX126X_LORA_BW_031;
	case RAL_LORA_BW_041_KHZ:
		return SX126X_LORA_BW_041;
	case RAL_LORA_BW_062_KHZ:
		return SX126X_LORA_BW_062;
	case RAL_LORA_BW_125_KHZ:
		return SX126X_LORA_BW_125;
	case RAL_LORA_BW_250_KHZ:
		return SX126X_LORA_BW_250;
	case RAL_LORA_BW_500_KHZ:
		return SX126X_LORA_BW_500;
	default:
		return ( sx126x_lora_bw_t ) 0xFF;  // Invalid value
	}
}

/**
 * @brief Calculate Symbol Time from current TX settings
 * 
 * @return uint32_t Symbol time in microseconds
 */
uint32_t ru_calculate_symbol_time_us(void)
{
	ralf_params_lora_t loraParam;
	memset(&loraParam, 0, sizeof(loraParam));
	
	ru_load_radio_config_tx(&loraParam);
	
	sx126x_lora_bw_t sx126x_bw = ru_convert_ral_to_sx126x_bw( loraParam.mod_params.bw );
	return sx126x_get_lora_symbol_time_us( sx126x_bw, loraParam.mod_params.sf );
}

bool ru_load_radio_config_rx(ralf_params_lora_t *loraParam)
{	
	uint8_t bw;
	uint8_t cr;
	uint8_t ldro;
	uint8_t pldlen;

	NVMA_Get_LR_CRC_RX((uint8_t*)&loraParam->pkt_params.crc_is_on);
	NVMA_Get_LR_HeaderMode_RX((uint8_t*)&loraParam->pkt_params.header_type);
	NVMA_Get_LR_RX_IQ((uint8_t*)&loraParam->pkt_params.invert_iq_is_on);
	NVMA_Get_LR_PreamSize_RX(&loraParam->pkt_params.preamble_len_in_symb);
	NVMA_Get_LR_RX_SF((uint8_t*)&loraParam->mod_params.sf);
	
	NVMA_Get_LR_RX_CR(&cr);
	cr = get_lora_cr_from_user_value(cr);
	loraParam->mod_params.cr = cr;

	NVMA_Get_LR_Freq_RX(&loraParam->rf_freq_in_hz);

	NVMA_Get_LR_RX_BW(&bw);
	bw = get_lora_bw_from_user_value(bw);
	loraParam->mod_params.bw = bw;

	// LDRO: 0=off, 1=on, 2=auto
	NVMA_Get_LR_RX_LDRO(&ldro);
	if (ldro == 2) {
		// Auto: compute based on SF and BW
		loraParam->mod_params.ldro = ral_compute_lora_ldro(loraParam->mod_params.sf, loraParam->mod_params.bw);
	} else {
		loraParam->mod_params.ldro = ldro;
	}

	// Payload length for implicit header mode
	// In implicit mode, RX must know expected payload length (not sent in header)
	NVMA_Get_LR_RX_PldLen(&pldlen);
	if (loraParam->pkt_params.header_type == RAL_LORA_PKT_IMPLICIT && pldlen > 0) {
		loraParam->pkt_params.pld_len_in_bytes = pldlen;
	} else {
		// Explicit mode or pldlen=0: use max buffer size
		loraParam->pkt_params.pld_len_in_bytes = RF_RX_PACKET_LEN;
	}

	NVMA_Get_LR_SyncWord_RX((uint8_t *)&loraParam->sync_word);
	
	return true;
}

/**
 * @brief 
 * 
 * @param standbyMode 
 * @param ctx 
 * @return true 
 * @return false 
 */
bool ru_radioCleanAndStandby(ral_standby_cfg_t standbyMode, radio_context_t *ctx)
{
	ral_t* ral;
	ral = &ctx->rfConfig.ralf.ral;

	ral_status_t ret = RAL_STATUS_OK;

	ctx->rfConfig.lastMode = RF_MODE_IDLE;
	_ru_deadline_clear(&ctx->txTimeout);
	ret += ral_set_standby(ral, standbyMode);

	ru_radio_rfSwitch(false,ctx);

	ret += ral_clear_irq_status(ral, RAL_IRQ_ALL);

	if (ret != RAL_STATUS_OK)
	{
		_ru_fault(ctx, "standby");
		return false;
	}
	return true;
}


/*
 *
 */
bool ru_radioCleanAndSleep( bool onlySleep, radio_context_t *ctx)
{
	ral_t* ral;
	ral = &ctx->rfConfig.ralf.ral;

	ctx->rfConfig.lastMode = RF_MODE_IDLE;
	ral_set_standby(ral, RAL_STANDBY_CFG_RC);

	ru_radio_rfSwitch(false,ctx);
	if(onlySleep)	return true;

	ral_clear_irq_status(ral, RAL_IRQ_ALL);
	ral_set_sleep(ral, RAL_STANDBY_CFG_RC);

	return true;
}


/**
 * @brief 
 * 
 * @param data 
 * @param size 
 * @param ctx 
 * @return true 
 * @return false 
 */
bool ru_radio_send_packet(uint8_t *data, uint8_t size, radio_context_t	*ctx)
{
	ral_t* ral;
	ralf_t* ralf;
	ral_status_t ret = RAL_STATUS_OK;

	ralf = &ctx->rfConfig.ralf;	
	ral = &ctx->rfConfig.ralf.ral;

	ret += ral_set_dio_irq_params(ral, RAL_IRQ_TX_DONE );

	ctx->rfConfig.loraParam_tx.pkt_params.pld_len_in_bytes = size;
	ru_load_radio_config_tx(&ctx->rfConfig.loraParam_tx);

	ret += ralf_setup_lora(ralf, &ctx->rfConfig.loraParam_tx);

	LOG_INFO("TX params: Freq: %lu Hz, SF: %d, BW: %d, CR: %d/%d, Preamble: %d symb, CRC: %s, IQ Inv: %s",
		ctx->rfConfig.loraParam_tx.rf_freq_in_hz,
		ctx->rfConfig.loraParam_tx.mod_params.sf,
		ctx->rfConfig.loraParam_tx.mod_params.bw,
		(ctx->rfConfig.loraParam_tx.mod_params.cr + 4),
		4,
		ctx->rfConfig.loraParam_tx.pkt_params.preamble_len_in_symb,
		ctx->rfConfig.loraParam_tx.pkt_params.crc_is_on ? "ON" : "OFF",
		ctx->rfConfig.loraParam_tx.pkt_params.invert_iq_is_on ? "ON" : "OFF"
	);

	ret += ral_set_pkt_payload(ral, data, size);
	if (ret != RAL_STATUS_OK)
	{
		ctx->txInterrupted = true;
		_ru_fault(ctx, "TX setup");
		return false;
	}

	ru_radio_rfSwitch(true,ctx);
	if (ral_set_tx(ral) != RAL_STATUS_OK)
	{
		ctx->txInterrupted = true;
		_ru_fault(ctx, "TX start");
		return false;
	}

	ctx->rfConfig.lastMode = RF_MODE_TX;

	// Pojistka: bez TX_DONE by host na vysledek cekal navzdy
	uint32_t toa_ms = ral_sx126x_get_lora_time_on_air_in_ms(&ctx->rfConfig.loraParam_tx.pkt_params,
	                                                        &ctx->rfConfig.loraParam_tx.mod_params);
	_ru_deadline_set(&ctx->txTimeout, toa_ms + toa_ms / 10u + RF_TX_TIMEOUT_MARGIN_MS);

	return true;
}

/**
 * @brief 
 * 
 * @param tx 
 * @param ctx 
 */
void ru_radio_rfSwitch(bool tx,radio_context_t	*ctx)
{

	//Dorji module must have SW pin always high - we already do it in init
	return;
	//if(ctx->rfConfig.radioHal.pin_RF_SWITCH_1.port != NULL)		HAL_GPIO_WritePin(ctx->rfConfig.radioHal.pin_RF_SWITCH_1.port, ctx->rfConfig.radioHal.pin_RF_SWITCH_1.pin, GPIO_PIN_SET);

	if(tx == true)
	{	
		if(ctx->rfConfig.radioHal.pin_RF_SWITCH_1.port != NULL)		HAL_GPIO_WritePin(ctx->rfConfig.radioHal.pin_RF_SWITCH_1.port, ctx->rfConfig.radioHal.pin_RF_SWITCH_1.pin, GPIO_PIN_SET);
		if(ctx->rfConfig.radioHal.pin_RF_SWITCH_2.port != NULL)		HAL_GPIO_WritePin(ctx->rfConfig.radioHal.pin_RF_SWITCH_2.port, ctx->rfConfig.radioHal.pin_RF_SWITCH_2.pin, GPIO_PIN_SET);
	}
	else
	{
		if(ctx->rfConfig.radioHal.pin_RF_SWITCH_1.port != NULL)	 HAL_GPIO_WritePin(ctx->rfConfig.radioHal.pin_RF_SWITCH_1.port, ctx->rfConfig.radioHal.pin_RF_SWITCH_1.pin, GPIO_PIN_RESET);
		if(ctx->rfConfig.radioHal.pin_RF_SWITCH_2.port != NULL)   HAL_GPIO_WritePin(ctx->rfConfig.radioHal.pin_RF_SWITCH_2.port, ctx->rfConfig.radioHal.pin_RF_SWITCH_2.pin, GPIO_PIN_RESET);
	}

}


/**
 * @brief 
 * 
 * @param ctx 
 */
bool ru_radio_start_rx(radio_context_t	*ctx)
{
	ral_t* ral;
	ralf_t* ralf;
	ral_status_t ret=RAL_STATUS_OK;
	ral = &ctx->rfConfig.ralf.ral;
	ralf = &ctx->rfConfig.ralf;

	if (!ru_radioCleanAndStandby(RAL_STANDBY_CFG_XOSC, ctx))
	{
		return false;
	}

	ru_load_radio_config_rx(&ctx->rfConfig.loraParam_rx);

	// log all rx params
	LOG_INFO("RX params: Freq: %lu Hz, SF: %d, BW: %d, CR: %d/%d, Preamble: %d symb, CRC: %s, IQ Inv: %s",
		ctx->rfConfig.loraParam_rx.rf_freq_in_hz,
		ctx->rfConfig.loraParam_rx.mod_params.sf,
		ctx->rfConfig.loraParam_rx.mod_params.bw,
		(ctx->rfConfig.loraParam_rx.mod_params.cr + 4),
		4,
		ctx->rfConfig.loraParam_rx.pkt_params.preamble_len_in_symb,
		ctx->rfConfig.loraParam_rx.pkt_params.crc_is_on ? "ON" : "OFF",
		ctx->rfConfig.loraParam_rx.pkt_params.invert_iq_is_on ? "ON" : "OFF"
	);

	ret += ralf_setup_lora(ralf, &ctx->rfConfig.loraParam_rx);
	ret += ral_set_dio_irq_params(ral, RAL_IRQ_RX_DONE | RAL_IRQ_RX_TIMEOUT | RAL_IRQ_RX_CRC_ERROR);
	ret += ral_cfg_rx_boosted(ral, true);
	ret += ral_set_rx(ral, RAL_RX_TIMEOUT_CONTINUOUS_MODE);

	if (ret != RAL_STATUS_OK)
	{
		_ru_fault(ctx, "RX start");
		return false;
	}

	ctx->rfConfig.lastMode = RF_MODE_RX;
	return true;
}


/* ------------------------------------------------------------------------- */
/* LBT - CAD pred vysilanim                                                  */
/*                                                                           */
/* CAD (parametry TX, CAD_ONLY) -> volno    -> TX                            */
/*                              -> obsazeno -> RX + nahodny backoff -> CAD   */
/*                                          -> deadline -> TX nebo +TX:BUSY  */
/*                                                                           */
/* Samostatny CAD (AT+RF_CAD) pouziva stejne parametry i pojistku,           */
/* vysledek jen nahlasi (+CAD:FREE/BUSY/ERROR) a vrati radio do RX.          */
/* ------------------------------------------------------------------------- */

#define LBT_CAD_DET_MIN				10		// AN1200.48: pro vsechna SF
#define LBT_CAD_TIMEOUT_MARGIN_MS	20		// rezerva pojistky proti ztracenemu CAD_DONE

typedef struct
{
	uint8_t					det_peak;
	ral_lora_cad_symbs_t	symb_nb;
} lbt_cad_cfg_t;

// AN1200.48 Table 1 (BW 125 kHz), index = SF7..SF12
static const lbt_cad_cfg_t LBT_CAD_CFG_125[] = {
	{ 22, RAL_LORA_CAD_02_SYMB },
	{ 22, RAL_LORA_CAD_02_SYMB },
	{ 23, RAL_LORA_CAD_04_SYMB },
	{ 24, RAL_LORA_CAD_04_SYMB },
	{ 25, RAL_LORA_CAD_04_SYMB },
	{ 28, RAL_LORA_CAD_04_SYMB },
};

// AN1200.48 Table 43 (BW 500 kHz), SF12 peak 28 podle Tables 65-67
static const lbt_cad_cfg_t LBT_CAD_CFG_500[] = {
	{ 21, RAL_LORA_CAD_04_SYMB },
	{ 22, RAL_LORA_CAD_04_SYMB },
	{ 22, RAL_LORA_CAD_04_SYMB },
	{ 23, RAL_LORA_CAD_04_SYMB },
	{ 25, RAL_LORA_CAD_04_SYMB },
	{ 28, RAL_LORA_CAD_08_SYMB },
};

/**
 * @brief Parametry CAD podle SF a BW. SF5/SF6 a ostatni BW AN nemeri,
 *        pouzije se nejblizsi SF a tabulka 125 kHz.
 */
static const lbt_cad_cfg_t *_lbt_get_cad_cfg(ral_lora_sf_t sf, ral_lora_bw_t bw)
{
	const lbt_cad_cfg_t *table = (bw == RAL_LORA_BW_500_KHZ) ? LBT_CAD_CFG_500 : LBT_CAD_CFG_125;

	if (sf < RAL_LORA_SF7)  sf = RAL_LORA_SF7;
	if (sf > RAL_LORA_SF12) sf = RAL_LORA_SF12;

	return &table[sf - RAL_LORA_SF7];
}

/**
 * @brief Pseudonahodne cislo pro backoff. Seed z UID, aby dva dongly nemely stejnou sekvenci.
 *        Radiovy RNG nepouzivame, protoze by prerusil aktualni mod radia.
 */
static uint32_t _lbt_random(void)
{
	static uint32_t state = 0;

	if (state == 0)
	{
		state = HAL_GetUIDw0() ^ HAL_GetUIDw1() ^ HAL_GetUIDw2() ^ HAL_GetTick();
		if (state == 0) state = 1;
	}

	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;

	return state;
}

/**
 * @brief Nacte TX konfiguraci a spocita delku CAD.
 *        Podle AN1200.48 trva CAD priblizne o 0.6-0.85 symbolu dele, nez je nastaveno.
 *        Pri LBT se nahrava i delka paketu, samostatny CAD necha posledni hodnotu.
 */
static const lbt_cad_cfg_t *_lbt_load_tx_config(radio_context_t *ctx)
{
	const lbt_cad_cfg_t *cfg;
	ralf_params_lora_t *tx = &ctx->rfConfig.loraParam_tx;

	if (ctx->lbt.pkt != NULL)
	{
		tx->pkt_params.pld_len_in_bytes = ctx->lbt.pkt->size;
	}
	ru_load_radio_config_tx(tx);

	cfg = _lbt_get_cad_cfg(tx->mod_params.sf, tx->mod_params.bw);

	ctx->lbt.tcad_ms = (((1u << cfg->symb_nb) + 1u) * ru_calculate_symbol_time_us()) / 1000u;
	if (ctx->lbt.tcad_ms == 0) ctx->lbt.tcad_ms = 1;

	return cfg;
}

static void _lbt_arm_timer(radio_context_t *ctx, uint32_t delay_ms)
{
	_ru_deadline_set(&ctx->lbt.timer, delay_ms);
}

/**
 * @brief Ukonci LBT a uvolni paket. Na radio nesaha.
 */
static void _lbt_release(radio_context_t *ctx)
{
	_ru_deadline_clear(&ctx->lbt.timer);

	vPortFree(ctx->lbt.pkt->packet);
	vPortFree(ctx->lbt.pkt);
	ctx->lbt.pkt = NULL;
}

static void _lbt_report_busy(void)
{
	dataQueue_t txm;

	txm.cmd = CMD_MAIN_RF_TX_BUSY;
	txm.ptr = NULL;
	MT_SendDataToMainTask(&txm, portMAX_DELAY);
}

static void _lbt_transmit(radio_context_t *ctx)
{
	packet_info_t *pkt = ctx->lbt.pkt;

	if (!ru_radioCleanAndStandby(RAL_STANDBY_CFG_XOSC, ctx))
	{
		ctx->txInterrupted = true;
	}
	else if (ru_radio_send_packet(pkt->packet, pkt->size, ctx))
	{
		HW_LED_RF_EVENT_ON();
		osTimerStart(ctx->timers.rfEventLedTimer.timer, pdMS_TO_TICKS(RF_EVENT_LED_TIMEOUT_MS));
		LOG_INFO("LBT TX: %d B", pkt->size);
	}
	// Pri chybe dostane paket +TX:BUSY z obnovy radia (txInterrupted)
	_lbt_release(ctx);
}

/**
 * @brief Spusti CAD s parametry TX. Stejny timer hlida i ztraceny CAD_DONE
 *        a chybu SPI (LBT: obsazeny kanal, samostatny CAD: +CAD:ERROR).
 *
 * @param mode RF_MODE_LBT_CAD nebo RF_MODE_CAD (samostatny CAD)
 */
static void _lbt_start_cad(radio_context_t *ctx, radio_modes_e mode)
{
	ral_t *ral = &ctx->rfConfig.ralf.ral;
	ralf_t *ralf = &ctx->rfConfig.ralf;
	ral_status_t ret = RAL_STATUS_OK;
	ral_lora_cad_params_t cadPar;
	const lbt_cad_cfg_t *cfg;

	if (!ru_radioCleanAndStandby(RAL_STANDBY_CFG_RC, ctx))
	{
		return;		// obnova radia ukonci LBT paket s +TX:BUSY
	}

	// Backoff prepina radio na RX parametry, TX konfigurace se musi nahrat pri kazdem pokusu
	cfg = _lbt_load_tx_config(ctx);

	cadPar.cad_symb_nb = cfg->symb_nb;
	cadPar.cad_det_peak_in_symb = cfg->det_peak;
	cadPar.cad_det_min_in_symb = LBT_CAD_DET_MIN;
	cadPar.cad_exit_mode = RAL_LORA_CAD_ONLY;
	cadPar.cad_timeout_in_ms = 0;

	ctx->rfConfig.lastMode = mode;

	ret += ralf_setup_lora(ralf, &ctx->rfConfig.loraParam_tx);
	ret += ral_set_dio_irq_params(ral, RAL_IRQ_CAD_DONE | RAL_IRQ_CAD_OK);
	ret += ral_set_lora_cad_params(ral, &cadPar);
	ret += ral_set_lora_cad(ral);

	if (ret != RAL_STATUS_OK)
	{
		_ru_fault(ctx, "CAD start");	// obnova radia ukonci LBT paket s +TX:BUSY
		return;
	}

	_lbt_arm_timer(ctx, 2u * ctx->lbt.tcad_ms + LBT_CAD_TIMEOUT_MARGIN_MS);
}

/**
 * @brief Pocka nahodnou dobu v RX, aby se prijal i paket, ktery obsadil kanal.
 *
 * @param remaining_ms cas, po ktery lze jeste zahajit dalsi CAD (> 0)
 */
static void _lbt_backoff(radio_context_t *ctx, uint32_t remaining_ms)
{
	uint32_t high = ru_calculate_toa_ms(ctx->lbt.pkt->size);
	uint32_t low = ctx->lbt.tcad_ms;

	if (high < low) high = low;
	if (high > remaining_ms) high = remaining_ms;
	if (low > high) low = high;

	// Probihajici vlastni vysilani neprerusujeme, RX zapne jeho TX_DONE
	if (!_ru_is_transmitting(ctx))
	{
		ru_radio_start_rx(ctx);
	}

	_lbt_arm_timer(ctx, low + (_lbt_random() % (high - low + 1u)));
}

/**
 * @brief Nejpozdejsi start TX: deadline plus jeden CAD, ktery smi zacit
 *        nejpozdeji v deadlinu (max_ms = 0 tak povoli prave jeden CAD).
 */
static bool _lbt_tx_window_open(radio_context_t *ctx)
{
	TickType_t latest = ctx->lbt.deadline + pdMS_TO_TICKS(ctx->lbt.tcad_ms + LBT_CAD_TIMEOUT_MARGIN_MS);
	return (int32_t)(latest - xTaskGetTickCount()) >= 0;
}

/**
 * @brief Kanal je obsazeny: dalsi pokus, nebo konecne rozhodnuti po deadlinu.
 */
static void _lbt_on_busy(radio_context_t *ctx)
{
	// Dalsi CAD musi skoncit do deadlinu, proto odecitame jeho delku
	int32_t remaining_ms = (int32_t)(ctx->lbt.deadline - xTaskGetTickCount()) * (int32_t)portTICK_PERIOD_MS
							- (int32_t)ctx->lbt.tcad_ms;

	if (remaining_ms > 0)
	{
		_lbt_backoff(ctx, (uint32_t)remaining_ms);
	}
	else if (ctx->lbt.tx_on_timeout)
	{
		if (ru_radio_is_sending_packet(ctx))
		{
			// Vlastni paket nerusime, LBT paket odejde hned po jeho TX_DONE
			_lbt_arm_timer(ctx, LBT_CAD_TIMEOUT_MARGIN_MS);
		}
		else
		{
			_lbt_transmit(ctx);
		}
	}
	else
	{
		_lbt_release(ctx);
		_lbt_report_busy();

		if (!_ru_is_transmitting(ctx))
		{
			ru_radio_start_rx(ctx);
		}
	}
}

static void _cad_report(uint32_t result)
{
	dataQueue_t txm;

	txm.cmd = CMD_MAIN_RF_CAD_RESULT;
	txm.data = result;
	txm.ptr = NULL;
	MT_SendDataToMainTask(&txm, portMAX_DELAY);
}

/**
 * @brief Ukonci samostatny CAD, nahlasi vysledek a vrati radio do RX.
 */
static void _cad_finish(radio_context_t *ctx, uint32_t result)
{
	_ru_deadline_clear(&ctx->lbt.timer);
	ctx->lbt.cad_only = false;

	_cad_report(result);
	ru_radio_start_rx(ctx);
}

/**
 * @brief Samostatny CAD (AT+RF_CAD) s TX parametry, nic nevysila.
 *        Vysledek prijde jako CMD_MAIN_RF_CAD_RESULT.
 *
 * @param ctx
 */
void ru_radio_cad_check(radio_context_t *ctx)
{
	if (ctx->lbt.pkt != NULL)
	{
		_cad_report(CAD_RESULT_ERROR);	// radio prave dela LBT
		return;
	}

	if (_ru_is_transmitting(ctx))
	{
		_cad_report(CAD_RESULT_BUSY);	// kanal obsazuje nase vlastni vysilani (TX/CW)
		return;
	}

	// Predchozi samostatny CAD dostane vlastni vysledek, pak zacne novy
	if (ctx->lbt.cad_only)
	{
		_cad_report(CAD_RESULT_ERROR);
	}
	ctx->lbt.cad_only = true;
	_lbt_start_cad(ctx, RF_MODE_CAD);
}

/**
 * @brief Jiny prikaz prebira radio, cekajici samostatny CAD skonci s +CAD:ERROR.
 *        Na radio nesaha.
 */
static void _cad_abort(radio_context_t *ctx)
{
	if (ctx->lbt.cad_only == false)
	{
		return;
	}

	_ru_deadline_clear(&ctx->lbt.timer);
	ctx->lbt.cad_only = false;
	_cad_report(CAD_RESULT_ERROR);
}

static void _lbt_attempt(radio_context_t *ctx)
{
	// Vlastni probihajici vysilani bereme jako obsazeny kanal
	if (_ru_is_transmitting(ctx))
	{
		_lbt_on_busy(ctx);
	}
	else
	{
		_lbt_start_cad(ctx, RF_MODE_LBT_CAD);
	}
}

/**
 * @brief Odesle paket az po overeni volneho kanalu. Vzdy prebira vlastnictvi pkt i pkt->packet.
 *
 * @param pkt           paket alokovany pres pvPortMalloc
 * @param max_delay_ms  o kolik smi byt start TX odlozen, 0 = jediny CAD
 * @param tx_on_timeout true = po deadlinu odeslat i do obsazeneho kanalu, false = +TX:BUSY
 * @param ctx
 */
void ru_radio_send_packet_lbt(packet_info_t *pkt, uint32_t max_delay_ms, bool tx_on_timeout, radio_context_t *ctx)
{
	if (ctx->lbt.pkt != NULL)
	{
		// Bezi jine LBT, druhy paket neradime
		vPortFree(pkt->packet);
		vPortFree(pkt);
		_lbt_report_busy();
		return;
	}

	ctx->lbt.pkt = pkt;
	ctx->lbt.deadline = xTaskGetTickCount() + pdMS_TO_TICKS(max_delay_ms);
	ctx->lbt.tx_on_timeout = tx_on_timeout;

	_lbt_load_tx_config(ctx);
	_lbt_attempt(ctx);
}

/**
 * @brief Vyprsel LBT termin.
 *
 * @param ctx
 */
static void _lbt_timer_event(radio_context_t *ctx)
{
	if (ctx->lbt.cad_only)
	{
		_cad_finish(ctx, CAD_RESULT_ERROR);	// CAD_DONE neprisel
		return;
	}

	if (ctx->lbt.pkt == NULL)
	{
		return;		// zpozdena zprava, LBT uz skoncilo
	}

	if (ctx->rfConfig.lastMode == RF_MODE_LBT_CAD)
	{
		_lbt_on_busy(ctx);	// CAD_DONE neprisel
	}
	else if ((int32_t)(ctx->lbt.deadline - xTaskGetTickCount()) * (int32_t)portTICK_PERIOD_MS
	         < (int32_t)ctx->lbt.tcad_ms)
	{
		_lbt_on_busy(ctx);	// novy CAD by skoncil az po max_ms (zpozdeny backoff)
	}
	else
	{
		_lbt_attempt(ctx);
	}
}

/**
 * @brief Zrusi cekajici LBT bez ohledu na tx_on_timeout. Na radio nesaha,
 *        o jeho dalsi stav se postara prikaz, ktery LBT rusi.
 *
 * @param ctx
 */
void ru_radio_lbt_abort(radio_context_t *ctx)
{
	if (ctx->lbt.pkt == NULL)
	{
		return;
	}

	_lbt_release(ctx);
	_lbt_report_busy();
}

/**
 * @brief Ukonci vsechny cekajici operace po chybe radia: preruseny a cekajici
 *        LBT paket dostanou +TX:BUSY, samostatny CAD +CAD:ERROR. Na radio nesaha.
 */
void ru_radio_abort_pending(radio_context_t *ctx)
{
	_ru_deadline_clear(&ctx->txTimeout);
	if (ctx->txInterrupted)
	{
		ctx->txInterrupted = false;
		_lbt_report_busy();		// paket, jehoz vysilani chyba prerusila
	}
	_cad_abort(ctx);
	ru_radio_lbt_abort(ctx);
	_ru_deadline_clear(&ctx->lbt.timer);
}

/**
 * @brief RF task dosel k nejblizsimu terminu (viz ru_radio_next_wait).
 */
void ru_radio_deadline_event(radio_context_t *ctx)
{
	TickType_t now = xTaskGetTickCount();

	if (_ru_deadline_due(&ctx->txTimeout, now))
	{
		_ru_deadline_clear(&ctx->txTimeout);
		if (ru_radio_is_sending_packet(ctx))
		{
			if (ru_radio_irq_pin_active(ctx))
			{
				ru_radio_process_IRQ(ctx);	// TX_DONE uz je nastaveny, jen nezpracovany
			}
			if (ru_radio_is_sending_packet(ctx))
			{
				// TX_DONE neprisel: obnova radia ukonci paket s +TX:BUSY
				_ru_fault(ctx, "TX_DONE timeout");
				return;
			}
		}
	}

	if (_ru_deadline_due(&ctx->lbt.timer, now))
	{
		_ru_deadline_clear(&ctx->lbt.timer);
		_lbt_timer_event(ctx);
	}
}


/**
 * @brief 
 * 
 * @param ctx 
 * @return radio_modes_e 
 */
radio_modes_e	ru_get_radio_last_status( radio_context_t	*ctx)
{
	return ctx->rfConfig.lastMode;
}

/**
 *
 * @param cmd
 * @param GlobalData
 * @param ReceiveData
 */
void ru_radio_process_commands(RFCommands_e cmd,radio_context_t *ctx, const dataQueue_t *rxm)
{
	ral_t* ral;
	ralf_t* ralf;
	ral = &ctx->rfConfig.ralf.ral;
	ralf = &ctx->rfConfig.ralf;
	packet_info_t *pkt;

	if (cmd != RADIO_CMD_START_CAD)
	{
		_cad_abort(ctx);
	}

	switch (cmd)
	{
		case RADIO_CMD_INIT:
			ru_radioInit(ctx);
			ru_radioCleanAndStandby(RAL_STANDBY_CFG_RC,ctx);
			break;

		case RADIO_CMD_SLEEP:
			ru_radioCleanAndSleep(false,ctx);
			//ztracime konfiguraci v sx1262!!
			break;

		case RADIO_CMD_STANDBY:
			ru_radioCleanAndStandby(RAL_STANDBY_CFG_RC,ctx);

			break;

		case RADIO_CMD_TX_CW:
		{
			ral_status_t ret = RAL_STATUS_OK;

			if (!ru_radioCleanAndStandby(RAL_STANDBY_CFG_XOSC,ctx))
			{
				break;
			}
			ru_load_radio_config_tx(&ctx->rfConfig.loraParam_tx);

			ret += ralf_setup_lora(ralf, &ctx->rfConfig.loraParam_tx);

			// Now enable TX CW mode
			ru_radio_rfSwitch(true, ctx);
			ret += ral_set_tx_cw(ral);
			if (ret != RAL_STATUS_OK)
			{
				_ru_fault(ctx, "TX CW");
				break;
			}

			HW_LED_RF_EVENT_ON();
			osTimerStart(ctx->timers.rfEventLedTimer.timer,pdMS_TO_TICKS(RF_EVENT_LED_TIMEOUT_MS));
			
			ctx->rfConfig.lastMode = RF_MODE_TX_CW;
			LOG_INFO("TX CW started at %lu Hz", ctx->rfConfig.loraParam_tx.rf_freq_in_hz);
			break;
		}

		case RADIO_CMD_SEND_UNIVERSAL_PAYLOAD_NOW:
			pkt = (packet_info_t*)rxm->ptr;
			if (!ru_radioCleanAndStandby(RAL_STANDBY_CFG_XOSC,ctx))
			{
				ctx->txInterrupted = true;
			}
			else if (ru_radio_send_packet(pkt->packet,pkt->size,ctx))
			{
				HW_LED_RF_EVENT_ON();
				osTimerStart(ctx->timers.rfEventLedTimer.timer,pdMS_TO_TICKS(RF_EVENT_LED_TIMEOUT_MS));
				LOG_INFO("RF data sent: %d B, TOA: %lu ms", pkt->size, ru_calculate_toa_ms(pkt->size));
			}

			vPortFree(pkt->packet);
			break;

		case RADIO_CMD_SEND_UNIVERSAL_PAYLOAD_LBT:	//CAD
			ru_radio_send_packet_lbt((packet_info_t*)rxm->ptr, rxm->data, rxm->tmp_bool, ctx);
			break;

		case RADIO_CMD_STOP_TX_AND_DISCARD:
			ru_radio_lbt_abort(ctx);
			break;

		case RADIO_CMD_START_RX:
			// Behem vysilani paketu RX nezapiname: po TX_DONE se RX spusti
			// s aktualni konfiguraci z NVM, takze se zmena neztrati
			if (ru_radio_is_sending_packet(ctx))
			{
				break;
			}
			if (ru_radioCleanAndStandby(RAL_STANDBY_CFG_RC,ctx))
			{
				ru_radio_start_rx(ctx);
			}
			break;

		case RADIO_CMD_START_CAD:
			ru_radio_cad_check(ctx);
			break;

		default:
			break;
	}

}

/**
 * @brief 
 * 
 * @param ctx 
 */
void ru_radio_process_IRQ(radio_context_t *ctx)
{
	radio_modes_e	mode;
	ral_t* 			ral = &ctx->rfConfig.ralf.ral;
	uint8_t			rxPayload[MAX_SIZE_RADIO_BUFFER];
	uint16_t		rxSize;
	ral_irq_t		irqSet;
	int16_t			RSSI;
	int8_t			SNR;
	dataQueue_t		txm;	//tx message
	packet_info_t	*rx_pkt;
	uint8_t			*rx_raw_data;

	mode = ru_get_radio_last_status(ctx);
	if (ral_get_irq_status(ral, &irqSet) != RAL_STATUS_OK ||
	    ral_clear_irq_status(ral, RAL_IRQ_ALL) != RAL_STATUS_OK)   /* clear immediately - prevents stale RX_DONE on next spurious EXTI */
	{
		_ru_fault(ctx, "IRQ status");
		return;
	}

	if (irqSet == 0)
	{
		return;		// zdvojena nebo opozdena udalost, radio dal bezi
	}

	switch (mode)
	{
		case RF_MODE_RX:

		    if (((irqSet & RAL_IRQ_RX_DONE)      == RAL_IRQ_RX_DONE) &&
		        ((irqSet & RAL_IRQ_RX_CRC_ERROR) != RAL_IRQ_RX_CRC_ERROR) &&
		        ((irqSet & RAL_IRQ_RX_HDR_ERROR) != RAL_IRQ_RX_HDR_ERROR))
		    {
		    	if(ral_get_pkt_payload(ral,MAX_SIZE_RADIO_BUFFER,rxPayload,&rxSize) == RAL_STATUS_OK)
		    	{
					ral_lora_rx_pkt_status_t pktStatus;
					if (ral_get_lora_rx_pkt_status(ral, &pktStatus) != RAL_STATUS_OK)
					{
						_ru_fault(ctx, "RX packet status");
						return;
					}
					RSSI = pktStatus.rssi_pkt_in_dbm;
					SNR = (int8_t)pktStatus.snr_pkt_in_db;
					
					LOG_INFO("RX: %d B, RSSI: %d dBm, SNR: %d dB", rxSize, (int16_t)RSSI, (int16_t)SNR);

					if(ctx->rx_to_uart == true && rxSize > 0)
					{
						bool delivered = false;
						rx_raw_data = pvPortMalloc(rxSize);
						rx_pkt = pvPortMalloc(sizeof(packet_info_t));

						if (rx_raw_data != NULL && rx_pkt != NULL)
						{
							memcpy(rx_raw_data,&rxPayload,rxSize);
							memset(rx_pkt, 0, sizeof(*rx_pkt));
							rx_pkt->packet = rx_raw_data;
							rx_pkt->size = (uint8_t)rxSize;
							rx_pkt->rx_rssi = RSSI;
							rx_pkt->rx_snr = SNR;

							memset(&txm, 0, sizeof(txm));
							txm.cmd = CMD_MAIN_RF_RX_PACKET;
							txm.ptr = rx_pkt;

							// Zahlceny Main task nesmi zablokovat prijem: paket zahodime
							delivered = MT_SendDataToMainTask(&txm, pdMS_TO_TICKS(200));
						}

						if (!delivered)
						{
							vPortFree(rx_raw_data);
							vPortFree(rx_pkt);
							ctx->rxDropped++;
							LOG_INFO("RX packet dropped (%lu total)", (unsigned long)ctx->rxDropped);
						}

						HW_LED_RF_EVENT_ON();
						osTimerStart(ctx->timers.rfEventLedTimer.timer,pdMS_TO_TICKS(RF_EVENT_LED_TIMEOUT_MS));
					}
					
		    	}
		    	else
		    	{
		    		_ru_fault(ctx, "RX payload");
		    		return;
		    	}
		    }
			else if(irqSet & RAL_IRQ_RX_HDR_ERROR)
			{
				LOG_DEBUG("Semtech HDR Error (irq=0x%04X) - stale buffer ignored", irqSet);
			}
			else if(irqSet & RAL_IRQ_RX_CRC_ERROR)
			{
				LOG_DEBUG("Semtech CRC Error");
			}

		//	ru_radioCleanAndStandby(RAL_STANDBY_CFG_XOSC, ctx);
		    ru_radio_start_rx(ctx);

			break;

		case RF_MODE_TX:
			// Potvrzujeme jen skutecny konec vysilani, ne opozdenou udalost RX
			if ((irqSet & RAL_IRQ_TX_DONE) == 0)
			{
				break;
			}

			_ru_deadline_clear(&ctx->txTimeout);
			ru_radio_start_rx(ctx);

			memset(&txm, 0, sizeof(txm));
			txm.cmd = CMD_MAIN_RF_TX_DONE;
			MT_SendDataToMainTask(&txm, portMAX_DELAY);
			break;

		case RF_MODE_TX_CW:
			break;		// nosna zadne IRQ neocekava

		case RF_MODE_CAD:
			if ((irqSet & RAL_IRQ_CAD_DONE) == 0)
			{
				break;	// opozdene IRQ z predchoziho RX, CAD jeste bezi
			}

			if (ctx->lbt.cad_only)
			{
				_cad_finish(ctx, (irqSet & RAL_IRQ_CAD_OK) ? CAD_RESULT_BUSY : CAD_RESULT_FREE);
			}
			else
			{
				ru_radio_start_rx(ctx);	// CAD zrusen jinym prikazem
			}
			break;

		case RF_MODE_LBT_CAD:
			if ((irqSet & RAL_IRQ_CAD_DONE) == 0)
			{
				break;	// opozdene IRQ z predchoziho RX, CAD jeste bezi
			}

			_ru_deadline_clear(&ctx->lbt.timer);
			if ((irqSet & RAL_IRQ_CAD_OK) || !_lbt_tx_window_open(ctx))
			{
				// Obsazeno, nebo by TX zacal az po max_ms: rozhodne deadline/force
				_lbt_on_busy(ctx);
			}
			else
			{
				_lbt_transmit(ctx);
			}
			break;

		case RF_MODE_IDLE:
			ru_radioCleanAndStandby(RAL_STANDBY_CFG_RC, ctx);
			break;
		default:
			break;
	}
}


