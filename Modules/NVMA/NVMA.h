/**
 * @file NVMA.h
 * @author your name (you@domain.com)
 * @brief 
 * @version 0.1
 * @date 2024-11-12
 * 
 * @copyright Copyright (c) 2024
 * 
 */
#ifndef NVMA_H
#define NVMA_H
		
#define EE_ADDR_LR_FREQ_TX                      (DATA_EEPROM_BASE)    
#define EE_ADDR_LR_FREQ_RX                      (EE_ADDR_LR_FREQ_TX + sizeof(uint32_t))
#define EE_ADDR_LR_TX_POWER                     (EE_ADDR_LR_FREQ_RX + sizeof(uint32_t))
#define EE_ADDR_LR_TX_SF                        (EE_ADDR_LR_TX_POWER + sizeof(uint32_t))
#define EE_ADDR_LR_RX_SF                        (EE_ADDR_LR_TX_SF + sizeof(uint32_t))
#define EE_ADDR_LR_TX_BW                        (EE_ADDR_LR_RX_SF + sizeof(uint32_t))
#define EE_ADDR_LR_RX_BW                        (EE_ADDR_LR_TX_BW + sizeof(uint32_t))
#define EE_ADDR_LR_TX_IQ                        (EE_ADDR_LR_RX_BW + sizeof(uint32_t))
#define EE_ADDR_LR_RX_IQ                        (EE_ADDR_LR_TX_IQ + sizeof(uint32_t))
#define EE_ADDR_LR_TX_CR                        (EE_ADDR_LR_RX_IQ + sizeof(uint32_t))
#define EE_ADDR_LR_RX_CR                        (EE_ADDR_LR_TX_CR + sizeof(uint32_t))
#define EE_ADDR_LR_HEADERMODE_TX                (EE_ADDR_LR_RX_CR + sizeof(uint32_t))
#define EE_ADDR_LR_HEADERMODE_RX                (EE_ADDR_LR_HEADERMODE_TX + sizeof(uint32_t))
#define EE_ADDR_LR_CRC_TX                       (EE_ADDR_LR_HEADERMODE_RX + sizeof(uint32_t))
#define EE_ADDR_LR_CRC_RX                       (EE_ADDR_LR_CRC_TX + sizeof(uint32_t))
#define EE_ADDR_LR_PREAM_SIZE_TX                (EE_ADDR_LR_CRC_RX + sizeof(uint32_t))
#define EE_ADDR_LR_PREAM_SIZE_RX                (EE_ADDR_LR_PREAM_SIZE_TX + sizeof(uint32_t))
#define EE_ADDR_LR_SYNC_WORD_TX                 (EE_ADDR_LR_PREAM_SIZE_RX + sizeof(uint32_t))
#define EE_ADDR_LR_SYNC_WORD_RX                 (EE_ADDR_LR_SYNC_WORD_TX + sizeof(uint32_t))
#define EE_ADDR_LR_ACTIVE_RX_TO_UART            (EE_ADDR_LR_SYNC_WORD_RX + sizeof(uint32_t))
#define EE_ADDR_LR_SAVED_PCKT_SIZE              (EE_ADDR_LR_ACTIVE_RX_TO_UART + sizeof(uint32_t))
#define EE_ADDR_LR_TX_RF_PCKT                   (EE_ADDR_LR_SAVED_PCKT_SIZE + sizeof(uint32_t))   // max is 256 B
#define EE_ADDR_LR_TX_PERIOD_TX                 (EE_ADDR_LR_TX_RF_PCKT + (256*sizeof(uint8_t)))
#define EE_ADDR_RX_TO_UART                      (EE_ADDR_LR_TX_PERIOD_TX + sizeof(uint32_t))    //uint8_t
#define EE_ADDR_LR_TX_LDRO                      (EE_ADDR_RX_TO_UART + sizeof(uint32_t))
#define EE_ADDR_LR_RX_LDRO                      (EE_ADDR_LR_TX_LDRO + sizeof(uint32_t))
#define EE_ADDR_LR_RX_PLDLEN                    (EE_ADDR_LR_RX_LDRO + sizeof(uint32_t))
#define EE_ADDR_UART_BAUD                       (EE_ADDR_LR_RX_PLDLEN + sizeof(uint32_t))
#define EE_ADDR_RX_FORMAT                       (EE_ADDR_UART_BAUD + sizeof(uint32_t))
#define EE_ADDR_INIT_MAGIC                      (EE_ADDR_RX_FORMAT + sizeof(uint32_t))

// Magic value to indicate EEPROM has been initialized with defaults
// Change this value when adding new EEPROM fields to force re-initialization
#define NVMA_INIT_MAGIC_VALUE                   0xA5A5BE3C

// Default UART baud rate
#define NVMA_DEFAULT_UART_BAUD                  230400

// RX output format options
#define RX_FORMAT_HEX                           0
#define RX_FORMAT_ASCII                         1

// Default RF configuration values
// Use base frequency from hardware config (868 MHz or 915 MHz depending on build variant)
#include "hw_config.h"
#define NVMA_DEFAULT_FREQ_TX                    HW_RF_BASE_FREQ
#define NVMA_DEFAULT_FREQ_RX                    HW_RF_BASE_FREQ
#define NVMA_DEFAULT_TX_POWER                   22
#define NVMA_DEFAULT_SF                         9
#define NVMA_DEFAULT_BW                         7       // 125 kHz
#define NVMA_DEFAULT_CR                         45      // 4/5
#define NVMA_DEFAULT_IQ                         0       // Normal
#define NVMA_DEFAULT_HEADER_MODE                0       // Explicit
#define NVMA_DEFAULT_CRC                        1       // Enabled
#define NVMA_DEFAULT_PREAMBLE                   12
#define NVMA_DEFAULT_LDRO                       2       // Auto
#define NVMA_DEFAULT_RX_TO_UART                 1       // Enabled
#define NVMA_DEFAULT_RX_FORMAT                  RX_FORMAT_HEX
#define NVMA_DEFAULT_TX_PERIOD                  1000    // 1 second
#define NVMA_DEFAULT_RX_PLDLEN                  0       // Auto
#define NVMA_DEFAULT_SYNC_WORD                  0x12

// Largest LoRa payload the SX1262 handles and the saved packet capacity
#define NVMA_MAX_PACKET_SIZE                    255

/* LoRa settings of one direction, stored together by AT+LR_TX_SET / AT+LR_RX_SET.
 * power is used only for TX, payload_len only for RX. */
typedef struct
{
    uint32_t freq;
    uint16_t preamble;
    uint8_t  power;
    uint8_t  sf;
    uint8_t  bw;
    uint8_t  cr;
    uint8_t  iq;
    uint8_t  header_mode;
    uint8_t  crc;
    uint8_t  ldro;
    uint8_t  sync_word;
    uint8_t  payload_len;
} NVMA_LoraConfig_t;

#if HW_HAS_GFSK
/* Modem of one direction, stored separately for TX and RX. */
#define NVMA_MODEM_LORA                         0
#define NVMA_MODEM_GFSK                         1

/* GFSK shaping, CRC and address filtering as stored and shown by AT+FSK_*_SET */
#define NVMA_GFSK_SHAPING_OFF                   0
#define NVMA_GFSK_SHAPING_BT03                  1
#define NVMA_GFSK_SHAPING_BT05                  2
#define NVMA_GFSK_SHAPING_BT07                  3
#define NVMA_GFSK_SHAPING_BT1                   4

#define NVMA_GFSK_ADDRESS_OFF                   0
#define NVMA_GFSK_ADDRESS_NODE                  1
#define NVMA_GFSK_ADDRESS_NODE_BROADCAST        2

#define NVMA_GFSK_SYNC_WORD_MAX_BYTES           8

#define NVMA_DEFAULT_MODEM                      NVMA_MODEM_LORA
#define NVMA_DEFAULT_GFSK_BITRATE               50000   // b/s
#define NVMA_DEFAULT_GFSK_FDEV                  25000   // Hz
#define NVMA_DEFAULT_GFSK_RX_BW                 117300  // Hz, an SX126x RX bandwidth
#define NVMA_DEFAULT_GFSK_PREAMBLE              32      // bits
#define NVMA_DEFAULT_GFSK_SHAPING               NVMA_GFSK_SHAPING_BT05
#define NVMA_DEFAULT_GFSK_CRC                   2       // bytes
#define NVMA_DEFAULT_GFSK_CRC_INV               1
#define NVMA_DEFAULT_GFSK_CRC_POLY              0x1021  // CRC-CCITT
#define NVMA_DEFAULT_GFSK_CRC_SEED              0x1D0F
#define NVMA_DEFAULT_GFSK_WHITENING             1
#define NVMA_DEFAULT_GFSK_WHITENING_SEED        0x01FF
#define NVMA_DEFAULT_GFSK_VARIABLE_LEN          1

/* GFSK settings of one direction, stored together by AT+FSK_TX_SET / AT+FSK_RX_SET.
 * power is used only for TX; rx_bw, payload_len and the address fields only for RX. */
typedef struct
{
    uint32_t freq;
    uint32_t bitrate;           // b/s
    uint32_t fdev;              // Hz
    uint32_t rx_bw;             // Hz, one of the SX126x RX bandwidths
    uint16_t preamble;          // bits
    uint16_t crc_poly;
    uint16_t crc_seed;
    uint16_t whitening_seed;    // 9 bits
    uint8_t  sync_word[NVMA_GFSK_SYNC_WORD_MAX_BYTES];
    uint8_t  sync_word_bits;    // 0-64, taken from the start of sync_word
    uint8_t  power;
    uint8_t  shaping;           // NVMA_GFSK_SHAPING_*
    uint8_t  crc;               // CRC length in bytes: 0, 1 or 2
    uint8_t  crc_inv;
    uint8_t  whitening;
    uint8_t  variable_len;      // 1 = length byte sent over the air
    uint8_t  payload_len;       // RX packet length when variable_len is 0
    uint8_t  address_mode;      // NVMA_GFSK_ADDRESS_*
    uint8_t  node_addr;
    uint8_t  broadcast_addr;
} NVMA_GfskConfig_t;
#endif


void NVMA_Init(void);
bool NVMA_InitDefaults(void);
bool NVMA_FactoryReset(void);

/* true when the stored configuration could not be loaded: the dongle runs on
 * defaults, keeps the stored record and accepts only queries and AT+FACTORY_RST. */
bool NVMA_IsReadOnly(void);

void NVMA_Get_LR_Config(bool tx, NVMA_LoraConfig_t *cfg);
void NVMA_Set_LR_Config(bool tx, const NVMA_LoraConfig_t *cfg);

#if HW_HAS_GFSK
void NVMA_Get_FSK_Config(bool tx, NVMA_GfskConfig_t *cfg);
void NVMA_Set_FSK_Config(bool tx, const NVMA_GfskConfig_t *cfg);
uint8_t NVMA_Get_Modem(bool tx);
void NVMA_Set_Modem(bool tx, uint8_t modem);
#endif

void NVMA_Set_LR_Freq_TX(uint32_t freq);
void NVMA_Get_LR_Freq_TX(uint32_t *freq);

void NVMA_Set_LR_Freq_RX(uint32_t freq);
void NVMA_Get_LR_Freq_RX(uint32_t *freq);

void NVMA_Set_LR_TX_Power(uint8_t power);
void NVMA_Get_LR_TX_Power(uint8_t *power);

void NVMA_Set_LR_TX_SF(uint8_t sf);
void NVMA_Get_LR_TX_SF(uint8_t *sf);

void NVMA_Set_LR_RX_SF(uint8_t sf);
void NVMA_Get_LR_RX_SF(uint8_t *sf);

void NVMA_Set_LR_TX_BW(uint8_t bw);
void NVMA_Get_LR_TX_BW(uint8_t *bw);

void NVMA_Set_LR_RX_BW(uint8_t bw);
void NVMA_Get_LR_RX_BW(uint8_t *bw);

void NVMA_Set_LR_TX_IQ(uint8_t iq);
void NVMA_Get_LR_TX_IQ(uint8_t *iq);

void NVMA_Set_LR_RX_IQ(uint8_t iq);
void NVMA_Get_LR_RX_IQ(uint8_t *iq);

void NVMA_Set_LR_TX_CR(uint8_t cr);
void NVMA_Get_LR_TX_CR(uint8_t *cr);

void NVMA_Set_LR_RX_CR(uint8_t cr);
void NVMA_Get_LR_RX_CR(uint8_t *cr);

void NVMA_Set_LR_HeaderMode_TX(uint8_t mode);
void NVMA_Get_LR_HeaderMode_TX(uint8_t *mode);

void NVMA_Set_LR_HeaderMode_RX(uint8_t mode);
void NVMA_Get_LR_HeaderMode_RX(uint8_t *mode);

void NVMA_Set_LR_CRC_TX(uint8_t crc);
void NVMA_Get_LR_CRC_TX(uint8_t *crc);

void NVMA_Set_LR_CRC_RX(uint8_t crc);
void NVMA_Get_LR_CRC_RX(uint8_t *crc);

void NVMA_Set_LR_PreamSize_TX(uint16_t size);
void NVMA_Get_LR_PreamSize_TX(uint16_t *size);

void NVMA_Set_LR_PreamSize_RX(uint16_t size);
void NVMA_Get_LR_PreamSize_RX(uint16_t *size);

void NVMA_Set_LR_SyncWord_TX(uint8_t sync_word);
void NVMA_Get_LR_SyncWord_TX(uint8_t *sync_word);
void NVMA_Set_LR_SyncWord_RX(uint8_t sync_word);
void NVMA_Get_LR_SyncWord_RX(uint8_t *sync_word);

void NVMA_Set_LR_Active_RX_To_UART(uint8_t active);
void NVMA_Get_LR_Active_RX_To_UART(uint8_t *active);

/* Saved packet: length and data are always written and read together. */
bool NVMA_Set_LR_Saved_Packet(const uint8_t *pckt, uint16_t size);
uint16_t NVMA_Get_LR_Saved_Packet(uint8_t *pckt, size_t capacity);

void NVMA_Set_LR_TX_Period_TX(uint32_t period);
void NVMA_Get_LR_TX_Period_TX(uint32_t *period);

void NVMA_Set_RX_To_UART(uint8_t active);
void NVMA_Get_RX_TO_UART(uint8_t *active);

void NVMA_Set_LR_TX_LDRO(uint8_t ldro);
void NVMA_Get_LR_TX_LDRO(uint8_t *ldro);

void NVMA_Set_LR_RX_LDRO(uint8_t ldro);
void NVMA_Get_LR_RX_LDRO(uint8_t *ldro);

void NVMA_Set_LR_RX_PldLen(uint8_t len);
void NVMA_Get_LR_RX_PldLen(uint8_t *len);

void NVMA_Set_UART_Baud(uint32_t baud);
void NVMA_Get_UART_Baud(uint32_t *baud);
bool NVMA_Is_Valid_Baud(uint32_t baud);

void NVMA_Set_RX_Format(uint8_t format);
void NVMA_Get_RX_Format(uint8_t *format);

#endif // NVMA_H