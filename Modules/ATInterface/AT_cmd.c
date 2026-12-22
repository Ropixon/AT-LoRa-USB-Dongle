/**
 * @file AT_cmd.c
 * @author your name (you@domain.com)
 * @brief 
 * @version 0.1
 * @date 2024-11-08
 * 
 * @copyright Copyright (c) 2024
 * 
 */

#include "main.h"
#include "AT_cmd.h"
#include <stdio.h>   // For sprintf
#include <ctype.h>
#include <strings.h>  // For strncasecmp
#include "Main_task.h"
#include "semphr.h"
#include "NVMA.h"
#if HW_HAS_AUX_PINS
#include "auxPin_logic.h"
#endif


/**
 * @brief 
 * 
 * @param params 
 */
static void AT_HandleFactoryReset(char *params);
static void AT_HandleHelp(char *params);
#if HW_HAS_GFSK
static void AT_HandleAT(char *params);
#endif
static void AT_HandleRestartSys(char *params);
static void AT_HandleIdentify(char *params);
static void AT_HandleCaps(char *params);

extern UART_HandleTypeDef huart1;
extern osMessageQueueId_t queueMainHandle;

AT_cmd_t at_ctx;
SemaphoreHandle_t xUART_TXSemaphore;

/**
 * @brief 
 * 
 */
typedef struct
{
    char *command;
   // void (*handler)(char *params, uint8_t cmdtoCore,uint16_t size);  // Handler s pevnym parametrem
    void (*simpleHandler)(char *params);            // Handler bez pevneho parametru
    eATCommands cmdtoCore;
  //  bool isFixedParamUsed;
    const char *usage;   
    const char *parameters;
} AT_Command_Struct;

// Společná reference table
#define BW_TABLE "BW index: 0=7.81, 1=10.42, 2=15.63, 3=20.83, 4=31.25, 5=41.67, 6=62.5, 7=125, 8=250, 9=500 kHz"
/* Table of AT commands */
const AT_Command_Struct AT_Commands[] = {
#if HW_HAS_GFSK
    {"AT",                       AT_HandleAT,            0,                                 "AT - Basic test command, short overview and modem state", ""},
    {"AT+HELP",                  AT_HandleHelp,          0,                                 "AT+HELP - List all supported commands",           "=BASIC|LORA|GFSK|RF (one section)"},
#else
    {"AT",                       AT_HandleHelp,          0,                                 "AT - Basic test command",                         ""},
    {"AT+HELP",                  AT_HandleHelp,          0,                                 "AT+HELP - List all supported commands",           ""},
#endif
    {"AT+IDENTIFY",              AT_HandleIdentify,      0,                                 "AT+IDENTIFY - Identify the device (returns unique ID)",               ""},
    {"AT+CAPS",                  AT_HandleCaps,          0,                                 "AT+CAPS - List firmware capabilities",            ""},
    {"AT+FACTORY_RST",          AT_HandleFactoryReset,  0,                                 "AT+FACTORY_RST - Reset all settings to defaults",      ""},
    {"AT+SYS_RESTART",           AT_HandleRestartSys,    0,                                 "AT+SYS_RESTART - Restart the system",             ""},
    /* single LoRa params*/
    {"AT+LR_TX_FREQ",                NULL,               SYS_CMD_TX_FREQ,                     "AT+LR_TX_FREQ - Set TX frequency",                "=<frequency_in_Hz>, ?"},
    {"AT+LR_RX_FREQ",                NULL,               SYS_CMD_RX_FREQ,                     "AT+LR_RX_FREQ - Set RX frequency",                "=<frequency_in_Hz>, ?"},
    {"AT+LR_TX_POWER",               NULL,               SYS_CMD_TX_POWER,                    "AT+LR_TX_POWER - Set TX power",                   "=<power_in_dBm>, ?"},
    {"AT+LR_TX_SF",                  NULL,               SYS_CMD_TX_SF,                       "AT+LR_TX_SF - Set TX spreading factor",           "=5 to 12, ?"},
    {"AT+LR_RX_SF",                  NULL,               SYS_CMD_RX_SF,                       "AT+LR_RX_SF - Set RX spreading factor",           "=5 to 12, ?"},
    {"AT+LR_TX_BW",                 NULL,               SYS_CMD_TX_BW,                       "AT+LR_TX_BW - Set TX bandwidth",                                 BW_TABLE},
    {"AT+LR_RX_BW",                 NULL,               SYS_CMD_RX_BW,                       "AT+LR_RX_BW - Set RX bandwidth",                                 BW_TABLE},
    {"AT+LR_TX_IQ_INV",              NULL,               SYS_CMD_TX_IQ,                       "AT+LR_TX_IQ_INV - Set TX IQ inversion",           "=1, =0, ?"},
    {"AT+LR_RX_IQ_INV",              NULL,               SYS_CMD_RX_IQ,                       "AT+LR_RX_IQ_INV - Set RX IQ inversion",           "=1, =0, ?"},
    {"AT+LR_TX_CR",                  NULL,               SYS_CMD_TX_CR,                       "AT+LR_TX_CR - Set TX coding rate",                "=45, =46, =47, =48, ?"},
    {"AT+LR_RX_CR",                  NULL,               SYS_CMD_RX_CR,                       "AT+LR_RX_CR - Set RX coding rate",                "=45, =46, =47, =48, ?"},
    {"AT+LR_TX_HEADERMODE",         NULL,               SYS_CMD_HEADERMODE_TX,               "AT+LR_TX_HEADERMODE - Enable TX header mode, explicit = 0",    "=1, =0, ?"},
    {"AT+LR_RX_HEADERMODE",         NULL,               SYS_CMD_HEADERMODE_RX,               "AT+LR_RX_HEADERMODE - Enable RX header mode, explicit = 0",    "=1, =0, ?"},
    {"AT+LR_TX_CRC",                NULL,               SYS_CMD_CRC_TX,                      "AT+LR_TX_CRC - Set TX CRC check",                "=1, =0, ?"},
    {"AT+LR_RX_CRC",                NULL,               SYS_CMD_CRC_RX,                      "AT+LR_RX_CRC - Set RX CRC check",                "=1, =0, ?"},
    {"AT+LR_TX_PREAMBLE_SIZE",      NULL,               SYS_CMD_PREAM_SIZE_TX,               "AT+LR_TX_PREAMBLE_SIZE",                         "=<1 to 65535>, optimum >=8, ?"  },
    {"AT+LR_RX_PREAMBLE_SIZE",      NULL,               SYS_CMD_PREAM_SIZE_RX,               "AT+LR_RX_PREAMBLE_SIZE",                         "=<1 to 65535> should be >= TX side,?"},
    {"AT+LR_TX_LDRO",               NULL,               SYS_CMD_TX_LDRO,                     "AT+LR_TX_LDRO - Set TX Low Data Rate Optimization", "=0 (off), =1 (on), =2 (auto), ?"},
    {"AT+LR_RX_LDRO",               NULL,               SYS_CMD_RX_LDRO,                     "AT+LR_RX_LDRO - Set RX Low Data Rate Optimization", "=0 (off), =1 (on), =2 (auto), ?"},

    {"AT+LR_TX_SYNCWORD",           NULL,               SYS_CMD_TX_SYNCWORD,                  "AT+LR_TX_SYNCWORD - Set TX sync word (0x12 or 0x34)", "=<hex_byte>, ?"},
    {"AT+LR_RX_SYNCWORD",           NULL,               SYS_CMD_RX_SYNCWORD,                  "AT+LR_RX_SYNCWORD - Set RX sync word (0x12 or 0x34)", "=<hex_byte>, ?"},
    {"AT+LR_RX_PLDLEN",             NULL,               SYS_CMD_RX_PLDLEN,                   "AT+LR_RX_PLDLEN - RX payload length (required only for implicit mode)", "=<1-255>, ?"},
 
    /* RF immediate TX commands */
    {"AT+RF_TX_HEX",                NULL,               SYS_CMD_RF_TX_HEX,                   "AT+RF_TX_HEX - Transmit data via RF in HEX format",  "=<HEX data>"},
    {"AT+RF_TX_TXT",                NULL,               SYS_CMD_RF_TX_TXT,                   "AT+RF_TX_TXT - Transmit data via RF in text format", "=<Text data>"},
    {"AT+RF_TX_LBT",                NULL,               SYS_CMD_RF_TX_LBT,                   "AT+RF_TX_LBT - Transmit HEX data after CAD channel check", "=<max_ms:0-600000>,<force:0|1>,<HEX data>"},
    {"AT+RF_CAD",                   NULL,               SYS_CMD_RF_CAD,                      "AT+RF_CAD - Check channel with CAD (TX config), no TX", ""},

    /* RF saved packet commands */
    {"AT+RF_SAVE_PACKET",           NULL,               SYS_CMD_RF_SAVE_PCKT_NVM,            "AT+RF_SAVE_PACKET - Save packet to memory",       "=<HEX data>, ?"},
    {"AT+RF_TX_SAVED",              NULL,               SYS_CMD_RF_TX_NVM_ONCE,              "AT+RF_TX_SAVED - Send saved packet once",         ""},
    {"AT+RF_TX_SAVED_REPEAT",       NULL,               SYS_CMD_RF_TX_PERIODIC_NVM,          "AT+RF_TX_SAVED_REPEAT - Start/Stop periodic saved packet TX", "=1 (ON), =0 (OFF), ?"},
    {"AT+RF_TX_NVM_PERIOD",         NULL,               SYS_CMD_RF_TX_NVM_PERIOD,            "AT+RF_TX_NVM_PERIOD - Set period for saved packet TX",   "=<period_ms>, ?"},
    {"AT+RF_TX_PERIOD_STATUS",      NULL,               SYS_CMD_RF_PERIOD_STATUS,            "AT+RF_TX_PERIOD_STATUS - Get periodic TX status",     "?"},
    {"AT+RF_TX_CW",                 NULL,               SYS_CMD_TX_CW,                       "AT+RF_TX_CW - Start/Stop TX CW mode", "=1 (ON), =0 (OFF), ?"},

    /* RF RX commands */
    {"AT+RF_RX_TO_UART",            NULL,               SYS_CMD_RF_RX_TO_UART,               "AT+RF_RX_TO_UART - Auto-print received RF data to serial",            "=1 (ON), =0 (OFF), ?"},
    {"AT+RF_RX_FORMAT",             NULL,               SYS_CMD_RX_FORMAT,                   "AT+RF_RX_FORMAT - Set RX output format", "=HEX|ASCII, ?"},
    
    /* RF TOA command */
    {"AT+RF_GET_TOA",               NULL,               SYS_CMD_RF_GET_TOA,                  "AT+RF_GET_TOA - Get TOA (TX config)",             "=<packet_size_bytes>"},
    {"AT+RF_GET_TSYM",              NULL,               SYS_CMD_RF_GET_TSYM,                 "AT+RF_GET_TSYM - Get symbol time in us (TX config), GFSK: bit time", ""},

#if HW_HAS_GFSK
    /* Modem selection and GFSK settings */
    {"AT+RF_TX_MODEM",              NULL,               SYS_CMD_TX_MODEM,                    "AT+RF_TX_MODEM - Select TX modem", "=LORA|GFSK, ?"},
    {"AT+RF_RX_MODEM",              NULL,               SYS_CMD_RX_MODEM,                    "AT+RF_RX_MODEM - Select RX modem, restarts RX", "=LORA|GFSK, ?"},
    {"AT+FSK_TX_SET",               NULL,               SYS_CMD_FSK_TX_SET,                  "AT+FSK_TX_SET - Set multiple GFSK TX params",
        "=Freq:<Hz>,Power:<0-22>,Bitrate:<600-300000>,Fdev:<Hz>,Shaping:<OFF|BT0.3|BT0.5|BT0.7|BT1>,Preamble:<bits>,"
        "SyncWord:<hex, max 8 B>,SyncWordLen:<0-64 bits>,CRC:<0|1|2 B>,CRCInv:<0|1>,CRCPoly:<hex>,CRCSeed:<hex>,"
        "Whitening:<0|1>,WhiteningSeed:<hex>,Variable:<0|1>, ?"},
    {"AT+FSK_RX_SET",               NULL,               SYS_CMD_FSK_RX_SET,                  "AT+FSK_RX_SET - Set multiple GFSK RX params",
        "=Freq:<Hz>,Bitrate:<600-300000>,Fdev:<Hz>,RxBw:<Hz>,Shaping:<OFF|BT0.3|BT0.5|BT0.7|BT1>,Preamble:<bits>,"
        "SyncWord:<hex, max 8 B>,SyncWordLen:<0-64 bits>,CRC:<0|1|2 B>,CRCInv:<0|1>,CRCPoly:<hex>,CRCSeed:<hex>,"
        "Whitening:<0|1>,WhiteningSeed:<hex>,Variable:<0|1>,PayloadLen:<1-255>,"
        "Address:<OFF|NODE|NODE_BROADCAST>,NodeAddr:<hex>,BroadcastAddr:<hex>, ?"},
#endif
    
#if HW_HAS_AUX_PINS
    /* AUX GPIO commands */
    {"AT+AUX",            NULL, SYS_CMD_AUX_SET,   "AT+AUX - Set AUX pin state", "=<pin:1-8>,<state:0|1>"},
    {"AT+AUX_PULSE",      NULL, SYS_CMD_AUX_PULSE, "AT+AUX_PULSE - Start PWM on AUX pin", "=<pin:1-8>,<freq_hz:1-(tick_rate/2) aux1-6 [SW timer, duty may be rounded near 0/100%, see WARN], 1-320000 aux7/8 [HW PWM]>,<duty%:0-100>"},
    {"AT+AUX_PULSE_STOP", NULL, SYS_CMD_AUX_STOP,  "AT+AUX_PULSE_STOP - Stop PWM on AUX pin", "=<pin:1-8>"},
#endif
    /* System commands */
    {"AT+UART_BAUD",                NULL,               SYS_CMD_UART_BAUD,                   "AT+UART_BAUD - Set UART baud rate", "=9600|19200|38400|57600|115200|230400, ?"},
    
    /* multiple LoRa params - set all at once */
    {"AT+LR_TX_SET",                NULL,               SYS_CMD_TX_COMPLETE_SET,             "AT+LR_TX_SET - Set multiple TX params",      "=SF:<5-12>,BW:<0-9>,CR:<45-48>,Freq:<Hz>,IQInv:<0|1>,HeaderMode:<0|1>,CRC:<0|1>,Preamble:<1-65535>,LDRO:<0|1|2>,Power:<dBm>, ?"},
    {"AT+LR_RX_SET",                NULL,               SYS_CMD_RX_COMPLETE_SET,             "AT+LR_RX_SET - Set multiple RX params",      "=SF:<5-12>,BW:<0-9>,CR:<45-48>,Freq:<Hz>,IQInv:<0|1>,HeaderMode:<0|1>,CRC:<0|1>,Preamble:<1-65535>,LDRO:<0|1|2>, ?"}

};



/**
 * @brief 
 * 
 * @param p_at_Ctx 
 */
void AT_Init(AT_cmd_t *p_at_Ctx)
{   
    at_ctx.onDataReceivedFromISR = NULL;

    if(xUART_TXSemaphore == NULL)
    {
        xUART_TXSemaphore = xSemaphoreCreateBinary();
        if (xUART_TXSemaphore != NULL)
        {
            xSemaphoreGive(xUART_TXSemaphore);
        }else
        {
            Error_Handler();
        }
    }
    
    at_ctx.sp_ctx.phuart = p_at_Ctx->sp_ctx.phuart;
    at_ctx.sp_ctx.rxStorage.raw_data = p_at_Ctx->sp_ctx.rxStorage.raw_data;
    at_ctx.sp_ctx.rxStorage.size = p_at_Ctx->sp_ctx.rxStorage.size;
    at_ctx.sp_ctx.txStorage.raw_data = p_at_Ctx->sp_ctx.txStorage.raw_data;
    at_ctx.sp_ctx.txStorage.size = p_at_Ctx->sp_ctx.txStorage.size;

   
    at_ctx.onDataReceivedFromISR = p_at_Ctx->onDataReceivedFromISR;

    SP_PlatformInit(&at_ctx.sp_ctx);

}


/**
 * @brief 
 * 
 * @param data 
 */
static void AT_TrimEndings(char *data)
{
    size_t length = strlen(data);

    while (length > 0 && (data[length - 1] == '\n' || data[length - 1] == '\r'))
    {
        data[length - 1] = '\0';
        length--;
    }
}

/**
 * @brief 
 * 
 * @param data 
 */
void AT_HandleATCommand(uint16_t size)
{   
    //char *data=(char*) sp_ctx->rxStorage.raw_data;
    char *data = (char*) at_ctx.sp_ctx.rxStorage.raw_data;
    bool noParam = false;
    bool isCommand = false;

    AT_TrimEndings(data);

    for (uint16_t i = 0; i < sizeof(AT_Commands) / sizeof(AT_Command_Struct); i++)
    {   
        size_t commandLen = strlen(AT_Commands[i].command);

        if (strncasecmp(data, AT_Commands[i].command, commandLen) == 0 &&
            (data[commandLen] == '\0' ||
             data[commandLen] == '=' ||
             data[commandLen] == '?'))
        {
            char *params = data + commandLen;  // Nastavíme ukazatel za příkaz
            isCommand = true;
            // Pokud je tam `=`, přeskočíme znak `=`, abychom získali parametry
            if (*params == '=')
            {
                params++;
            }
            // Pokud je tam `?`, předáme `?` jako parametr (pro `GET` příkaz)
            else if (*params == '?')
            {
                params = "?";  // Nastavíme `params` přímo na `?`
            }
            else
            {
                // zadny parametr
                noParam= true;
            }

            if(AT_Commands[i].simpleHandler == NULL)
            {      
                // Prikazy s prazdnym popisem parametru (AT+RF_CAD, AT+RF_GET_TSYM) jdou i bez '='
                if (noParam == true && AT_Commands[i].parameters[0] != '\0')
                {
                    AT_SendStringResponse("ERROR - Missing parameters\r\n");
                    break;
                }

                if(at_ctx.onDataReceivedFromISR == NULL)
                {
                    AT_SendStringResponse("ERROR - No handler for this command\r\n");
                    break;
                }
                
                if(at_ctx.onDataReceivedFromISR(params,(uint8_t) AT_Commands[i].cmdtoCore,size) == false)
                {
                    AT_SendStringResponse("ERROR - Previous data was not processed yet!\r\n");
                }
                
                //AT_Commands[i].handler(params,AT_Commands[i].cmdtoCore,size);
            }
            else
            {
                AT_Commands[i].simpleHandler(params);
            }
            
        }
    }
    if(isCommand == false)
    {
        AT_SendStringResponse("ERROR - Unknown command\r\n");
    }

    memset(data,0,size);
    SP_RxComplete(&at_ctx.sp_ctx, size);  
   
}

/**
 * @brief 
 * 
 */
void AT_HandleUartError(void)
{   
    SP_HandleUARTError(&at_ctx.sp_ctx);
    AT_SendStringResponse("ERROR - UART error\r\n");
}

/**
 * @brief 
 * 
 * @param params 
 */
static  void AT_HandleFactoryReset(char *params)
{   
    (void)params;  // No parameters needed
    
    // Reset EEPROM to factory defaults
    if (NVMA_FactoryReset())
    {
        AT_SendStringResponse("OK\r\n");
        AT_SendStringResponse("Factory reset complete. Rebooting...\r\n");
        osDelay(100);  // Let message be sent
        NVIC_SystemReset();
    }
    else
    {
        AT_SendStringResponse("ERROR: Factory reset failed\r\n");
    }
}

/**
 * @brief 
 * 
 * @param params 
 */
/* Sections of AT+HELP, in the order of the full listing */
typedef enum
{
    HELP_SECTION_BASIC,
    HELP_SECTION_LORA,
#if HW_HAS_GFSK
    HELP_SECTION_GFSK,
#endif
    HELP_SECTION_RF,
#if HW_HAS_AUX_PINS
    HELP_SECTION_AUX,
#endif
} help_section_t;

static bool AT_IsInHelpSection(const char *command, help_section_t section)
{
    switch (section)
    {
        case HELP_SECTION_BASIC:
            return strcmp(command, "AT") == 0 ||
                   strcmp(command, "AT+HELP") == 0 ||
                   strcmp(command, "AT+IDENTIFY") == 0 ||
                   strcmp(command, "AT+CAPS") == 0 ||
                   strcmp(command, "AT+FACTORY_RST") == 0 ||
                   strcmp(command, "AT+SYS_RESTART") == 0 ||
                   strcmp(command, "AT+UART_BAUD") == 0;
        case HELP_SECTION_LORA:
            return strstr(command, "LR_") != NULL;
#if HW_HAS_GFSK
        case HELP_SECTION_GFSK:
            return strstr(command, "FSK_") != NULL;
#endif
        case HELP_SECTION_RF:
            return strstr(command, "RF_") != NULL;
#if HW_HAS_AUX_PINS
        case HELP_SECTION_AUX:
            return strstr(command, "AUX") != NULL;
#endif
        default:
            return false;
    }
}

static void AT_PrintHelpSection(const char *title, help_section_t section)
{
    AT_SendStringResponse("\r\n--- ");
    AT_SendStringResponse((char *)title);
    AT_SendStringResponse(" ---\r\n");
    for (uint16_t i = 0; i < sizeof(AT_Commands) / sizeof(AT_Command_Struct); i++)
    {
        if (AT_IsInHelpSection(AT_Commands[i].command, section))
        {
            AT_SendStringResponse((char *)AT_Commands[i].usage);
            if (strlen(AT_Commands[i].parameters) > 0)
            {
                AT_SendStringResponse(" (Par: ");
                AT_SendStringResponse((char *)AT_Commands[i].parameters);
                AT_SendStringResponse(")");
            }
            AT_SendStringResponse("\r\n");
        }
    }
}

static void AT_PrintHelpNotifications(void)
{
    // Asynchronni notifikace (nejsou to prikazy)
    AT_SendStringResponse("\r\n--- Async notifications ---\r\n");
#if HW_HAS_GFSK
    AT_SendStringResponse("+RX:<len>,<data>,RSSI:<rssi>[,SNR:<snr>] - Received RF packet (if AT+RF_RX_TO_UART=1), GFSK without SNR\r\n");
#else
    AT_SendStringResponse("+RX:<len>,<data>,RSSI:<rssi>,SNR:<snr> - Received RF packet (if AT+RF_RX_TO_UART=1)\r\n");
#endif
    AT_SendStringResponse("+TX:DONE - RF transmission finished\r\n");
    AT_SendStringResponse("+TX:BUSY - AT+RF_TX_LBT packet discarded (channel busy or TX cancelled)\r\n");
    AT_SendStringResponse("+CAD:FREE|BUSY|ERROR - AT+RF_CAD result\r\n");
    AT_SendStringResponse("+RADIO:ERROR - Radio not initialized / not responding\r\n");
}

static void AT_PrintHelpLoraExamples(void)
{
    AT_SendStringResponse("  AT+LR_TX_SET=SF:9,BW:7,CR:45,Freq:869525000,IQInv:0,HeaderMode:0,CRC:1,Preamble:8,Power:22,LDRO:2\r\n");
    AT_SendStringResponse("  AT+LR_RX_SET=SF:9,BW:7,CR:45,Freq:869525000,IQInv:0,HeaderMode:0,CRC:1,Preamble:8,LDRO:2\r\n");
}

#if HW_HAS_GFSK
static void AT_PrintHelpGfskExamples(void)
{
    AT_SendStringResponse("  AT+FSK_TX_SET=Freq:869525000,Bitrate:50000,Fdev:25000,Shaping:BT0.5,Preamble:32,SyncWord:C194C1,CRC:2\r\n");
    AT_SendStringResponse("  AT+FSK_RX_SET=Freq:869525000,Bitrate:50000,Fdev:25000,RxBw:117300,Shaping:BT0.5,Preamble:32,SyncWord:C194C1,CRC:2\r\n");
    AT_SendStringResponse("  AT+RF_TX_MODEM=GFSK, AT+RF_RX_MODEM=GFSK - then AT+RF_TX_HEX as with LoRa\r\n");
}

static void AT_PrintModemState(void)
{
    AT_SendStringResponse("TX modem: ");
    AT_SendStringResponse(NVMA_Get_Modem(true) == NVMA_MODEM_GFSK ? "GFSK" : "LORA");
    AT_SendStringResponse(", RX modem: ");
    AT_SendStringResponse(NVMA_Get_Modem(false) == NVMA_MODEM_GFSK ? "GFSK" : "LORA");
    AT_SendStringResponse("\r\n");
}

/**
 * @brief AT - short overview: modem state, basic commands and where to look next.
 *        The reply contains "AT+" and is longer than 10 characters, which the
 *        host scripts use to detect the dongle.
 */
static void AT_HandleAT(char *params)
{
    UNUSED(params);

    AT_SendStringResponse("\r\n" FW_DEVICE_NAME "\r\n");
    AT_PrintModemState();
    AT_PrintHelpSection("Basic", HELP_SECTION_BASIC);
    AT_SendStringResponse("\r\nModem: AT+RF_TX_MODEM=LORA|GFSK, AT+RF_RX_MODEM=LORA|GFSK\r\n");
    AT_SendStringResponse("Settings: AT+LR_TX_SET / AT+LR_RX_SET (LoRa), AT+FSK_TX_SET / AT+FSK_RX_SET (GFSK)\r\n");
    AT_SendStringResponse("More: AT+HELP (all), AT+HELP=BASIC|LORA|GFSK|RF\r\n");
}
#endif

static void AT_HandleHelp(char *params)
{
#if HW_HAS_GFSK
    // AT+HELP=<section>: jen jedna sekce
    if (params[0] != '\0' && strcmp(params, "?") != 0)
    {
        if (strcasecmp(params, "BASIC") == 0)
        {
            AT_PrintHelpSection("Basic", HELP_SECTION_BASIC);
        }
        else if (strcasecmp(params, "LORA") == 0)
        {
            AT_PrintHelpSection("LoRa Radio", HELP_SECTION_LORA);
            AT_SendStringResponse("\r\nExamples:\r\n");
            AT_PrintHelpLoraExamples();
        }
        else if (strcasecmp(params, "GFSK") == 0)
        {
            AT_PrintHelpSection("GFSK Radio", HELP_SECTION_GFSK);
            AT_SendStringResponse("\r\nExamples:\r\n");
            AT_PrintHelpGfskExamples();
        }
        else if (strcasecmp(params, "RF") == 0)
        {
            AT_PrintHelpSection("RF", HELP_SECTION_RF);
            AT_PrintHelpNotifications();
        }
        else
        {
            AT_SendStringResponse("ERROR: Unknown help section, use BASIC, LORA, GFSK or RF\r\n");
        }
        return;
    }
#else
    UNUSED(params);
#endif

    AT_SendStringResponse("\r\nSupported AT commands:\r\n");
#if HW_HAS_GFSK
    AT_PrintModemState();
#endif

    AT_PrintHelpSection("Basic", HELP_SECTION_BASIC);
    AT_PrintHelpSection("LoRa Radio", HELP_SECTION_LORA);
#if HW_HAS_GFSK
    AT_PrintHelpSection("GFSK Radio", HELP_SECTION_GFSK);
#endif
    AT_PrintHelpSection("RF", HELP_SECTION_RF);
#if HW_HAS_AUX_PINS
    AT_PrintHelpSection("AUX GPIO", HELP_SECTION_AUX);
#endif
    AT_PrintHelpNotifications();

    // Add examples for complex commands
    AT_SendStringResponse("\r\nExamples for complex commands:\r\n");
    AT_PrintHelpLoraExamples();
#if HW_HAS_GFSK
    AT_PrintHelpGfskExamples();
#endif
}

/**
 * @brief 
 * 
 * @param params 
 */
static void AT_HandleIdentify(char *params)
{
    char uid_str[32];
    uint32_t uid0, uid1, uid2;
    
    UNUSED(params);
    
    // Získání unique device ID z STM32 (96 bitů = 3x 32 bitů)
    uid0 = HAL_GetUIDw0();
    uid1 = HAL_GetUIDw1();
    uid2 = HAL_GetUIDw2();
    
    // Formátování unique ID jako hexadecimální řetězec (96 bitů = 24 hex znaků)
    sprintf(uid_str, "%08lX%08lX%08lX", (unsigned long)uid2, (unsigned long)uid1, (unsigned long)uid0);
    
    char info_str[160];
    snprintf(info_str, sizeof(info_str),
             "%s, FW: v%d.%d.%d, HW: %s %s %s, Build: %s %s, UID: ",
             FW_DEVICE_NAME,
             FW_VERSION_MAJOR, FW_VERSION_MINOR, FW_VERSION_PATCH,
             HW_RF_FREQ_BAND, HW_RF_OSC_TYPE, HW_BOARD_VERSION_STRING,
             __DATE__, __TIME__);
    AT_SendStringResponse(info_str);
    AT_SendStringResponse(uid_str);
    AT_SendStringResponse("\r\n");
}


/**
 * @brief Vypis schopnosti firmware pro host aplikaci
 *        HOST_V1 je povinny token - kontroluje ho Python driver
 *
 * @param params
 */
static void AT_HandleCaps(char *params)
{
    UNUSED(params);

#if HW_HAS_GFSK
#define AT_CAPS_GFSK ",GFSK"
#else
#define AT_CAPS_GFSK ""
#endif

#if HW_HAS_AUX_PINS
    AT_SendStringResponse("+CAPS:HOST_V1,TX_DONE,RX_TO_UART,RX_FORMAT,RX_SNR,RADIO_ERR,TX_SAVED,TX_CW,TX_LBT,CAD,TOA,AUX,AUX_PWM_HW,UART_BAUD" AT_CAPS_GFSK "\r\n");
#else
    AT_SendStringResponse("+CAPS:HOST_V1,TX_DONE,RX_TO_UART,RX_FORMAT,RX_SNR,RADIO_ERR,TX_SAVED,TX_CW,TX_LBT,CAD,TOA,UART_BAUD" AT_CAPS_GFSK "\r\n");
#endif
}


/**
 * @brief
 *
 * @param params
 */
static void AT_HandleRestartSys(char *params)
{
    UNUSED(params);
    NVIC_SystemReset();
}


/**
 * @brief 
 * 
 * @param response 
 */
void AT_SendStringResponse(char *response)
{   
#ifdef __ZEPHYR__
    SP_SendString(response);
#else
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;

    if (__get_IPSR())  
    {
        // Použití semaforu z ISR
        if (xSemaphoreTakeFromISR(xUART_TXSemaphore, &xHigherPriorityTaskWoken) == pdTRUE)
        {
         //   HAL_UART_Transmit_DMA(&huart1, (uint8_t *)response, strlen(response));
            HAL_UART_Transmit(&huart1, (uint8_t *)response, strlen(response),HAL_MAX_DELAY);
            xSemaphoreGiveFromISR(xUART_TXSemaphore, &xHigherPriorityTaskWoken);
            // Uvolníme semafor při dokončení přenosu (v přerušení)
            portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
        }
    }
    else
    {
        if (xSemaphoreTake(xUART_TXSemaphore, portMAX_DELAY) == pdTRUE)
        {
            HAL_UART_Transmit(&huart1, (uint8_t *)response, strlen(response),HAL_MAX_DELAY);
            xSemaphoreGive(xUART_TXSemaphore);
        }
    }

    //TODOJR DMA
    //HAL_UART_Transmit(&huart1, (uint8_t *)response, strlen(response),0xFFFF);
#endif
}
