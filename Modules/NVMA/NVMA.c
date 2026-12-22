
/**
 * @file NVMA.c
 * @author your name (you@domain.com)
 * @brief 
 * @version 0.1
 * @date 2024-11-12
 * 
 * @copyright Copyright (c) 2024
 * 
 */

#include "main.h"
#include "NVMA.h"
#include "semphr.h"
#include <string.h>


static SemaphoreHandle_t xEepromMutex;

/**
 * @brief Clear all FLASH error flags before programming
 *        This is necessary because HAL_FLASHEx_DATAEEPROM_Program 
 *        will fail if any error flags are set from previous operations
 */
static void NVMA_ClearFlashErrors(void)
{
    //return;
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_WRPERR | FLASH_FLAG_PGAERR | 
                           FLASH_FLAG_SIZERR | FLASH_FLAG_OPTVERR | 
                           FLASH_FLAG_RDERR | FLASH_FLAG_FWWERR | 
                           FLASH_FLAG_NOTZEROERR);
}

void NVMA_Init(void)
{
    
    if(xEepromMutex == NULL)
    {
        xEepromMutex = xSemaphoreCreateMutex();
    }
    
}

/**
 * @brief Factory reset - clear magic value and reinitialize with defaults
 * @return true if successful, false on failure
 */
bool NVMA_FactoryReset(void)
{
    // Clear magic value (write 0 or 0xFFFFFFFF to invalidate)
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_WORD, EE_ADDR_INIT_MAGIC, 0x00000000);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
    
    // Verify magic was cleared
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    uint32_t magic = *((uint32_t *)EE_ADDR_INIT_MAGIC);
    xSemaphoreGive(xEepromMutex);
    
    if (magic == NVMA_INIT_MAGIC_VALUE)
    {
        // Failed to clear magic
        return false;
    }
    
    // Now reinitialize with defaults
    return NVMA_InitDefaults();
}

/**
 * @brief Check if EEPROM was initialized with defaults, if not - write defaults
 * @return true if defaults were written or already present and verified
 * @return false if verification failed
 */
bool NVMA_InitDefaults(void)
{
    uint32_t magic = 0;
    bool success = true;
    
    // Read magic value to check if EEPROM was ever initialized
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    magic = *((uint32_t *)EE_ADDR_INIT_MAGIC);
    xSemaphoreGive(xEepromMutex);
    
    if (magic != NVMA_INIT_MAGIC_VALUE)
    {
        // Write all default values
        NVMA_Set_LR_Freq_TX(NVMA_DEFAULT_FREQ_TX);
        NVMA_Set_LR_Freq_RX(NVMA_DEFAULT_FREQ_RX);
        NVMA_Set_LR_TX_Power(NVMA_DEFAULT_TX_POWER);
        NVMA_Set_LR_TX_SF(NVMA_DEFAULT_SF);
        NVMA_Set_LR_RX_SF(NVMA_DEFAULT_SF);
        NVMA_Set_LR_TX_BW(NVMA_DEFAULT_BW);
        NVMA_Set_LR_RX_BW(NVMA_DEFAULT_BW);
        NVMA_Set_LR_TX_IQ(NVMA_DEFAULT_IQ);
        NVMA_Set_LR_RX_IQ(NVMA_DEFAULT_IQ);
        NVMA_Set_LR_TX_CR(NVMA_DEFAULT_CR);
        NVMA_Set_LR_RX_CR(NVMA_DEFAULT_CR);
        NVMA_Set_LR_HeaderMode_TX(NVMA_DEFAULT_HEADER_MODE);
        NVMA_Set_LR_HeaderMode_RX(NVMA_DEFAULT_HEADER_MODE);
        NVMA_Set_LR_CRC_TX(NVMA_DEFAULT_CRC);
        NVMA_Set_LR_CRC_RX(NVMA_DEFAULT_CRC);
        NVMA_Set_LR_PreamSize_TX(NVMA_DEFAULT_PREAMBLE);
        NVMA_Set_LR_PreamSize_RX(NVMA_DEFAULT_PREAMBLE);
        NVMA_Set_LR_TX_LDRO(NVMA_DEFAULT_LDRO);
        NVMA_Set_LR_RX_LDRO(NVMA_DEFAULT_LDRO);
        NVMA_Set_RX_To_UART(NVMA_DEFAULT_RX_TO_UART);
        NVMA_Set_RX_Format(NVMA_DEFAULT_RX_FORMAT);
        NVMA_Set_UART_Baud(NVMA_DEFAULT_UART_BAUD);
        NVMA_Set_LR_TX_Period_TX(NVMA_DEFAULT_TX_PERIOD);
        NVMA_Set_LR_RX_PldLen(NVMA_DEFAULT_RX_PLDLEN);
        NVMA_Set_LR_Saved_Packet(NULL, 0);  // No saved packet
        NVMA_Set_LR_SyncWord_TX(NVMA_DEFAULT_SYNC_WORD);
        NVMA_Set_LR_SyncWord_RX(NVMA_DEFAULT_SYNC_WORD);
        
        // Write magic value to indicate initialization complete
        xSemaphoreTake(xEepromMutex, portMAX_DELAY);
        NVMA_ClearFlashErrors();
        HAL_FLASHEx_DATAEEPROM_Unlock();
        HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_WORD, EE_ADDR_INIT_MAGIC, NVMA_INIT_MAGIC_VALUE);
        HAL_FLASHEx_DATAEEPROM_Lock();
        xSemaphoreGive(xEepromMutex);
        
        // Verify magic was written
        xSemaphoreTake(xEepromMutex, portMAX_DELAY);
        magic = *((uint32_t *)EE_ADDR_INIT_MAGIC);
        xSemaphoreGive(xEepromMutex);
        
        if (magic != NVMA_INIT_MAGIC_VALUE)
        {
            return false;
        }
        
        // Verify ALL parameters
        uint32_t freq_tx, freq_rx, period, baud;
        uint16_t pream_tx, pream_rx, pckt_size;
        uint8_t saved_packet[NVMA_MAX_PACKET_SIZE];
        uint8_t power, sf_tx, sf_rx, bw_tx, bw_rx, iq_tx, iq_rx;
        uint8_t cr_tx, cr_rx, hdr_tx, hdr_rx, crc_tx, crc_rx;
        uint8_t ldro_tx, ldro_rx, rx_uart, rx_format, pldlen;
        
        NVMA_Get_LR_Freq_TX(&freq_tx);
        NVMA_Get_LR_Freq_RX(&freq_rx);
        NVMA_Get_LR_TX_Power(&power);
        NVMA_Get_LR_TX_SF(&sf_tx);
        NVMA_Get_LR_RX_SF(&sf_rx);
        NVMA_Get_LR_TX_BW(&bw_tx);
        NVMA_Get_LR_RX_BW(&bw_rx);
        NVMA_Get_LR_TX_IQ(&iq_tx);
        NVMA_Get_LR_RX_IQ(&iq_rx);
        NVMA_Get_LR_TX_CR(&cr_tx);
        NVMA_Get_LR_RX_CR(&cr_rx);
        NVMA_Get_LR_HeaderMode_TX(&hdr_tx);
        NVMA_Get_LR_HeaderMode_RX(&hdr_rx);
        NVMA_Get_LR_CRC_TX(&crc_tx);
        NVMA_Get_LR_CRC_RX(&crc_rx);
        NVMA_Get_LR_PreamSize_TX(&pream_tx);
        NVMA_Get_LR_PreamSize_RX(&pream_rx);
        NVMA_Get_LR_TX_LDRO(&ldro_tx);
        NVMA_Get_LR_RX_LDRO(&ldro_rx);
        NVMA_Get_RX_TO_UART(&rx_uart);
        NVMA_Get_RX_Format(&rx_format);
        NVMA_Get_UART_Baud(&baud);
        NVMA_Get_LR_TX_Period_TX(&period);
        NVMA_Get_LR_RX_PldLen(&pldlen);
        pckt_size = NVMA_Get_LR_Saved_Packet(saved_packet, sizeof(saved_packet));
        
        // Verify each parameter
        if (freq_tx != NVMA_DEFAULT_FREQ_TX) success = false;
        if (freq_rx != NVMA_DEFAULT_FREQ_RX) success = false;
        if (power != NVMA_DEFAULT_TX_POWER) success = false;
        if (sf_tx != NVMA_DEFAULT_SF) success = false;
        if (sf_rx != NVMA_DEFAULT_SF) success = false;
        if (bw_tx != NVMA_DEFAULT_BW) success = false;
        if (bw_rx != NVMA_DEFAULT_BW) success = false;
        if (iq_tx != NVMA_DEFAULT_IQ) success = false;
        if (iq_rx != NVMA_DEFAULT_IQ) success = false;
        if (cr_tx != NVMA_DEFAULT_CR) success = false;
        if (cr_rx != NVMA_DEFAULT_CR) success = false;
        if (hdr_tx != NVMA_DEFAULT_HEADER_MODE) success = false;
        if (hdr_rx != NVMA_DEFAULT_HEADER_MODE) success = false;
        if (crc_tx != NVMA_DEFAULT_CRC) success = false;
        if (crc_rx != NVMA_DEFAULT_CRC) success = false;
        if (pream_tx != NVMA_DEFAULT_PREAMBLE) success = false;
        if (pream_rx != NVMA_DEFAULT_PREAMBLE) success = false;
        if (ldro_tx != NVMA_DEFAULT_LDRO) success = false;
        if (ldro_rx != NVMA_DEFAULT_LDRO) success = false;
        if (rx_uart != NVMA_DEFAULT_RX_TO_UART) success = false;
        if (rx_format != NVMA_DEFAULT_RX_FORMAT) success = false;
        if (baud != NVMA_DEFAULT_UART_BAUD) success = false;
        if (period != NVMA_DEFAULT_TX_PERIOD) success = false;
        if (pldlen != NVMA_DEFAULT_RX_PLDLEN) success = false;
        if (pckt_size != 0) success = false;
    }
    
    return success;
}

/**
 * @brief 
 * 
 * @param freq 
 */
void NVMA_Set_LR_Freq_TX(uint32_t freq)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_WORD, EE_ADDR_LR_FREQ_TX, freq);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param freq 
 */
void NVMA_Get_LR_Freq_TX(uint32_t *freq)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *freq = *((uint32_t *)EE_ADDR_LR_FREQ_TX);
    xSemaphoreGive(xEepromMutex);
}


/**
 * @brief 
 * 
 * @param freq 
 */
void NVMA_Set_LR_Freq_RX(uint32_t freq)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_WORD, EE_ADDR_LR_FREQ_RX, freq);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param freq 
 */
void NVMA_Get_LR_Freq_RX(uint32_t *freq)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *freq = *((uint32_t *)EE_ADDR_LR_FREQ_RX);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param power 
 */
void NVMA_Set_LR_TX_Power(uint8_t power)
{
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_TX_POWER, power);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param power 
 */
void NVMA_Get_LR_TX_Power(uint8_t *power)
{
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *power = *((uint8_t *)EE_ADDR_LR_TX_POWER);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param sf 
 */
void NVMA_Set_LR_TX_SF(uint8_t sf)
{
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_TX_SF, sf);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param sf 
 */
void NVMA_Get_LR_TX_SF(uint8_t *sf)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *sf = *((uint8_t *)EE_ADDR_LR_TX_SF);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param sf 
 */
void NVMA_Set_LR_RX_SF(uint8_t sf)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_RX_SF, sf);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param sf 
 */
void NVMA_Get_LR_RX_SF(uint8_t *sf)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *sf = *((uint8_t *)EE_ADDR_LR_RX_SF);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param bw 
 */
void NVMA_Set_LR_TX_BW(uint8_t bw)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_TX_BW, bw);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param bw 
 */
void NVMA_Get_LR_TX_BW(uint8_t *bw)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *bw = *((uint8_t *)EE_ADDR_LR_TX_BW);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param bw 
 */
void NVMA_Set_LR_RX_BW(uint8_t bw)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_RX_BW, bw);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param bw 
 */
void NVMA_Get_LR_RX_BW(uint8_t *bw)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *bw = *((uint8_t *)EE_ADDR_LR_RX_BW);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param iq 
 */
void NVMA_Set_LR_TX_IQ(uint8_t iq)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_TX_IQ, iq);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param iq 
 */
void NVMA_Get_LR_TX_IQ(uint8_t *iq)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *iq = *((uint8_t *)EE_ADDR_LR_TX_IQ);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param iq 
 */
void NVMA_Set_LR_RX_IQ(uint8_t iq)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_RX_IQ, iq);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param iq 
 */
void NVMA_Get_LR_RX_IQ(uint8_t *iq)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *iq = *((uint8_t *)EE_ADDR_LR_RX_IQ);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param cr 
 */
void NVMA_Set_LR_TX_CR(uint8_t cr)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_TX_CR, cr);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param cr 
 */
void NVMA_Get_LR_TX_CR(uint8_t *cr)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *cr = *((uint8_t *)EE_ADDR_LR_TX_CR);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param cr 
 */
void NVMA_Set_LR_RX_CR(uint8_t cr)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_RX_CR, cr);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param cr 
 */
void NVMA_Get_LR_RX_CR(uint8_t *cr)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *cr = *((uint8_t *)EE_ADDR_LR_RX_CR);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param mode 
 */
void NVMA_Set_LR_HeaderMode_TX(uint8_t mode)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_HEADERMODE_TX, mode);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param mode 
 */
void NVMA_Get_LR_HeaderMode_TX(uint8_t *mode)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *mode = *((uint8_t *)EE_ADDR_LR_HEADERMODE_TX);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param mode 
 */
void NVMA_Set_LR_HeaderMode_RX(uint8_t mode)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_HEADERMODE_RX, mode);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param mode 
 */
void NVMA_Get_LR_HeaderMode_RX(uint8_t *mode)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *mode = *((uint8_t *)EE_ADDR_LR_HEADERMODE_RX);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param crc 
 */
void NVMA_Set_LR_CRC_TX(uint8_t crc)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_CRC_TX, crc);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param crc 
 */
void NVMA_Get_LR_CRC_TX(uint8_t *crc)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *crc = *((uint8_t *)EE_ADDR_LR_CRC_TX);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param crc 
 */
void NVMA_Set_LR_CRC_RX(uint8_t crc)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_CRC_RX, crc);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param crc 
 */
void NVMA_Get_LR_CRC_RX(uint8_t *crc)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *crc = *((uint8_t *)EE_ADDR_LR_CRC_RX);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param size 
 */
void NVMA_Set_LR_PreamSize_TX(uint16_t size)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_WORD, EE_ADDR_LR_PREAM_SIZE_TX, size);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param size 
 */
void NVMA_Get_LR_PreamSize_TX(uint16_t *size)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *size = *((uint16_t *)EE_ADDR_LR_PREAM_SIZE_TX);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param size 
 */
void NVMA_Set_LR_PreamSize_RX(uint16_t size)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_WORD, EE_ADDR_LR_PREAM_SIZE_RX, size);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param size 
 */
void NVMA_Get_LR_PreamSize_RX(uint16_t *size)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *size = *((uint16_t *)EE_ADDR_LR_PREAM_SIZE_RX);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param active 
 */
void NVMA_Set_LR_Active_RX_To_UART(uint8_t active)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_ACTIVE_RX_TO_UART, active);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param active 
 */
void NVMA_Get_LR_Active_RX_To_UART(uint8_t *active)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *active = *((uint8_t *)EE_ADDR_LR_ACTIVE_RX_TO_UART);
    xSemaphoreGive(xEepromMutex);
}


/**
 * @brief Save the packet for AT+RF_TX_SAVED. The length is cleared first and
 *        written last, so an interrupted write leaves no saved packet instead
 *        of the old length combined with partly new data. The length is set
 *        only after every data byte was programmed and read back.
 * @return true when the packet is stored
 */
bool NVMA_Set_LR_Saved_Packet(const uint8_t *pckt, uint16_t size)
{
    bool ok = true;

    if (size > NVMA_MAX_PACKET_SIZE || (size != 0 && pckt == NULL))
    {
        return false;
    }

    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    ok = (HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_WORD, EE_ADDR_LR_SAVED_PCKT_SIZE, 0) == HAL_OK);
    for (uint16_t i = 0; ok && i < size; i++)
    {
        ok = (HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_TX_RF_PCKT + i, pckt[i]) == HAL_OK) &&
             (*((uint8_t *)(EE_ADDR_LR_TX_RF_PCKT + i)) == pckt[i]);
    }
    if (ok)
    {
        ok = (HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_WORD, EE_ADDR_LR_SAVED_PCKT_SIZE, size) == HAL_OK) &&
             (*((uint16_t *)EE_ADDR_LR_SAVED_PCKT_SIZE) == size);
    }
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);

    return ok;
}

/**
 * @brief Read the saved packet.
 * @return packet length, 0 when nothing is saved or it does not fit into capacity
 */
uint16_t NVMA_Get_LR_Saved_Packet(uint8_t *pckt, size_t capacity)
{
    uint16_t size;

    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    size = *((uint16_t *)EE_ADDR_LR_SAVED_PCKT_SIZE);
    if (size > NVMA_MAX_PACKET_SIZE || size > capacity || pckt == NULL)
    {
        size = 0;
    }
    for (uint16_t i = 0; i < size; i++)
    {
        pckt[i] = *((uint8_t *)(EE_ADDR_LR_TX_RF_PCKT + i));
    }
    xSemaphoreGive(xEepromMutex);

    return size;
}

/**
 * @brief 
 * 
 * @param period 
 */
void NVMA_Set_LR_TX_Period_TX(uint32_t period)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_WORD, EE_ADDR_LR_TX_PERIOD_TX, period);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief 
 * 
 * @param period 
 */
void NVMA_Get_LR_TX_Period_TX(uint32_t *period)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *period = *((uint32_t *)EE_ADDR_LR_TX_PERIOD_TX);
    xSemaphoreGive(xEepromMutex);
}

void NVMA_Set_RX_To_UART(uint8_t active)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_RX_TO_UART, active);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

void NVMA_Get_RX_TO_UART(uint8_t *active)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *active = *((uint8_t *)EE_ADDR_RX_TO_UART);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief Set TX LDRO (Low Data Rate Optimization)
 * @param ldro 0=off, 1=on, 2=auto
 */
void NVMA_Set_LR_TX_LDRO(uint8_t ldro)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_TX_LDRO, ldro);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief Get TX LDRO (Low Data Rate Optimization)
 * @param ldro 0=off, 1=on, 2=auto
 */
void NVMA_Get_LR_TX_LDRO(uint8_t *ldro)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *ldro = *((uint8_t *)EE_ADDR_LR_TX_LDRO);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief Set RX LDRO (Low Data Rate Optimization)
 * @param ldro 0=off, 1=on, 2=auto
 */
void NVMA_Set_LR_RX_LDRO(uint8_t ldro)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_RX_LDRO, ldro);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief Get RX LDRO (Low Data Rate Optimization)
 * @param ldro 0=off, 1=on, 2=auto
 */
void NVMA_Get_LR_RX_LDRO(uint8_t *ldro)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *ldro = *((uint8_t *)EE_ADDR_LR_RX_LDRO);
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief Set RX expected payload length (for implicit header mode)
 * @param len Payload length in bytes (1-255, 0 to use actual received size)
 */
void NVMA_Set_LR_RX_PldLen(uint8_t len)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_RX_PLDLEN, len);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief Get RX expected payload length (for implicit header mode)
 * @param len Pointer to store payload length
 */
void NVMA_Get_LR_RX_PldLen(uint8_t *len)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *len = *((uint8_t *)EE_ADDR_LR_RX_PLDLEN);
    xSemaphoreGive(xEepromMutex);
}
/**
 * @brief Check if baud rate is valid (standard values only)
 * @param baud Baud rate to check
 * @return true if valid, false otherwise
 */
bool NVMA_Is_Valid_Baud(uint32_t baud)
{
    const uint32_t valid_bauds[] = {9600, 19200, 38400, 57600, 115200, 230400};
    for (size_t i = 0; i < sizeof(valid_bauds) / sizeof(valid_bauds[0]); i++)
    {
        if (baud == valid_bauds[i])
        {
            return true;
        }
    }
    return false;
}

/**
 * @brief Set UART baud rate
 * @param baud Baud rate (9600, 19200, 38400, 57600, 115200, 230400)
 */
void NVMA_Set_UART_Baud(uint32_t baud)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_WORD, EE_ADDR_UART_BAUD, baud);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief Get UART baud rate from NVMA
 * @param baud Pointer to store baud rate
 * @note Returns NVMA_DEFAULT_UART_BAUD if stored value is invalid
 */
void NVMA_Get_UART_Baud(uint32_t *baud)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *baud = *((uint32_t *)EE_ADDR_UART_BAUD);
    xSemaphoreGive(xEepromMutex);
    
    // Validate - return default if invalid (e.g. 0xFFFFFFFF on fresh EEPROM)
    if (!NVMA_Is_Valid_Baud(*baud))
    {
        *baud = NVMA_DEFAULT_UART_BAUD;
    }
}

/**
 * @brief Set RX output format (HEX or ASCII)
 * @param format 0=HEX, 1=ASCII
 */
void NVMA_Set_RX_Format(uint8_t format)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_RX_FORMAT, format);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

/**
 * @brief Get RX output format
 * @param format Pointer to store format (0=HEX, 1=ASCII)
 * @note Returns HEX (0) as default if invalid value stored
 */
void NVMA_Get_RX_Format(uint8_t *format)
{   
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *format = *((uint8_t *)EE_ADDR_RX_FORMAT);
    xSemaphoreGive(xEepromMutex);
    
    // Validate - return HEX as default if invalid
    if (*format > RX_FORMAT_ASCII)
    {
        *format = RX_FORMAT_HEX;
    }
}


void NVMA_Set_LR_SyncWord_TX(uint8_t sync_word)
{
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_SYNC_WORD_TX, sync_word);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

void NVMA_Get_LR_SyncWord_TX(uint8_t *sync_word)
{
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *sync_word = *((uint8_t *)EE_ADDR_LR_SYNC_WORD_TX);
    xSemaphoreGive(xEepromMutex);
}

void NVMA_Set_LR_SyncWord_RX(uint8_t sync_word)
{
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    NVMA_ClearFlashErrors();
    HAL_FLASHEx_DATAEEPROM_Unlock();
    HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_BYTE, EE_ADDR_LR_SYNC_WORD_RX, sync_word);
    HAL_FLASHEx_DATAEEPROM_Lock();
    xSemaphoreGive(xEepromMutex);
}

void NVMA_Get_LR_SyncWord_RX(uint8_t *sync_word)
{
    xSemaphoreTake(xEepromMutex, portMAX_DELAY);
    *sync_word = *((uint8_t *)EE_ADDR_LR_SYNC_WORD_RX);
    xSemaphoreGive(xEepromMutex);
}


bool NVMA_IsReadOnly(void)
{
    /* The STM32 data EEPROM is always readable. */
    return false;
}

void NVMA_Get_LR_Config(bool tx, NVMA_LoraConfig_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));

    if (tx)
    {
        NVMA_Get_LR_Freq_TX(&cfg->freq);
        NVMA_Get_LR_TX_Power(&cfg->power);
        NVMA_Get_LR_TX_SF(&cfg->sf);
        NVMA_Get_LR_TX_BW(&cfg->bw);
        NVMA_Get_LR_TX_CR(&cfg->cr);
        NVMA_Get_LR_TX_IQ(&cfg->iq);
        NVMA_Get_LR_HeaderMode_TX(&cfg->header_mode);
        NVMA_Get_LR_CRC_TX(&cfg->crc);
        NVMA_Get_LR_PreamSize_TX(&cfg->preamble);
        NVMA_Get_LR_TX_LDRO(&cfg->ldro);
        NVMA_Get_LR_SyncWord_TX(&cfg->sync_word);
    }
    else
    {
        NVMA_Get_LR_Freq_RX(&cfg->freq);
        NVMA_Get_LR_RX_SF(&cfg->sf);
        NVMA_Get_LR_RX_BW(&cfg->bw);
        NVMA_Get_LR_RX_CR(&cfg->cr);
        NVMA_Get_LR_RX_IQ(&cfg->iq);
        NVMA_Get_LR_HeaderMode_RX(&cfg->header_mode);
        NVMA_Get_LR_CRC_RX(&cfg->crc);
        NVMA_Get_LR_PreamSize_RX(&cfg->preamble);
        NVMA_Get_LR_RX_LDRO(&cfg->ldro);
        NVMA_Get_LR_SyncWord_RX(&cfg->sync_word);
        NVMA_Get_LR_RX_PldLen(&cfg->payload_len);
    }
}

/**
 * @brief Store all settings of one direction. Only changed words are
 *        programmed to spare EEPROM endurance; the EEPROM has no transactions.
 */
void NVMA_Set_LR_Config(bool tx, const NVMA_LoraConfig_t *cfg)
{
    NVMA_LoraConfig_t old;

    NVMA_Get_LR_Config(tx, &old);

    if (tx)
    {
        if (cfg->freq != old.freq)               NVMA_Set_LR_Freq_TX(cfg->freq);
        if (cfg->power != old.power)             NVMA_Set_LR_TX_Power(cfg->power);
        if (cfg->sf != old.sf)                   NVMA_Set_LR_TX_SF(cfg->sf);
        if (cfg->bw != old.bw)                   NVMA_Set_LR_TX_BW(cfg->bw);
        if (cfg->cr != old.cr)                   NVMA_Set_LR_TX_CR(cfg->cr);
        if (cfg->iq != old.iq)                   NVMA_Set_LR_TX_IQ(cfg->iq);
        if (cfg->header_mode != old.header_mode) NVMA_Set_LR_HeaderMode_TX(cfg->header_mode);
        if (cfg->crc != old.crc)                 NVMA_Set_LR_CRC_TX(cfg->crc);
        if (cfg->preamble != old.preamble)       NVMA_Set_LR_PreamSize_TX(cfg->preamble);
        if (cfg->ldro != old.ldro)               NVMA_Set_LR_TX_LDRO(cfg->ldro);
        if (cfg->sync_word != old.sync_word)     NVMA_Set_LR_SyncWord_TX(cfg->sync_word);
    }
    else
    {
        if (cfg->freq != old.freq)               NVMA_Set_LR_Freq_RX(cfg->freq);
        if (cfg->sf != old.sf)                   NVMA_Set_LR_RX_SF(cfg->sf);
        if (cfg->bw != old.bw)                   NVMA_Set_LR_RX_BW(cfg->bw);
        if (cfg->cr != old.cr)                   NVMA_Set_LR_RX_CR(cfg->cr);
        if (cfg->iq != old.iq)                   NVMA_Set_LR_RX_IQ(cfg->iq);
        if (cfg->header_mode != old.header_mode) NVMA_Set_LR_HeaderMode_RX(cfg->header_mode);
        if (cfg->crc != old.crc)                 NVMA_Set_LR_CRC_RX(cfg->crc);
        if (cfg->preamble != old.preamble)       NVMA_Set_LR_PreamSize_RX(cfg->preamble);
        if (cfg->ldro != old.ldro)               NVMA_Set_LR_RX_LDRO(cfg->ldro);
        if (cfg->sync_word != old.sync_word)     NVMA_Set_LR_SyncWord_RX(cfg->sync_word);
        if (cfg->payload_len != old.payload_len) NVMA_Set_LR_RX_PldLen(cfg->payload_len);
    }
}
