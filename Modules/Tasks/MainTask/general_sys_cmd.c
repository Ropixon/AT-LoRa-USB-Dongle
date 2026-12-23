/**
 * @file general_sys_cmd.c
 * @brief General system command processing
 * @version 0.1
 * @date 2024-11-11
 * 
 * @copyright Copyright (c) 2024
 * 
 */

#include "main.h"
#include "Main_task.h"
#include "general_sys_cmd.h"
#include "NVMA.h"
#include <string.h>
#include <stddef.h>
#include <ctype.h>
#include <strings.h>  // For strcasecmp
#include <stdlib.h>
#include <stdio.h>
#include "AT_cmd.h"
#include "radio_user.h"
#include <errno.h>
#if HW_HAS_AUX_PINS
#include "auxPin_logic.h"
#endif

#define RESPONSE_BUFF_SIZE  32

const AT_CommandLimit_t AT_CommandLimits[] = {
    {SYS_CMD_TX_FREQ, 150000000, 960000000, 9},    // TX frequency in Hz (100 MHz to 960 MHz, max 9 znaků)
    {SYS_CMD_RX_FREQ, 150000000, 960000000, 9},    // RX frequency in Hz (100 MHz to 960 MHz, max 9 znaků)
    {SYS_CMD_TX_POWER, 0, 22, 2},                 // TX power in dBm (0 to 22, max 2 znaky)
    {SYS_CMD_TX_SF, 5, 12, 2},                     // TX spreading factor (5 to 12, max 2 znaky)
    {SYS_CMD_RX_SF, 5, 12, 2},                     // RX spreading factor (5 to 12, max 2 znaky)
    {SYS_CMD_TX_BW, 0, 9, 1},                      // TX bandwidth (0-9, max 1 znak)
    {SYS_CMD_RX_BW, 0, 9, 1},                      // RX bandwidth (0-9, max 1 znak)
    {SYS_CMD_TX_IQ, 0, 1, 1},                      // TX IQ inversion (0 = FALSE, 1 = TRUE, max 1 znak)
    {SYS_CMD_RX_IQ, 0, 1, 1},                      // RX IQ inversion (0 = FALSE, 1 = TRUE, max 1 znak)
    {SYS_CMD_TX_CR, 45, 48, 2},                    // TX coding rate (45 to 48, max 2 znaky)
    {SYS_CMD_RX_CR, 45, 48, 2},                    // RX coding rate (45 to 48, max 2 znaky)
    {SYS_CMD_HEADERMODE_TX, 0, 1, 1},              // TX header mode (0 = FALSE, 1 = TRUE, max 1 znak)
    {SYS_CMD_HEADERMODE_RX, 0, 1, 1},              // RX header mode (0 = FALSE, 1 = TRUE, max 1 znak)
    {SYS_CMD_CRC_TX, 0, 1, 1},                     // TX CRC check (0 = FALSE, 1 = TRUE, max 1 znak)
    {SYS_CMD_CRC_RX, 0, 1, 1},                     // RX CRC check (0 = FALSE, 1 = TRUE, max 1 znak)
    {SYS_CMD_PREAM_SIZE_TX, 1, 65535, 5},          // TX preamble size (1 to 65535, max 5 znaků)
    {SYS_CMD_PREAM_SIZE_RX, 1, 65535, 5},          // RX preamble size (1 to 65535, max 5 znaků)
    {SYS_CMD_RF_TX_HEX, 0, 255, 512},              // RF TX HEX (max 512 znaků pro HEX data)
    {SYS_CMD_RF_TX_TXT, 0, 255, 512},              // RF TX TXT (max 512 znaků pro textová data)
    {SYS_CMD_RF_TX_LBT, 0, 600000, 6},             // RF TX LBT max. odložení v ms (max 6 znaků)
    {SYS_CMD_RF_TX_NVM_PERIOD, 1, 65535, 5},       // RF NVM packet periodic TX period (1 to 65535 ms, max 5 znaků)
    {SYS_CMD_RF_TX_PERIODIC_NVM, 0, 0, 3},         // RF periodic NVM packet TX control (ON/OFF, max 3 znaky)
    {SYS_CMD_RF_SAVE_PCKT_NVM, 0, 255, 512},       // Save RF packet to NVM (max 512 znaků pro HEX data)
    {SYS_CMD_RF_TX_NVM_ONCE, 1, 1, 1},             // Transmit saved NVM packet once (1, max 1 znak)
    {SYS_CMD_RF_PERIOD_STATUS, 0, 1, 1}            // Get periodic TX status (0 = FALSE, 1 = TRUE, max 1 znak)
};





// Timer handle pro periodické RF vysílání
static TimerHandle_t periodicTxTimer = NULL;


const uint32_t AllowedBandwidths[] = {7810, 10420, 15630, 20830, 31250, 41670, 62500, 125000, 250000, 500000};
const size_t AllowedBandwidthCount = sizeof(AllowedBandwidths) / sizeof(AllowedBandwidths[0]);

static bool _GSC_Handle_TX(uint8_t *data, uint8_t size, TickType_t queueTimeout);
static bool _GSC_Queue_TX(uint32_t cmd, uint8_t *data, uint8_t size, uint32_t maxDelayMs, bool force,
                          TickType_t queueTimeout);
static bool _GSC_Handle_MultiSet(bool tx, char *params, bool *rxChanged);
static void _GSC_Print_MultiSet(bool tx);
#if HW_HAS_GFSK
static bool _GSC_Handle_FskSet(bool tx, char *params, bool *rxChanged);
static void _GSC_Print_FskSet(bool tx);
static bool _GSC_TxModemIsLora(void);
#endif
static bool _GSC_Handle_TX_LBT(uint8_t *data);
static bool GetCommandLimits(eATCommands cmd, int32_t *minValue, int32_t *maxValue, size_t *maxLength);
static uint8_t HexStringToByteArray(const char *hexStr, uint8_t *byteArray, size_t byteArraySize);
static void ByteArrayToHexString(const uint8_t *byteArray, size_t arraySize, char *hexStr, size_t hexStrSize);
static bool _GSC_Handle_RX_TO_UART(uint8_t *data, uint8_t size);
#if HW_HAS_AUX_PINS
static bool _GSC_Handle_AUX_PIN_PWM(uint8_t *data, uint8_t size);
static bool _GSC_Handle_AUX_PIN_SET(uint8_t *data, uint8_t size);
static bool _GSC_Handle_AUX_STOP(uint8_t *data, uint8_t size);
#endif
static bool _GSC_RequestRxReconfig(void);
void PeriodicTxTimerCallback(TimerHandle_t xTimer);  // Non-static - used in Main_task.c
static bool StartPeriodicTx(void);
static void StopPeriodicTx(void);
static bool ParseBoolValue(const char *data, uint8_t *value);

/**
 * @brief Parse boolean value accepting both "1"/"0" and "ON"/"OFF" formats
 *
 * @param data Input string
 * @param value Output: 0 or 1
 * @return true if successfully parsed, false otherwise
 */
static bool ParseBoolValue(const char *data, uint8_t *value)
{
    if (strcmp(data, "1") == 0 || strcasecmp(data, "ON") == 0)
    {
        *value = 1;
        return true;
    }
    else if (strcmp(data, "0") == 0 || strcasecmp(data, "OFF") == 0)
    {
        *value = 0;
        return true;
    }
    return false;
}

/**
 * @brief Parse data to uint32_t
 * 
 * @param data 
 * @return uint32_t 
 */
size_t AT_ParseUint32(const uint8_t *data, uint32_t *value, size_t maxLength)
{
    uint32_t result = 0;
    const uint8_t *ptr = data;

    if (*ptr == '\0')
    {
        return 0; // Prázdný řetězec
    }

    size_t len = 0;

    while (*ptr != '\0')
    {
        if (*ptr < '0' || *ptr > '9')
        {
            return 0; // Nečíselný znak
        }

        uint8_t digit = *ptr - '0';

        if (result > (UINT32_MAX - digit) / 10)
        {
            return 0; // Přetečení
        }

        result = result * 10 + digit;
        ptr++;
        len++;
    }

    if (len > maxLength)
    {
        return 0; // Délka přesáhla limit
    }

    *value = result;
    return len;
}


size_t AT_ParseUint16(const uint8_t *data, uint16_t *value, size_t maxLength)
{
    uint16_t result = 0;
    const uint8_t *ptr = data;

    if (*ptr == '\0')
    {
        return 0; // Prázdný řetězec
    }

    size_t len = 0;

    while (*ptr != '\0')
    {
        if (*ptr < '0' || *ptr > '9')
        {
            return 0; // Nečíselný znak
        }

        uint8_t digit = *ptr - '0';

        if (result > (UINT16_MAX - digit) / 10)
        {
            return 0; // Přetečení
        }

        result = result * 10 + digit;
        ptr++;
        len++;
    }

    if (len > maxLength)
    {
        return 0; // Délka přesáhla limit
    }

    *value = result;
    return len;
}


/**
 * @brief Parse data to uint8_t
 * 
 * @param data 
 * @return uint8_t 
 */
size_t AT_ParseUint8(const uint8_t *data, uint8_t *value, size_t maxLength)
{
    uint32_t result = 0;
    const uint8_t *ptr = data;

    if (*ptr == '\0')
    {
        return 0; // Prázdný řetězec
    }

    size_t len = 0;

    while (*ptr != '\0')
    {
        if (*ptr < '0' || *ptr > '9')
        {
            return 0; // Nečíselný znak
        }

        uint8_t digit = *ptr - '0';

        if (result > ((uint32_t)UINT8_MAX - digit) / 10)
        {
            return 0; // Přetečení
        }

        result = result * 10 + digit;
        ptr++;
        len++;
    }

    if (len > maxLength)
    {
        return 0; // Délka přesáhla limit
    }

    *value = (uint8_t)result;
    return len;
}


/**
 * @brief Ask the RF task to restart RX with the stored settings.
 * @return false when the RF queue stayed full; the settings are stored but
 *         RX keeps the previous ones until the next reconfiguration
 */
static bool _GSC_RequestRxReconfig(void)
{
    dataQueue_t txm;
    memset(&txm, 0, sizeof(txm));
    txm.cmd = CMD_RF_RADIO_RECONFIG_RX;
    // Bounded: the RF task may itself wait for space in the main queue
    return RT_SendDataToRFTask(&txm, pdMS_TO_TICKS(500));
}


/**
 * @brief Callback funkce pro periodický TX timer
 * 
 * @param xTimer 
 */
void PeriodicTxTimerCallback(TimerHandle_t xTimer)
{
    // Kontrola zda nebyl timer zastaven (callback mohl být ve frontě)
    // Timer ID se mění okamžitě (ne přes frontu), takže vidíme aktuální stav
    if (pvTimerGetTimerID(xTimer) == NULL)
    {
        return;
    }
    
    uint8_t packet[NVMA_MAX_PACKET_SIZE];
    uint16_t packetSize = NVMA_Get_LR_Saved_Packet(packet, sizeof(packet));

    // The timer restarts after the packet result. Without a queued packet no
    // result comes, so retry one period later. The timer service must not block.
    if (packetSize == 0 || !_GSC_Handle_TX(packet, (uint8_t)packetSize, 0))
    {
        if (xTimerStart(xTimer, 0) != pdPASS)
        {
            vTimerSetTimerID(xTimer, NULL);     // cannot continue: report it as stopped
        }
    }
}

/**
 * @brief Nastaví handle timeru pro periodické vysílání
 *
 * Tato funkce je volána z Main_task.c po vytvoření timeru,
 * aby byl timer handle dostupný pro Start/StopPeriodicTx() funkce.
 *
 * @param timer Handle timeru z FreeRTOS
 */
void GSC_SetPeriodicTxTimer(TimerHandle_t timer)
{
    periodicTxTimer = timer;
}

/**
 * @brief Spustí periodické RF vysílání
 *
 * Načte periodu z NVM a spustí timer. Pokud timer již běží,
 * restartuje ho s novou periodou z NVM.
 */
static bool StartPeriodicTx(void)
{
    if (periodicTxTimer == NULL)
    {
        AT_SendStringResponse("ERROR: Periodic TX timer not initialized\r\n");
        return false;
    }

    // Načtení periody z NVM
    uint32_t period;
    NVMA_Get_LR_TX_Period_TX(&period);

    // Nastavení timer ID na non-NULL (active flag)
    // Pokud již běží, restart s novou periodou z NVM
    vTimerSetTimerID(periodicTxTimer, (void*)1);

    // Změna periody a start/restart timeru
    if (xTimerChangePeriod(periodicTxTimer, pdMS_TO_TICKS(period), 0) != pdPASS ||
        xTimerStart(periodicTxTimer, 0) != pdPASS)
    {
        vTimerSetTimerID(periodicTxTimer, NULL);
        AT_SendStringResponse("ERROR: Periodic TX not started\r\n");
        return false;
    }

    AT_SendStringResponse("OK: Periodic TX started\r\n");
    return true;
}

/**
 * @brief Zastaví periodické RF vysílání
 *
 * Nastaví timer ID na NULL (callback se tím pádem přeskočí)
 * a zastaví timer.
 */
static void StopPeriodicTx(void)
{
    if (periodicTxTimer == NULL)
    {
        AT_SendStringResponse("ERROR: Periodic TX timer not initialized\r\n");
        return;
    }

    // Nastavení timer ID na NULL (stopped flag) - callback toto zkontroluje
    vTimerSetTimerID(periodicTxTimer, NULL);

    // Zastavení timeru
    xTimerStop(periodicTxTimer, 0);

   // AT_SendStringResponse("OK: Periodic TX stopped\r\n");
}


/* Parameters of AT+LR_TX_SET / AT+LR_RX_SET, in the order of the query output.
 * SYS_CMD_NONE marks a parameter that does not exist for that direction. */
typedef enum
{
    MULTISET_U32,
    MULTISET_U16,
    MULTISET_U8,
    MULTISET_HEX8
} multiset_type_t;

typedef struct
{
    const char      *key;
    eATCommands     txCmd;
    eATCommands     rxCmd;
    size_t          offset;     // field in NVMA_LoraConfig_t
    multiset_type_t type;
    uint32_t        minValue;   // used when AT_CommandLimits has no entry
    uint32_t        maxValue;
} multiset_param_t;

static const multiset_param_t MultiSetParams[] = {
    {"SF",         SYS_CMD_TX_SF,         SYS_CMD_RX_SF,         offsetof(NVMA_LoraConfig_t, sf),          MULTISET_U8,   5, 12},
    {"BW",         SYS_CMD_TX_BW,         SYS_CMD_RX_BW,         offsetof(NVMA_LoraConfig_t, bw),          MULTISET_U8,   0, 9},
    {"CR",         SYS_CMD_TX_CR,         SYS_CMD_RX_CR,         offsetof(NVMA_LoraConfig_t, cr),          MULTISET_U8,   45, 48},
    {"FREQ",       SYS_CMD_TX_FREQ,       SYS_CMD_RX_FREQ,       offsetof(NVMA_LoraConfig_t, freq),        MULTISET_U32,  150000000, 960000000},
    {"IQINV",      SYS_CMD_TX_IQ,         SYS_CMD_RX_IQ,         offsetof(NVMA_LoraConfig_t, iq),          MULTISET_U8,   0, 1},
    {"HEADERMODE", SYS_CMD_HEADERMODE_TX, SYS_CMD_HEADERMODE_RX, offsetof(NVMA_LoraConfig_t, header_mode), MULTISET_U8,   0, 1},
    {"CRC",        SYS_CMD_CRC_TX,        SYS_CMD_CRC_RX,        offsetof(NVMA_LoraConfig_t, crc),         MULTISET_U8,   0, 1},
    {"PREAMBLE",   SYS_CMD_PREAM_SIZE_TX, SYS_CMD_PREAM_SIZE_RX, offsetof(NVMA_LoraConfig_t, preamble),    MULTISET_U16,  1, 65535},
    {"LDRO",       SYS_CMD_TX_LDRO,       SYS_CMD_RX_LDRO,       offsetof(NVMA_LoraConfig_t, ldro),        MULTISET_U8,   0, 2},
    {"POWER",      SYS_CMD_TX_POWER,      SYS_CMD_NONE,          offsetof(NVMA_LoraConfig_t, power),       MULTISET_U8,   0, 22},
    {"SYNCWORD",   SYS_CMD_TX_SYNCWORD,   SYS_CMD_RX_SYNCWORD,   offsetof(NVMA_LoraConfig_t, sync_word),   MULTISET_HEX8, 0, 255},
    {"PAYLOADLEN", SYS_CMD_NONE,          SYS_CMD_RX_PLDLEN,     offsetof(NVMA_LoraConfig_t, payload_len), MULTISET_U8,   0, 255},
};

/**
 * @brief Query of AT+LR_TX_SET? / AT+LR_RX_SET?: one KEY:value line per parameter.
 */
static void _GSC_Print_MultiSet(bool tx)
{
    for (size_t i = 0; i < sizeof(MultiSetParams) / sizeof(MultiSetParams[0]); i++)
    {
        eATCommands cmd = tx ? MultiSetParams[i].txCmd : MultiSetParams[i].rxCmd;
        if (cmd == SYS_CMD_NONE)
        {
            continue;
        }

        AT_SendStringResponse((char *)MultiSetParams[i].key);
        AT_SendStringResponse(":");
        // The single-parameter query prints the value with CRLF
        if (!GSC_ProcessCommand(cmd, (uint8_t *)"?", 1))
        {
            AT_SendStringResponse("ERROR");
        }
        AT_SendStringResponse("\r\n");
    }
}

/**
 * @brief Parse one KEY:value pair into the working configuration.
 * @return true when the value is valid, otherwise an ERROR line was sent
 */
static bool _GSC_Parse_MultiSetParam(bool tx, const char *key, const char *value, NVMA_LoraConfig_t *cfg)
{
    char msg[64];
    const multiset_param_t *param = NULL;
    eATCommands cmd = SYS_CMD_NONE;

    for (size_t i = 0; i < sizeof(MultiSetParams) / sizeof(MultiSetParams[0]); i++)
    {
        if (strcasecmp(key, MultiSetParams[i].key) == 0)
        {
            param = &MultiSetParams[i];
            cmd = tx ? param->txCmd : param->rxCmd;
            break;
        }
    }

    if (param == NULL || cmd == SYS_CMD_NONE)
    {
        snprintf(msg, sizeof(msg), "ERROR: Unknown parameter %s\r\n", key);
        AT_SendStringResponse(msg);
        return false;
    }

    int32_t minValue = (int32_t)param->minValue;
    int32_t maxValue = (int32_t)param->maxValue;
    size_t maxLength = 10;
    uint32_t number = 0;
    bool valid;

    GetCommandLimits(cmd, &minValue, &maxValue, &maxLength);

    if (param->type == MULTISET_HEX8)
    {
        uint8_t byte;
        valid = (HexStringToByteArray(value, &byte, 1) == 1);
        number = byte;
    }
    else
    {
        valid = (AT_ParseUint32((const uint8_t *)value, &number, maxLength) != 0);
    }

    if (!valid)
    {
        snprintf(msg, sizeof(msg), "ERROR: Invalid %s value\r\n", param->key);
        AT_SendStringResponse(msg);
        return false;
    }

    if (number < (uint32_t)minValue || number > (uint32_t)maxValue)
    {
        snprintf(msg, sizeof(msg), "ERROR: %s value out of limit\r\n", param->key);
        AT_SendStringResponse(msg);
        return false;
    }

    uint8_t *field = (uint8_t *)cfg + param->offset;
    switch (param->type)
    {
        case MULTISET_U32:
        {
            uint32_t v = number;
            memcpy(field, &v, sizeof(v));
            break;
        }
        case MULTISET_U16:
        {
            uint16_t v = (uint16_t)number;
            memcpy(field, &v, sizeof(v));
            break;
        }
        default:
            *field = (uint8_t)number;
            break;
    }
    return true;
}

/**
 * @brief AT+LR_TX_SET / AT+LR_RX_SET=KEY:value,... - any subset of parameters.
 *        All values are checked first; on any error nothing changes. A valid
 *        command is stored with one write and needs one RX reconfiguration.
 *
 * @param rxChanged set to true when the RX configuration changed
 * @return true on success (caller sends one OK), false after an ERROR line
 */
static bool _GSC_Handle_MultiSet(bool tx, char *params, bool *rxChanged)
{
    NVMA_LoraConfig_t current;
    NVMA_LoraConfig_t next;

    if (params[0] == '\0')
    {
        AT_SendStringResponse("ERROR: No parameters\r\n");
        return false;
    }

    NVMA_Get_LR_Config(tx, &current);
    next = current;

    // Split by hand: strtok() would silently skip empty items such as "SF:9,,BW:7"
    char *token = params;
    while (token != NULL)
    {
        char *separator = strchr(token, ',');
        if (separator != NULL)
        {
            *separator = '\0';
        }

        char *value = strchr(token, ':');
        if (value == NULL || value == token || value[1] == '\0')
        {
            AT_SendStringResponse("ERROR: Invalid parameter format, use KEY:value\r\n");
            return false;
        }
        *value++ = '\0';

        if (!_GSC_Parse_MultiSetParam(tx, token, value, &next))
        {
            return false;
        }
        token = (separator != NULL) ? separator + 1 : NULL;
    }

    if (memcmp(&next, &current, sizeof(next)) != 0)
    {
        NVMA_Set_LR_Config(tx, &next);
        if (!tx)
        {
            *rxChanged = true;
        }
    }
    return true;
}


#if HW_HAS_GFSK
/* ------------------------------------------------------------------------- */
/* GFSK: AT+FSK_TX_SET / AT+FSK_RX_SET                                        */
/* ------------------------------------------------------------------------- */

typedef enum
{
    FSKSET_U32,
    FSKSET_U16,
    FSKSET_U8,
    FSKSET_HEX8,
    FSKSET_HEX16,
    FSKSET_RXBW,        // one of GfskRxBandwidths
    FSKSET_SHAPING,     // GfskShapingNames
    FSKSET_ADDRESS,     // GfskAddressNames
    FSKSET_SYNCWORD,    // hex, 1-8 bytes, or NONE
} fskset_type_t;

typedef struct
{
    const char      *key;
    bool            tx;         // exists for TX
    bool            rx;         // exists for RX
    size_t          offset;     // field in NVMA_GfskConfig_t
    fskset_type_t   type;
    uint32_t        minValue;
    uint32_t        maxValue;
} fskset_param_t;

/* Order of the query output. Bounds: bit rate per SX1261/2 datasheet; the
 * deviation limit leaves room for narrow settings such as 600 b/s, 400 Hz. */
static const fskset_param_t FskSetParams[] = {
    {"FREQ",          true,  true,  offsetof(NVMA_GfskConfig_t, freq),           FSKSET_U32,      150000000, 960000000},
    {"POWER",         true,  false, offsetof(NVMA_GfskConfig_t, power),          FSKSET_U8,       0, 22},
    {"BITRATE",       true,  true,  offsetof(NVMA_GfskConfig_t, bitrate),        FSKSET_U32,      600, 300000},
    {"FDEV",          true,  true,  offsetof(NVMA_GfskConfig_t, fdev),           FSKSET_U32,      100, 200000},
    {"RXBW",          false, true,  offsetof(NVMA_GfskConfig_t, rx_bw),          FSKSET_RXBW,     0, 0},
    {"SHAPING",       true,  true,  offsetof(NVMA_GfskConfig_t, shaping),        FSKSET_SHAPING,  0, 0},
    {"PREAMBLE",      true,  true,  offsetof(NVMA_GfskConfig_t, preamble),       FSKSET_U16,      1, 65535},
    {"SYNCWORD",      true,  true,  offsetof(NVMA_GfskConfig_t, sync_word),      FSKSET_SYNCWORD, 0, 0},
    {"SYNCWORDLEN",   true,  true,  offsetof(NVMA_GfskConfig_t, sync_word_bits), FSKSET_U8,       0, 64},
    {"CRC",           true,  true,  offsetof(NVMA_GfskConfig_t, crc),            FSKSET_U8,       0, 2},
    {"CRCINV",        true,  true,  offsetof(NVMA_GfskConfig_t, crc_inv),        FSKSET_U8,       0, 1},
    {"CRCPOLY",       true,  true,  offsetof(NVMA_GfskConfig_t, crc_poly),       FSKSET_HEX16,    0, 0xFFFF},
    {"CRCSEED",       true,  true,  offsetof(NVMA_GfskConfig_t, crc_seed),       FSKSET_HEX16,    0, 0xFFFF},
    {"WHITENING",     true,  true,  offsetof(NVMA_GfskConfig_t, whitening),      FSKSET_U8,       0, 1},
    {"WHITENINGSEED", true,  true,  offsetof(NVMA_GfskConfig_t, whitening_seed), FSKSET_HEX16,    0, 0x1FF},
    {"VARIABLE",      true,  true,  offsetof(NVMA_GfskConfig_t, variable_len),   FSKSET_U8,       0, 1},
    {"PAYLOADLEN",    false, true,  offsetof(NVMA_GfskConfig_t, payload_len),    FSKSET_U8,       1, 255},
    {"ADDRESS",       false, true,  offsetof(NVMA_GfskConfig_t, address_mode),   FSKSET_ADDRESS,  0, 0},
    {"NODEADDR",      false, true,  offsetof(NVMA_GfskConfig_t, node_addr),      FSKSET_HEX8,     0, 0xFF},
    {"BROADCASTADDR", false, true,  offsetof(NVMA_GfskConfig_t, broadcast_addr), FSKSET_HEX8,     0, 0xFF},
};

/* SX126x GFSK RX bandwidths (double side band) in Hz */
static const uint32_t GfskRxBandwidths[] = {
    4800, 5800, 7300, 9700, 11700, 14600, 19500, 23400, 29300, 39000, 46900,
    58600, 78200, 93800, 117300, 156200, 187200, 234300, 312000, 373600, 467000
};

/* Index = NVMA_GFSK_SHAPING_* / NVMA_GFSK_ADDRESS_* */
static const char *const GfskShapingNames[] = {"OFF", "BT0.3", "BT0.5", "BT0.7", "BT1"};
static const char *const GfskAddressNames[] = {"OFF", "NODE", "NODE_BROADCAST"};

static bool _GSC_TxModemIsLora(void)
{
    return NVMA_Get_Modem(true) == NVMA_MODEM_LORA;
}

/**
 * @brief Hexadecimal number of 1 to maxDigits digits, without prefix.
 */
static bool _GSC_ParseHex(const char *text, uint32_t *value, size_t maxDigits)
{
    size_t length = strlen(text);
    if (length == 0 || length > maxDigits)
    {
        return false;
    }
    for (size_t i = 0; i < length; i++)
    {
        if (!isxdigit((unsigned char)text[i]))
        {
            return false;
        }
    }
    *value = (uint32_t)strtoul(text, NULL, 16);
    return true;
}

static bool _GSC_ParseName(const char *text, const char *const *names, size_t count, uint8_t *value)
{
    for (size_t i = 0; i < count; i++)
    {
        if (strcasecmp(text, names[i]) == 0)
        {
            *value = (uint8_t)i;
            return true;
        }
    }
    return false;
}

/**
 * @brief Query of AT+FSK_TX_SET? / AT+FSK_RX_SET?: one KEY:value line per parameter.
 */
static void _GSC_Print_FskSet(bool tx)
{
    NVMA_GfskConfig_t cfg;
    char line[48];

    NVMA_Get_FSK_Config(tx, &cfg);
    for (size_t i = 0; i < sizeof(FskSetParams) / sizeof(FskSetParams[0]); i++)
    {
        const fskset_param_t *param = &FskSetParams[i];
        const uint8_t *field = (const uint8_t *)&cfg + param->offset;
        uint32_t u32 = 0;
        uint16_t u16 = 0;

        if (!(tx ? param->tx : param->rx))
        {
            continue;
        }

        switch (param->type)
        {
            case FSKSET_U32:
            case FSKSET_RXBW:
                memcpy(&u32, field, sizeof(u32));
                snprintf(line, sizeof(line), "%s:%lu\r\n", param->key, (unsigned long)u32);
                break;
            case FSKSET_U16:
                memcpy(&u16, field, sizeof(u16));
                snprintf(line, sizeof(line), "%s:%u\r\n", param->key, (unsigned int)u16);
                break;
            case FSKSET_HEX16:
                memcpy(&u16, field, sizeof(u16));
                snprintf(line, sizeof(line), "%s:%04X\r\n", param->key, (unsigned int)u16);
                break;
            case FSKSET_HEX8:
                snprintf(line, sizeof(line), "%s:%02X\r\n", param->key, *field);
                break;
            case FSKSET_SHAPING:
                snprintf(line, sizeof(line), "%s:%s\r\n", param->key,
                         (*field < sizeof(GfskShapingNames) / sizeof(GfskShapingNames[0])) ? GfskShapingNames[*field] : "?");
                break;
            case FSKSET_ADDRESS:
                snprintf(line, sizeof(line), "%s:%s\r\n", param->key,
                         (*field < sizeof(GfskAddressNames) / sizeof(GfskAddressNames[0])) ? GfskAddressNames[*field] : "?");
                break;
            case FSKSET_SYNCWORD:
            {
                // Only the bytes the sync word length uses
                size_t bytes = (cfg.sync_word_bits + 7u) / 8u;
                char hex[2 * NVMA_GFSK_SYNC_WORD_MAX_BYTES + 1];
                if (bytes == 0)
                {
                    snprintf(line, sizeof(line), "%s:NONE\r\n", param->key);
                }
                else
                {
                    ByteArrayToHexString(cfg.sync_word, bytes, hex, sizeof(hex));
                    snprintf(line, sizeof(line), "%s:%s\r\n", param->key, hex);
                }
                break;
            }
            default:
                snprintf(line, sizeof(line), "%s:%u\r\n", param->key, *field);
                break;
        }
        AT_SendStringResponse(line);
    }
}

/**
 * @brief Parse one KEY:value pair into the working GFSK configuration.
 *
 * @param syncBytes set to the byte count of a given SyncWord (0 = NONE)
 * @param syncGiven / syncLenGiven set when SyncWord / SyncWordLen were given
 * @return true when the value is valid, otherwise an ERROR line was sent
 */
static bool _GSC_Parse_FskSetParam(bool tx, const char *key, const char *value, NVMA_GfskConfig_t *cfg,
                                   uint8_t *syncBytes, bool *syncGiven, bool *syncLenGiven)
{
    char msg[64];
    const fskset_param_t *param = NULL;

    for (size_t i = 0; i < sizeof(FskSetParams) / sizeof(FskSetParams[0]); i++)
    {
        if (strcasecmp(key, FskSetParams[i].key) == 0)
        {
            param = &FskSetParams[i];
            break;
        }
    }

    if (param == NULL || !(tx ? param->tx : param->rx))
    {
        snprintf(msg, sizeof(msg), "ERROR: Unknown parameter %s\r\n", key);
        AT_SendStringResponse(msg);
        return false;
    }

    uint8_t *field = (uint8_t *)cfg + param->offset;
    uint32_t number = 0;
    bool valid = false;
    bool inRange = true;

    switch (param->type)
    {
        case FSKSET_U32:
        case FSKSET_U16:
        case FSKSET_U8:
            valid = (AT_ParseUint32((const uint8_t *)value, &number, 10) != 0);
            inRange = (number >= param->minValue && number <= param->maxValue);
            break;
        case FSKSET_HEX8:
            valid = _GSC_ParseHex(value, &number, 2);
            inRange = (number <= param->maxValue);
            break;
        case FSKSET_HEX16:
            valid = _GSC_ParseHex(value, &number, 4);
            inRange = (number <= param->maxValue);
            break;
        case FSKSET_RXBW:
            valid = (AT_ParseUint32((const uint8_t *)value, &number, 10) != 0);
            inRange = false;
            for (size_t i = 0; i < sizeof(GfskRxBandwidths) / sizeof(GfskRxBandwidths[0]); i++)
            {
                if (number == GfskRxBandwidths[i])
                {
                    inRange = true;
                    break;
                }
            }
            break;
        case FSKSET_SHAPING:
        {
            uint8_t index = 0;
            valid = _GSC_ParseName(value, GfskShapingNames,
                                   sizeof(GfskShapingNames) / sizeof(GfskShapingNames[0]), &index);
            if (valid)
            {
                number = index;
            }
            break;
        }
        case FSKSET_ADDRESS:
        {
            uint8_t index = 0;
            valid = _GSC_ParseName(value, GfskAddressNames,
                                   sizeof(GfskAddressNames) / sizeof(GfskAddressNames[0]), &index);
            if (valid)
            {
                number = index;
            }
            break;
        }
        case FSKSET_SYNCWORD:
        {
            uint8_t bytes[NVMA_GFSK_SYNC_WORD_MAX_BYTES] = {0};
            uint8_t count = 0;
            if (strcasecmp(value, "NONE") == 0)
            {
                valid = true;
            }
            else
            {
                count = HexStringToByteArray(value, bytes, sizeof(bytes));
                valid = (count != 0);
            }
            if (valid)
            {
                memcpy(cfg->sync_word, bytes, sizeof(bytes));
                *syncBytes = count;
                *syncGiven = true;
            }
            break;
        }
        default:
            break;
    }

    if (!valid)
    {
        snprintf(msg, sizeof(msg), "ERROR: Invalid %s value\r\n", param->key);
        AT_SendStringResponse(msg);
        return false;
    }
    if (!inRange)
    {
        snprintf(msg, sizeof(msg), "ERROR: %s value out of limit\r\n", param->key);
        AT_SendStringResponse(msg);
        return false;
    }

    switch (param->type)
    {
        case FSKSET_U32:
        case FSKSET_RXBW:
        {
            uint32_t v = number;
            memcpy(field, &v, sizeof(v));
            break;
        }
        case FSKSET_U16:
        case FSKSET_HEX16:
        {
            uint16_t v = (uint16_t)number;
            memcpy(field, &v, sizeof(v));
            break;
        }
        case FSKSET_SYNCWORD:
            break;      // stored above
        default:
            *field = (uint8_t)number;
            break;
    }

    if (param->offset == offsetof(NVMA_GfskConfig_t, sync_word_bits))
    {
        *syncLenGiven = true;
    }
    return true;
}

/**
 * @brief AT+FSK_TX_SET / AT+FSK_RX_SET=KEY:value,... - any subset of parameters.
 *        All values are checked first; on any error nothing changes. A valid
 *        command is stored with one write and needs one RX reconfiguration.
 *        SyncWord without SyncWordLen sets the length to all its bytes.
 *
 * @param rxChanged set to true when the RX configuration changed
 * @return true on success (caller sends one OK), false after an ERROR line
 */
static bool _GSC_Handle_FskSet(bool tx, char *params, bool *rxChanged)
{
    NVMA_GfskConfig_t current;
    NVMA_GfskConfig_t next;
    uint8_t syncBytes = 0;
    bool syncGiven = false;
    bool syncLenGiven = false;

    if (params[0] == '\0')
    {
        AT_SendStringResponse("ERROR: No parameters\r\n");
        return false;
    }

    NVMA_Get_FSK_Config(tx, &current);
    next = current;

    // Split by hand: strtok() would silently skip empty items
    char *token = params;
    while (token != NULL)
    {
        char *separator = strchr(token, ',');
        if (separator != NULL)
        {
            *separator = '\0';
        }

        char *value = strchr(token, ':');
        if (value == NULL || value == token || value[1] == '\0')
        {
            AT_SendStringResponse("ERROR: Invalid parameter format, use KEY:value\r\n");
            return false;
        }
        *value++ = '\0';

        if (!_GSC_Parse_FskSetParam(tx, token, value, &next, &syncBytes, &syncGiven, &syncLenGiven))
        {
            return false;
        }
        token = (separator != NULL) ? separator + 1 : NULL;
    }

    if (syncGiven && !syncLenGiven)
    {
        next.sync_word_bits = (uint8_t)(syncBytes * 8u);
    }
    else if (syncGiven && next.sync_word_bits > syncBytes * 8u)
    {
        AT_SendStringResponse("ERROR: SYNCWORDLEN longer than SYNCWORD\r\n");
        return false;
    }

    if (memcmp(&next, &current, sizeof(next)) != 0)
    {
        NVMA_Set_FSK_Config(tx, &next);
        if (!tx)
        {
            *rxChanged = true;
        }
    }
    return true;
}
#endif /* HW_HAS_GFSK */


/**
 * @brief Return uint32_t value as a string
 * 
 * @param value 
 * @param response 
 * @param response_size 
 */
static void AT_FormatUint32Response(uint32_t value, uint8_t *response, uint16_t *response_size)
{
    *response_size = snprintf((char *)response, RESPONSE_BUFF_SIZE, "%lu\r\n", (unsigned long) value);
}

static void AT_FormatUint16Response(uint16_t value, uint8_t *response, uint16_t *response_size)
{
    *response_size = snprintf((char *)response, RESPONSE_BUFF_SIZE, "%u\r\n", (unsigned int) value);
}


/**
 * @brief Return uint8_t value as a string
 * 
 * @param value 
 * @param response 
 * @param response_size 
 */
static void AT_FormatUint8Response(uint8_t value, uint8_t *response, uint16_t *response_size)
{   
    *response_size = snprintf((char *)response, RESPONSE_BUFF_SIZE, "%u\r\n", value);
    //*response_size = sprintf((char *)response, "%u", value);
}

/**
 * @brief Get command limits
 * 
 * @param cmd 
 * @param minValue 
 * @param maxValue 
 * @return true 
 * @return false 
 */
static bool GetCommandLimits(eATCommands cmd, int32_t *minValue, int32_t *maxValue, size_t *maxLength)
{
    for (uint16_t i = 0; i < sizeof(AT_CommandLimits) / sizeof(AT_CommandLimits[0]); i++)
    {
        if (AT_CommandLimits[i].cmd == cmd)
        {
            if (minValue) *minValue = AT_CommandLimits[i].minValue;
            if (maxValue) *maxValue = AT_CommandLimits[i].maxValue;
            if (maxLength) *maxLength = AT_CommandLimits[i].maxLength;
            return true;
        }
    }
    return false; // Pokud nebyl příkaz nalezen
}


/**
 * @brief Convert hex string to uint8_t array
 * 
 * @param hexStr 
 * @param byteArray 
 * @param byteArraySize 
 * @return true 
 * @return false 
 */
static uint8_t HexStringToByteArray(const char *hexStr, uint8_t *byteArray, size_t byteArraySize)
{
    size_t hexStrLen = strlen(hexStr);
    if (byteArraySize > NVMA_MAX_PACKET_SIZE)
    {
        byteArraySize = NVMA_MAX_PACKET_SIZE;   // the result must fit into uint8_t
    }
    if (hexStrLen == 0 || hexStrLen % 2 != 0 || hexStrLen / 2 > byteArraySize)
    {
        return 0;
    }

    // Check every digit before writing: byteArray may share memory with hexStr
    for (size_t i = 0; i < hexStrLen; i++)
    {
        if (!isxdigit((unsigned char)hexStr[i]))
        {
            return 0;
        }
    }

    for (size_t i = 0; i < hexStrLen; i += 2)
    {
        char byteStr[3] = {hexStr[i], hexStr[i + 1], '\0'};
        byteArray[i / 2] = (uint8_t)strtoul(byteStr, NULL, 16);
    }

    return (uint8_t)(hexStrLen / 2);
}

/**
 * @brief Convert uint8_t array to hex string
 * 
 * @param byteArray 
 * @param arraySize 
 * @param hexStr 
 * @param hexStrSize 
 */
static void ByteArrayToHexString(const uint8_t *byteArray, size_t arraySize, char *hexStr, size_t hexStrSize)
{
    if (hexStrSize < (arraySize * 2 + 1))
    {
        return; // Nedostatečná velikost bufferu
    }

    for (size_t i = 0; i < arraySize; i++)
    {
        snprintf(&hexStr[i * 2], 3, "%02X", byteArray[i]);
    }
    hexStr[arraySize * 2] = '\0';
}

/**
 * @brief Process system command
 * 
 * @param cmd 
 * @param data 
 * @param size 
 * @return true 
 * @return false 
 */
bool GSC_ProcessCommand(eATCommands cmd, uint8_t *data, uint16_t size)
{
    UNUSED(size);
    char response[RESPONSE_BUFF_SIZE];
    uint16_t response_size = 0;
    bool isQuery = (data[0] == '?' && data[1] == '\0');
    bool hasResponse = false;
    bool commandHandled = true;
    bool constrained = false;
    size_t maxLength;
    bool reconfigure_rx = false;

    int32_t minValue, maxValue;

    // Unreadable stored configuration: allow only queries and commands that
    // neither transmit nor change settings, until AT+FACTORY_RST. Transmit
    // commands take any data, "?" included, so they are refused outright.
    bool transmits = (cmd == SYS_CMD_RF_TX_HEX || cmd == SYS_CMD_RF_TX_TXT ||
                      cmd == SYS_CMD_RF_TX_LBT || cmd == SYS_CMD_RF_TX_NVM_ONCE);
    bool readOnlySafe = (isQuery && !transmits) ||
                        cmd == SYS_CMD_RF_GET_TOA || cmd == SYS_CMD_RF_GET_TSYM || cmd == SYS_CMD_RF_CAD;
    if (!readOnlySafe && NVMA_IsReadOnly())
    {
        AT_SendStringResponse("ERROR: Stored configuration unreadable, use AT+FACTORY_RST\r\n");
        return false;
    }

    switch (cmd)
    {   
        case SYS_CMD_TX_FREQ:
        {   
            uint32_t freq;
            if (isQuery)
            {
                NVMA_Get_LR_Freq_TX(&freq);
                AT_FormatUint32Response(freq, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (AT_ParseUint32(data, &freq,maxLength) == 0)
                {
                    AT_SendStringResponse("ERROR: Invalid TX_FREQ value\r\n");
                    commandHandled = false;
                    break;
                }

               
                freq = Constrain_u32(freq, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: TX_FREQ value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_Freq_TX(freq);
            }
            break;
        }

        case SYS_CMD_RX_FREQ:
        {
            uint32_t freq;
            if (isQuery)
            {
                NVMA_Get_LR_Freq_RX(&freq);
                AT_FormatUint32Response(freq, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {   
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint32(data, &freq,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid RX_FREQ value\r\n");
                    commandHandled = false;
                    break;
                }
              
                freq = Constrain_u32(freq, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: RX_FREQ value out of limit\r\n");
                    commandHandled = false;
                    break;
                }

                NVMA_Set_LR_Freq_RX(freq);
                reconfigure_rx = true;
            }
            break;
        }

        case SYS_CMD_TX_POWER:
        {
            uint8_t power;
            if (isQuery)
            {
                NVMA_Get_LR_TX_Power(&power);
                AT_FormatUint8Response(power, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {   
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint8(data, &power,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid TX_POWER value\r\n");
                    commandHandled = false;
                    break;
                }
                
                power = Constrain_u8(power, minValue, maxValue, &constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: TX_POWER value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_TX_Power(power);
            }
            break;
        }

        case SYS_CMD_TX_SF:
        {   
            uint8_t sf;
            if (isQuery)
            {
                NVMA_Get_LR_TX_SF(&sf);
                AT_FormatUint8Response(sf, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {   
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint8(data, &sf,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid TX_SF value\r\n");
                    commandHandled = false;
                    break;
                }
              
                sf = Constrain_u8(sf, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: TX_SF value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_TX_SF(sf);
            }
            break;
        }

        case SYS_CMD_RX_SF:
        {   
            uint8_t sf;
            if (isQuery)
            {
                NVMA_Get_LR_RX_SF(&sf);
                AT_FormatUint8Response(sf, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {   
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint8(data, &sf,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid RX_SF value\r\n");
                    commandHandled = false;
                    break;
                }
                
                sf = Constrain_u8(sf, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: RX_SF value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_RX_SF(sf);
                reconfigure_rx = true;
            }
            break;
        }

        case SYS_CMD_TX_BW:
        {   
            uint8_t bw;
            if (isQuery)
            {
                NVMA_Get_LR_TX_BW(&bw);
                AT_FormatUint32Response(bw, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {   
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint8(data, &bw,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid TX_BW value\r\n");
                    commandHandled = false;
                    break;
                }
               
                bw = Constrain_u8(bw, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: TX_BW value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_TX_BW(bw);
            }
            break;
        }

        case SYS_CMD_RX_BW:
        {   
            uint8_t bw;
            if (isQuery)
            {
                NVMA_Get_LR_RX_BW(&bw);
                AT_FormatUint32Response(bw, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {   
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint8(data, &bw,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid RX_BW value\r\n");
                    commandHandled = false;
                    break;
                }
                
                bw = Constrain_u8(bw, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: RX_BW value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_RX_BW(bw);
                reconfigure_rx = true;
            }
            break;
        }

        case SYS_CMD_TX_IQ:
        {   
            uint8_t iq;
            if (isQuery)
            {
                NVMA_Get_LR_TX_IQ(&iq);
                AT_FormatUint8Response(iq, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {   
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint8(data, &iq,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid TX_IQ value\r\n");
                    commandHandled = false;
                    break;
                }
               
                iq = Constrain_u8(iq, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: TX_IQ value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_TX_IQ(iq);
            }
            break;
        }

        case SYS_CMD_RX_IQ:
        {   
            uint8_t iq;
            if (isQuery)
            {
                NVMA_Get_LR_RX_IQ(&iq);
                AT_FormatUint8Response(iq, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint8(data, &iq,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid RX_IQ value\r\n");
                    commandHandled = false;
                    break;
                }
                
                iq = Constrain_u8(iq, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: RX_IQ value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_RX_IQ(iq);
                reconfigure_rx = true;
            }
            break;
        }

        case SYS_CMD_TX_CR:
        {   
            uint8_t cr;
            if (isQuery)
            {
                NVMA_Get_LR_TX_CR(&cr);
                AT_FormatUint8Response(cr, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint8(data, &cr,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid TX_CR value\r\n");
                    commandHandled = false;
                    break;
                }
               
                cr = Constrain_u8(cr, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: TX_CR value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_TX_CR(cr);
            }
            break;
        }

        case SYS_CMD_RX_CR:
        {   
            uint8_t cr;
            if (isQuery)
            {
                NVMA_Get_LR_RX_CR(&cr);
                AT_FormatUint8Response(cr, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {   
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint8(data, &cr,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid RX_CR value\r\n");
                    commandHandled = false;
                    break;
                }
                    
                cr = Constrain_u8(cr, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: RX_CR value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_RX_CR(cr);
                reconfigure_rx = true;
            }
            break;
        }

         case SYS_CMD_TX_SYNCWORD:
        {
            uint8_t sync;
            if (isQuery)
            {
                NVMA_Get_LR_SyncWord_TX(&sync);
                snprintf(response, sizeof(response), "%02X\r\n", sync);
                hasResponse = true;
            }
            else
            {
                // Use HexStringToByteArray for consistent hex parsing
                uint8_t syncByte;
                if (HexStringToByteArray((char*)data, &syncByte, 1) != 1)
                {
                    AT_SendStringResponse("ERROR: TX_SYNCWORD must be 2 hex digits (e.g. 12 or 34)\r\n");
                    commandHandled = false;
                    break;
                }
                NVMA_Set_LR_SyncWord_TX(syncByte);
            }
            break;
        }

        case SYS_CMD_RX_SYNCWORD:
        {
            uint8_t sync;
            if (isQuery)
            {
                NVMA_Get_LR_SyncWord_RX(&sync);
                snprintf(response, sizeof(response), "%02X\r\n", sync);
                hasResponse = true;
            }
            else
            {
                // Use HexStringToByteArray for consistent hex parsing
                uint8_t syncByte;
                if (HexStringToByteArray((char*)data, &syncByte, 1) != 1)
                {
                    AT_SendStringResponse("ERROR: RX_SYNCWORD must be 2 hex digits (e.g. 12 or 34)\r\n");
                    commandHandled = false;
                    break;
                }
                NVMA_Set_LR_SyncWord_RX(syncByte);
                reconfigure_rx = true;
            }
            break;
        }

        case SYS_CMD_HEADERMODE_TX:
        {   
            uint8_t mode;
            if (isQuery)
            {
                NVMA_Get_LR_HeaderMode_TX(&mode);
                AT_FormatUint8Response(mode, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {   
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint8(data, &mode,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid HEADERMODE_TX value\r\n");
                    commandHandled = false;
                    break;
                }
               
                mode = Constrain_u8(mode, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: HEADERMODE_TX value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_HeaderMode_TX(mode);
            }
            break;
        }

        case SYS_CMD_HEADERMODE_RX:
        {   
            uint8_t mode;
            if (isQuery)
            {
                NVMA_Get_LR_HeaderMode_RX(&mode);
                AT_FormatUint8Response(mode, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {   
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint8(data, &mode,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid HEADERMODE_RX value\r\n");
                    commandHandled = false;
                    break;
                }
                
                mode = Constrain_u8(mode, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: HEADERMODE_RX value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_HeaderMode_RX(mode);
                reconfigure_rx = true;
            }
            break;
        }

        case SYS_CMD_CRC_TX:
        {   
            uint8_t crc;
            if (isQuery)
            {
                NVMA_Get_LR_CRC_TX(&crc);
                AT_FormatUint8Response(crc, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {   
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint8(data, &crc,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid CRC_TX value\r\n");
                    commandHandled = false;
                    break;
                }
               
                crc = Constrain_u8(crc, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: CRC_TX value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_CRC_TX(crc);
            }
            break;
        }

        case SYS_CMD_CRC_RX:
        {   
            uint8_t crc;
            if (isQuery)
            {
                NVMA_Get_LR_CRC_RX(&crc);
                AT_FormatUint8Response(crc, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {   
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint8(data, &crc,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid CRC_RX value\r\n");
                    commandHandled = false;
                    break;
                }
               
                crc = Constrain_u8(crc, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: CRC_RX value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_CRC_RX(crc);
                reconfigure_rx = true;
            }
            break;
        }

        case SYS_CMD_PREAM_SIZE_TX:
        {   
            uint16_t size;
            if (isQuery)
            {
                NVMA_Get_LR_PreamSize_TX((uint16_t*)&size);
                AT_FormatUint16Response(size, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {   
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint16(data,(uint16_t*) &size,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid PREAM_SIZE_TX value\r\n");
                    commandHandled = false;
                    break;
                }
               
                size = Constrain_u16(size, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: PREAM_SIZE_TX value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_PreamSize_TX(size);
            }
            break;
        }

        case SYS_CMD_PREAM_SIZE_RX:
        {   
            uint16_t size = 0;
            if (isQuery)
            {
                NVMA_Get_LR_PreamSize_RX((uint16_t*)&size);
                AT_FormatUint16Response(size, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {   
                if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint16(data,(uint16_t*) &size,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid PREAM_SIZE_RX value\r\n");
                    commandHandled = false;
                    break;
                }
               
                size = Constrain_u16(size, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: PREAM_SIZE_RX value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_PreamSize_RX(size);
                reconfigure_rx = true;
            }
            break;
        }

        case SYS_CMD_RF_TX_HEX:
        {   
            uint8_t packet[NVMA_MAX_PACKET_SIZE];
            uint8_t packetSize;
            packetSize = HexStringToByteArray((char *)data, packet, sizeof(packet));
            if (packetSize == 0)
            {
                AT_SendStringResponse("ERROR: Invalid HEX data\r\n");
                commandHandled = false;
                break;
            }
            StopPeriodicTx(); // Stop periodic TX if running
            if (!_GSC_Handle_TX(packet, packetSize, pdMS_TO_TICKS(500)))
            {
                AT_SendStringResponse("ERROR: RF task busy\r\n");
                commandHandled = false;
            }
            break;
        }

        case SYS_CMD_RF_TX_TXT:
        {
            uint8_t packet[NVMA_MAX_PACKET_SIZE];
            size_t packetSize = strlen((char *)data);
            
            if (packetSize == 0 || packetSize > sizeof(packet))
            {
                AT_SendStringResponse("ERROR: Invalid text data\r\n");
                commandHandled = false;
                break;
            }

            StopPeriodicTx(); // Stop periodic TX if running
            memcpy(packet, data, packetSize);
            if (!_GSC_Handle_TX(packet, (uint8_t)packetSize, pdMS_TO_TICKS(500)))
            {
                AT_SendStringResponse("ERROR: RF task busy\r\n");
                commandHandled = false;
            }
            break;
        }

        case SYS_CMD_RF_TX_LBT:
            // The handler sends its own ERROR line
            if (_GSC_Handle_TX_LBT(data) == false)
            {
                commandHandled = false;
            }
            break;

        case SYS_CMD_RF_CAD:
        {
#if HW_HAS_GFSK
            if (!_GSC_TxModemIsLora())
            {
                AT_SendStringResponse("ERROR: CAD needs the LoRa TX modem\r\n");
                commandHandled = false;
                break;
            }
#endif
            // Vysledek prijde asynchronne jako +CAD:FREE / +CAD:BUSY / +CAD:ERROR
            dataQueue_t queueData;
            queueData.cmd = CMD_RF_CAD_CHECK;
            queueData.ptr = NULL;

            if (!RT_SendDataToRFTask(&queueData, pdMS_TO_TICKS(100)))
            {
                AT_SendStringResponse("ERROR: Failed to send CAD command to RF task\r\n");
                commandHandled = false;
            }
            break;
        }

        case SYS_CMD_RF_TX_NVM_ONCE:
        {
            // Documented form is AT+RF_TX_SAVED, older hosts send AT+RF_TX_SAVED=1
            if (data[0] != '\0' && strcmp((char *)data, "1") != 0)
            {
                AT_SendStringResponse("ERROR: Invalid TX_NVM_ONCE value\r\n");
                commandHandled = false;
                break;
            }

            uint8_t packet[NVMA_MAX_PACKET_SIZE];
            uint16_t packetSize = NVMA_Get_LR_Saved_Packet(packet, sizeof(packet));
            if (packetSize == 0)
            {
                AT_SendStringResponse("ERROR: No packet saved\r\n");
                commandHandled = false;
                break;
            }

            StopPeriodicTx(); // Stop periodic TX if running
            if (!_GSC_Handle_TX(packet, (uint8_t)packetSize, pdMS_TO_TICKS(500)))
            {
                AT_SendStringResponse("ERROR: RF task busy\r\n");
                commandHandled = false;
            }
            break;
        }

        case SYS_CMD_RF_TX_NVM_PERIOD:
        {
            uint32_t period;
            if (isQuery)
            {
                NVMA_Get_LR_TX_Period_TX(&period);
                AT_FormatUint32Response(period, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {   
                 if (!GetCommandLimits(cmd, &minValue, &maxValue, &maxLength))
                {
                     AT_SendStringResponse("ERROR: Command not found\r\n");
                    commandHandled = false;
                    break;
                }

                if (!AT_ParseUint32(data, &period,maxLength))
                {
                    AT_SendStringResponse("ERROR: Invalid TX_NVM_PERIOD value\r\n");
                    commandHandled = false;
                    break;
                }
                
                period = Constrain_u32(period, minValue, maxValue,&constrained);
                if(constrained)
                {
                    AT_SendStringResponse("ERROR: TX_NVM_PERIOD value out of limit\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_TX_Period_TX(period);
            }
            break;
        }

        case SYS_CMD_RF_TX_PERIODIC_NVM:
        {
            // Start/Stop periodic NVM packet TX
            if (isQuery)
            {
                if(pvTimerGetTimerID(periodicTxTimer))
                {
                    AT_SendStringResponse("1\r\n");
                }
                else
                {
                    AT_SendStringResponse("0\r\n");
                }
                commandHandled = false;
            }
            else
            {
                uint8_t value;
                if (ParseBoolValue((char*)data, &value))
                {
                    if (value == 1)
                    {
                        if (!StartPeriodicTx())
                        {
                            commandHandled = false;
                        }
                    }
                    else
                    {
                        StopPeriodicTx();
                    }
                }
                else
                {
                    AT_SendStringResponse("ERROR: Invalid value (use 1/ON or 0/OFF)\r\n");
                    commandHandled = false;
                    break;
                }
            }
            break;
        }

        case SYS_CMD_RF_SAVE_PCKT_NVM:
        {   
            if (isQuery)
            {      
                uint8_t packet[NVMA_MAX_PACKET_SIZE];
                char hexString[2 * NVMA_MAX_PACKET_SIZE + 1];
                char outputBuffer[560]; // hexString + size info + TOA
                
                uint16_t pcktSize = NVMA_Get_LR_Saved_Packet(packet, sizeof(packet));
                
                if (pcktSize > 0)
                {
                    uint32_t toa_ms = ru_calculate_toa_ms((uint8_t)pcktSize);
                    ByteArrayToHexString(packet, pcktSize, hexString, sizeof(hexString));
                    snprintf(outputBuffer, sizeof(outputBuffer), "packet:%s, size:%u B, TOA:%lu ms, ", hexString, pcktSize, (unsigned long)toa_ms);
                    AT_SendStringResponse(outputBuffer);
                    hasResponse = false; // Už bylo odesláno
                }
                else
                {
                    AT_SendStringResponse("ERROR: No packet saved or invalid size\r\n");
                    commandHandled = false;
                }
            }
            else
            {
                // Save packet to NVM: length and data in one write
                uint8_t packet[NVMA_MAX_PACKET_SIZE];
                uint8_t packetSize;
                packetSize = HexStringToByteArray((char *)data, packet, sizeof(packet));
                if (packetSize == 0)
                {
                    AT_SendStringResponse("ERROR: Invalid HEX data\r\n");
                    commandHandled = false;
                    break;
                }
                if (!NVMA_Set_LR_Saved_Packet(packet, packetSize))
                {
                    AT_SendStringResponse("ERROR: Packet not saved\r\n");
                    commandHandled = false;
                }

            }
            break;
        }

        case SYS_CMD_TX_CW:
        {
            // Start/Stop TX CW mode
            if (isQuery)
            {
                AT_SendStringResponse("Use =1 (ON) or =0 (OFF)\r\n");
                commandHandled = false;
            }
            else
            {
                uint8_t value;
                if (ParseBoolValue((char*)data, &value))
                {
                    dataQueue_t queueData;
                    queueData.cmd = CMD_RF_TX_CW;
                    queueData.data = value;
                    queueData.ptr = NULL;

                    if (!RT_SendDataToRFTask(&queueData, pdMS_TO_TICKS(100)))
                    {
                        AT_SendStringResponse("ERROR: Failed to send CW command to RF task\r\n");
                        commandHandled = false;
                    }
                }
                else
                {
                    AT_SendStringResponse("ERROR: Invalid value (use 1/ON or 0/OFF)\r\n");
                    commandHandled = false;
                    break;
                }
            }
            break;
        }

        case SYS_CMD_RF_PERIOD_STATUS:
        {
            // <active 0|1>,<period_ms>
            if (!isQuery)
            {
                AT_SendStringResponse("ERROR: Use AT+RF_TX_PERIOD_STATUS?\r\n");
                commandHandled = false;
                break;
            }

            uint32_t period;
            bool active = (periodicTxTimer != NULL) && (pvTimerGetTimerID(periodicTxTimer) != NULL);
            NVMA_Get_LR_TX_Period_TX(&period);
            snprintf(response, sizeof(response), "%u,%lu\r\n", active ? 1u : 0u, (unsigned long)period);
            hasResponse = true;
            break;
        }

        case SYS_CMD_TX_COMPLETE_SET:
        case SYS_CMD_RX_COMPLETE_SET:
        {
            bool tx = (cmd == SYS_CMD_TX_COMPLETE_SET);
            if (isQuery)
            {
                _GSC_Print_MultiSet(tx);    // followed by OK as before
            }
            else if (!_GSC_Handle_MultiSet(tx, (char *)data, &reconfigure_rx))
            {
                commandHandled = false;
            }
            break;
        }

        case SYS_CMD_RF_RX_TO_UART:
        {
            if (isQuery)
            {
                uint8_t rxToUart;
                NVMA_Get_RX_TO_UART(&rxToUart);
                AT_FormatUint8Response(rxToUart, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else if(_GSC_Handle_RX_TO_UART(data, size) == false)
            {
                AT_SendStringResponse("ERROR: Invalid RX_TO_UART value\r\n");
                commandHandled = false;
            }
            break;
        }

        case SYS_CMD_RF_GET_TOA:
        {
            // Parse packet size from data
            uint16_t packetSize = 0;
            if (AT_ParseUint16(data, &packetSize, 3) && packetSize > 0 && packetSize <= 255)
            {
                uint32_t toa_ms = ru_calculate_toa_ms((uint8_t)packetSize);
                snprintf(response, sizeof(response), "TOA: %lu ms\r\n", (unsigned long)toa_ms);
                hasResponse = true;
            }
            else
            {
                AT_SendStringResponse("ERROR: Invalid packet size (1-255)\r\n");
                commandHandled = false;
            }
            break;
        }

        case SYS_CMD_RF_GET_TSYM:
        {
            uint32_t tsym_us = ru_calculate_symbol_time_us();
            snprintf(response, sizeof(response), "TSYM: %lu us\r\n", (unsigned long)tsym_us);
            hasResponse = true;
            break;
        }

        case SYS_CMD_TX_LDRO:
        {   
            uint8_t ldro;
            if (isQuery)
            {
                NVMA_Get_LR_TX_LDRO(&ldro);
                AT_FormatUint8Response(ldro, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {
                if (!AT_ParseUint8(data, &ldro, 1))
                {
                    AT_SendStringResponse("ERROR: Invalid TX_LDRO value\r\n");
                    commandHandled = false;
                    break;
                }
                
                if (ldro > 2)
                {
                    AT_SendStringResponse("ERROR: TX_LDRO value must be 0, 1, or 2\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_TX_LDRO(ldro);
            }
            break;
        }

        case SYS_CMD_RX_LDRO:
        {   
            uint8_t ldro;
            if (isQuery)
            {
                NVMA_Get_LR_RX_LDRO(&ldro);
                AT_FormatUint8Response(ldro, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {
                if (!AT_ParseUint8(data, &ldro, 1))
                {
                    AT_SendStringResponse("ERROR: Invalid RX_LDRO value\r\n");
                    commandHandled = false;
                    break;
                }
                
                if (ldro > 2)
                {
                    AT_SendStringResponse("ERROR: RX_LDRO value must be 0, 1, or 2\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_RX_LDRO(ldro);
                reconfigure_rx = true;
            }
            break;
        }

        case SYS_CMD_RX_PLDLEN:
        {   
            uint8_t pldlen;
            if (isQuery)
            {
                NVMA_Get_LR_RX_PldLen(&pldlen);
                AT_FormatUint8Response(pldlen, (uint8_t *)response, &response_size);
                hasResponse = true;
            }
            else
            {
                if (!AT_ParseUint8(data, &pldlen, 3))  // max 255 = 3 digits
                {
                    AT_SendStringResponse("ERROR: Invalid RX_PLDLEN value\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_LR_RX_PldLen(pldlen);
                reconfigure_rx = true;
            }
            break;
        }

#if HW_HAS_AUX_PINS
        case SYS_CMD_AUX_SET:
            if(_GSC_Handle_AUX_PIN_SET(data, size) == false)
            {
                AT_SendStringResponse("ERROR: Invalid AUX_SET value\r\n");
                commandHandled = false;
            }
            break;

        case SYS_CMD_AUX_PULSE:
            if(_GSC_Handle_AUX_PIN_PWM(data, size) == false)
            {
                AT_SendStringResponse("ERROR: Invalid AUX_PULSE value\r\n");
                commandHandled = false;
            }
            break;

        case SYS_CMD_AUX_STOP:
            if(_GSC_Handle_AUX_STOP(data, size) == false)
            {
                AT_SendStringResponse("ERROR: Invalid AUX_STOP value\r\n");
                commandHandled = false;
            }
        
            break;
#endif

        case SYS_CMD_UART_BAUD:
        {
            uint32_t baud;
            if (isQuery)
            {
                NVMA_Get_UART_Baud(&baud);
                snprintf(response, sizeof(response), "%lu\r\n", (unsigned long)baud);
                hasResponse = true;
            }
            else
            {
                if (!AT_ParseUint32(data, &baud, 6))  // max 921600 = 6 digits
                {
                    AT_SendStringResponse("ERROR: Invalid UART_BAUD value\r\n");
                    commandHandled = false;
                    break;
                }
                
                if (!NVMA_Is_Valid_Baud(baud))
                {
                    AT_SendStringResponse("ERROR: Invalid baud rate. Use: 9600, 19200, 38400, 57600, 115200, 230400\r\n");
                    commandHandled = false;
                    break;
                }
                
                NVMA_Set_UART_Baud(baud);
                AT_SendStringResponse("OK\r\n");
                // Small delay to let response be sent before restart
                osDelay(100);
                NVIC_SystemReset();
            }
            break;
        }

        case SYS_CMD_RX_FORMAT:
        {
            uint8_t format;
            if (isQuery)
            {
                NVMA_Get_RX_Format(&format);
                snprintf(response, sizeof(response), "%s\r\n", (format == RX_FORMAT_ASCII) ? "ASCII" : "HEX");
                hasResponse = true;
            }
            else
            {
                if (strcasecmp((char*)data, "HEX") == 0)
                {
                    NVMA_Set_RX_Format(RX_FORMAT_HEX);
                }
                else if (strcasecmp((char*)data, "ASCII") == 0)
                {
                    NVMA_Set_RX_Format(RX_FORMAT_ASCII);
                }
                else
                {
                    AT_SendStringResponse("ERROR: Invalid format. Use HEX or ASCII\r\n");
                    commandHandled = false;
                }
            }
            break;
        }

#if HW_HAS_GFSK
        case SYS_CMD_TX_MODEM:
        case SYS_CMD_RX_MODEM:
        {
            bool tx = (cmd == SYS_CMD_TX_MODEM);
            if (isQuery)
            {
                snprintf(response, sizeof(response), "%s\r\n",
                         (NVMA_Get_Modem(tx) == NVMA_MODEM_GFSK) ? "GFSK" : "LORA");
                hasResponse = true;
                break;
            }

            uint8_t modem;
            if (strcasecmp((char *)data, "LORA") == 0)
            {
                modem = NVMA_MODEM_LORA;
            }
            else if (strcasecmp((char *)data, "GFSK") == 0)
            {
                modem = NVMA_MODEM_GFSK;
            }
            else
            {
                AT_SendStringResponse("ERROR: Invalid modem, use LORA or GFSK\r\n");
                commandHandled = false;
                break;
            }

            if (modem != NVMA_Get_Modem(tx))
            {
                NVMA_Set_Modem(tx, modem);
                if (!tx)
                {
                    reconfigure_rx = true;
                }
            }
            break;
        }

        case SYS_CMD_FSK_TX_SET:
        case SYS_CMD_FSK_RX_SET:
        {
            bool tx = (cmd == SYS_CMD_FSK_TX_SET);
            if (isQuery)
            {
                _GSC_Print_FskSet(tx);      // followed by OK
            }
            else if (!_GSC_Handle_FskSet(tx, (char *)data, &reconfigure_rx))
            {
                commandHandled = false;
            }
            break;
        }
#endif

        default:
        {
            commandHandled = false;
            AT_SendStringResponse("ERROR\r\n");
            break;
        }
    }

    // Request the RX restart before answering, so OK means the radio uses it
    if (reconfigure_rx && commandHandled && !_GSC_RequestRxReconfig())
    {
        AT_SendStringResponse("ERROR: RF task busy, setting stored but RX not reconfigured\r\n");
        commandHandled = false;
        hasResponse = false;
    }

    if (hasResponse)
    {
        AT_SendStringResponse(response);
    }
    else
    {
        if (commandHandled == false)
        {
          //
        }
        else
        {
            AT_SendStringResponse("OK\r\n");
        }
    }

    return commandHandled;
}
  

/**
 * @brief Handle Blue LED command
 * 
 * @param data 
 * @return true 
 * @return false 
 */
static bool _GSC_Handle_TX(uint8_t *data, uint8_t size, TickType_t queueTimeout)
{
    return _GSC_Queue_TX(CMD_RF_SEND_DATA_NOW, data, size, 0, false, queueTimeout);
}

/**
 * @brief Handle AT+RF_TX_LBT=<max_ms>,<force>,<HEX data>
 *
 * @param data parametry prikazu, oddelovace se prepisou na '\0'
 * @return true paket predan RF tasku
 * @return false chyba, ERROR radek uz byl odeslan
 */
static bool _GSC_Handle_TX_LBT(uint8_t *data)
{
    uint8_t  packetSize;
    uint8_t  force;
    uint32_t maxDelayMs;
    int32_t  maxValue;
    size_t   maxLength;
    char     *forceStr = strchr((char *)data, ',');
    char     *hexStr = (forceStr != NULL) ? strchr(forceStr + 1, ',') : NULL;

#if HW_HAS_GFSK
    if (!_GSC_TxModemIsLora())
    {
        AT_SendStringResponse("ERROR: LBT needs the LoRa TX modem\r\n");
        return false;
    }
#endif

    if (hexStr == NULL || !GetCommandLimits(SYS_CMD_RF_TX_LBT, NULL, &maxValue, &maxLength))
    {
        goto invalid;
    }

    *forceStr++ = '\0';
    *hexStr++ = '\0';

    if (AT_ParseUint32(data, &maxDelayMs, maxLength) == 0 || maxDelayMs > (uint32_t)maxValue)
    {
        goto invalid;
    }

    if (!ParseBoolValue(forceStr, &force))
    {
        goto invalid;
    }

    // Dekodovani na miste - GSC_ProcessCommand ma velky ramec a dalsi 256B buffer by ohrozil stack tasku
    packetSize = HexStringToByteArray(hexStr, (uint8_t *)hexStr, UINT8_MAX);
    if (packetSize == 0)
    {
        goto invalid;
    }

    StopPeriodicTx(); // Stop periodic TX if running
    if (!_GSC_Queue_TX(CMD_RF_SEND_DATA_LBT, (uint8_t *)hexStr, packetSize, maxDelayMs, force == 1,
                       pdMS_TO_TICKS(500)))
    {
        AT_SendStringResponse("ERROR: RF task busy\r\n");
        return false;
    }
    return true;

invalid:
    AT_SendStringResponse("ERROR: Invalid RF_TX_LBT value\r\n");
    return false;
}

/**
 * @brief Zkopiruje paket a preda ho RF tasku
 *
 * @param cmd        CMD_RF_SEND_DATA_NOW nebo CMD_RF_SEND_DATA_LBT
 * @param data
 * @param size
 * @param maxDelayMs LBT: max. odlozeni TX
 * @param force      LBT: po deadlinu odeslat i do obsazeneho kanalu
 * @param queueTimeout max. cekani na misto ve fronte RF tasku
 * @return true paket predan RF tasku, ten posle prave jeden vysledek
 * @return false nedostatek pameti nebo plna fronta, paket se neodesle
 */
static bool _GSC_Queue_TX(uint32_t cmd, uint8_t *data, uint8_t size, uint32_t maxDelayMs, bool force,
                          TickType_t queueTimeout)
{
    dataQueue_t     txm;
    packet_info_t	*tx_pkt;
    uint8_t         *tx_raw_data;

    tx_raw_data = pvPortMalloc(size);
    tx_pkt = pvPortMalloc(sizeof(packet_info_t));
    if (tx_raw_data == NULL || tx_pkt == NULL)
    {
        vPortFree(tx_raw_data);
        vPortFree(tx_pkt);
        return false;
    }

    memcpy(tx_raw_data, data, size);
    memset(tx_pkt, 0, sizeof(*tx_pkt));
    tx_pkt->packet = tx_raw_data;
    tx_pkt->size = size;
    
    memset(&txm, 0, sizeof(txm));
    txm.ptr = tx_pkt;
    txm.cmd = cmd;
    txm.data = maxDelayMs;
    txm.tmp_bool = force;

    if (!RT_SendDataToRFTask(&txm, queueTimeout))
    {
        vPortFree(tx_raw_data);
        vPortFree(tx_pkt);
        return false;
    }
    return true;
}

/**
 * @brief 
 * 
 * @param data 
 * @param size 
 * @return true 
 * @return false 
 */
static bool _GSC_Handle_RX_TO_UART(uint8_t *data, uint8_t size)
{
    (void)size;
    dataQueue_t     txm;
    txm.ptr = NULL;

    txm.cmd = CMD_RF_RADIO_RX_TO_UART;

    uint8_t value;
    if (!ParseBoolValue((char*)data, &value))
    {
        return false;
    }
    txm.data = value;

    // Apply first, store only what the radio really uses. Bounded: the RF
    // task may itself wait for space in the main queue.
    if (!RT_SendDataToRFTask(&txm, pdMS_TO_TICKS(500)))
    {
        return false;
    }
    NVMA_Set_RX_To_UART(value);
    return true;
}

#if HW_HAS_AUX_PINS
static bool _GSC_Handle_AUX_PIN_SET(uint8_t *data, uint8_t size)
{
    (void)size;
    uint8_t pin, state;

    // Ověření: existují přesně dva parametry (pin,state)
    char *token = strtok((char*)data, ",");
    if (!token || !AT_ParseUint8((uint8_t*)token, &pin, 1)) {
        return false;
    }
    if (pin < 1 || pin > AUX_PINS_COUNT) {
        return false;
    }
    pin -= 1; // uživatel zadává 1-8, indexujeme 0-7

    token = strtok(NULL, ",");
    if (!token || !AT_ParseUint8((uint8_t*)token, &state, 1)) {
        return false;
    }
    if (state > 1) {
        return false;
    }

    // Pokud je další token, chyba
    if (strtok(NULL, ",") != NULL) {
        return false;
    }

    // Nastavení pinu - použijeme auxPins pole s daným indexem
    AUX_PinControl_t *ctx = &auxPins[pin];
    HAL_GPIO_WritePin(ctx->port, ctx->pinMask, state ? GPIO_PIN_SET : GPIO_PIN_RESET);

    return true;
}

static bool _GSC_Handle_AUX_PIN_PWM(uint8_t *data, uint8_t size)
{
    (void)size;
    uint8_t pin, duty;
    uint32_t period;

    // Oddělení tokenů
    char *token = strtok((char*)data, ",");
    if (!token || !AT_ParseUint8((uint8_t*)token, &pin, 1)) {
       // AT_SendStringResponse("ERROR: Invalid AUX_PULSE pin value\r\n");
        return false;
    }
    if (pin < 1 || pin > AUX_PINS_COUNT) {
      //  AT_SendStringResponse("ERROR: AUX_PULSE pin out of range (1-8)\r\n");
        return false;
    }
    pin -= 1; // uživatel zadává 1-8, indexujeme 0-7

    uint32_t fmin = AUX_IsHwPwmPin(pin) ? AUX_PWM_HW_MIN_FREQ_HZ : AUX_PWM_SW_MIN_FREQ_HZ;
    uint32_t fmax = AUX_IsHwPwmPin(pin) ? AUX_PWM_HW_MAX_FREQ_HZ : AUX_PWM_SW_MAX_FREQ_HZ;

    token = strtok(NULL, ",");
    if (!token || !AT_ParseUint32((uint8_t*)token, &period, 6)
        || period < fmin || period > fmax)
        return false;

    token = strtok(NULL, ",");
    if (!token || !AT_ParseUint8((uint8_t*)token, &duty, 3) || duty > 100)
        return false;

    // Pokud je další token, chyba
    if (strtok(NULL, ",") != NULL)
        return false;

    // Na SW enginu (aux1-6) se duty zaokrouhlí na nejbližší hodnotu, kterou lze
    // reprezentovat celým počtem RTOS ticků (fáze nemůže být kratší než 1 tick).
    // Uživatel je o zaokrouhlení informován, příkaz ale i tak uspěje.
    if (!AUX_IsHwPwmPin(pin))
    {
        uint8_t roundedDuty = AUX_SwPwm_RoundDuty(period, duty);
        if (roundedDuty != duty)
        {
            char msg[64];
            snprintf(msg, sizeof(msg), "WARN: duty rounded to %u%%\r\n", roundedDuty);
            AT_SendStringResponse(msg);
        }
    }

    // Spuštění PWM na daném pinu
    AUX_StartPWM(pin, period, duty);

    return true;
}


static bool _GSC_Handle_AUX_STOP(uint8_t *data, uint8_t size)
{
    (void)size;
    uint8_t pin;

    // Ověření: existuje přesně jeden parametr (pin)
    if (!data || !AT_ParseUint8(data, &pin, 1)) {
        AT_SendStringResponse("ERROR: Invalid AUX_STOP pin value\r\n");
        return false;
    }
    if (pin < 1 || pin > AUX_PINS_COUNT) {
        AT_SendStringResponse("ERROR: AUX_STOP pin out of range (1-8)\r\n");
        return false;
    }
    pin -= 1;

    AUX_StopPWM(pin);
    return true;
}
#endif /* HW_HAS_AUX_PINS */
