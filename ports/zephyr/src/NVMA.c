/* Ropixon configuration storage. The STM32 NVMA API is retained; one NVS
 * record commits the complete configuration atomically on the nRF RRAM.
 * A record that cannot be read is never overwritten silently: the dongle then
 * runs read-only on defaults until AT+FACTORY_RST writes a new record.
 *
 * Version 2 appends the modem selection and the GFSK settings to the
 * version 1 layout. A version 1 record is migrated at start-up: its values
 * are kept and the new fields get their defaults. Older firmware cannot read
 * a version 2 record and runs read-only on defaults until AT+FACTORY_RST. */
#include "main.h"
#include "NVMA.h"

#include <errno.h>
#include <stddef.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/fs/nvs.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/flash_map.h>

LOG_MODULE_REGISTER(nvma, LOG_LEVEL_INF);

#define NVMA_NVS_ID 1
#define NVMA_STORAGE_VERSION 2
#define NVMA_SAVED_PACKET_CAPACITY 256
BUILD_ASSERT(NVMA_MAX_PACKET_SIZE <= NVMA_SAVED_PACKET_CAPACITY);

typedef struct
{
    uint32_t magic;
    uint32_t version;
    uint32_t freq_tx;
    uint32_t freq_rx;
    uint32_t tx_power;
    uint32_t tx_sf;
    uint32_t rx_sf;
    uint32_t tx_bw;
    uint32_t rx_bw;
    uint32_t tx_iq;
    uint32_t rx_iq;
    uint32_t tx_cr;
    uint32_t rx_cr;
    uint32_t header_tx;
    uint32_t header_rx;
    uint32_t crc_tx;
    uint32_t crc_rx;
    uint32_t preamble_tx;
    uint32_t preamble_rx;
    uint32_t syncword_tx;
    uint32_t syncword_rx;
    uint32_t active_rx_to_uart;
    uint32_t saved_packet_size;
    uint32_t tx_period;
    uint32_t rx_to_uart;
    uint32_t tx_ldro;
    uint32_t rx_ldro;
    uint32_t rx_payload_length;
    uint32_t uart_baud;
    uint32_t rx_format;
    uint8_t saved_packet[NVMA_SAVED_PACKET_CAPACITY];
    /* Version 2 */
    uint32_t tx_modem;
    uint32_t rx_modem;
    NVMA_GfskConfig_t gfsk_tx;
    NVMA_GfskConfig_t gfsk_rx;
} nvma_config_t;

/* A version 1 record ends with the saved packet. */
#define NVMA_RECORD_V1_SIZE offsetof(nvma_config_t, tx_modem)

K_MUTEX_DEFINE(eeprom_mutex);

static struct nvs_fs storage;
static nvma_config_t config;
static bool init_attempted;
static bool config_loaded;
static bool read_only;

static void NVMA_Fatal(int result)
{
    /* Public setters return void in the original API. Continuing after a
     * failed durable write would let GSC falsely acknowledge it with OK. */
    LOG_ERR("Configuration storage failure: %d", result);
    k_panic();
}

static void NVMA_RequireReadyLocked(void)
{
    if (!config_loaded)
    {
        NVMA_Fatal(-ENODEV);
    }
}

static NVMA_GfskConfig_t NVMA_GfskDefaults(void)
{
    NVMA_GfskConfig_t defaults =
    {
        .freq = NVMA_DEFAULT_FREQ_TX,
        .bitrate = NVMA_DEFAULT_GFSK_BITRATE,
        .fdev = NVMA_DEFAULT_GFSK_FDEV,
        .rx_bw = NVMA_DEFAULT_GFSK_RX_BW,
        .preamble = NVMA_DEFAULT_GFSK_PREAMBLE,
        .crc_poly = NVMA_DEFAULT_GFSK_CRC_POLY,
        .crc_seed = NVMA_DEFAULT_GFSK_CRC_SEED,
        .whitening_seed = NVMA_DEFAULT_GFSK_WHITENING_SEED,
        .sync_word = { 0xC1, 0x94, 0xC1 },
        .sync_word_bits = 24,
        .power = NVMA_DEFAULT_TX_POWER,
        .shaping = NVMA_DEFAULT_GFSK_SHAPING,
        .crc = NVMA_DEFAULT_GFSK_CRC,
        .crc_inv = NVMA_DEFAULT_GFSK_CRC_INV,
        .whitening = NVMA_DEFAULT_GFSK_WHITENING,
        .variable_len = NVMA_DEFAULT_GFSK_VARIABLE_LEN,
        .payload_len = NVMA_MAX_PACKET_SIZE,
        .address_mode = NVMA_GFSK_ADDRESS_OFF,
        .node_addr = 0,
        .broadcast_addr = 0
    };
    return defaults;
}

/* Fields added by version 2, applied to new records and migrated ones. */
static void NVMA_SetV2Defaults(nvma_config_t *cfg)
{
    cfg->version = NVMA_STORAGE_VERSION;
    cfg->tx_modem = NVMA_DEFAULT_MODEM;
    cfg->rx_modem = NVMA_DEFAULT_MODEM;
    cfg->gfsk_tx = NVMA_GfskDefaults();
    cfg->gfsk_rx = NVMA_GfskDefaults();
}

static nvma_config_t NVMA_Defaults(void)
{
    nvma_config_t defaults =
    {
        .magic = NVMA_INIT_MAGIC_VALUE,
        .version = NVMA_STORAGE_VERSION,
        .freq_tx = NVMA_DEFAULT_FREQ_TX,
        .freq_rx = NVMA_DEFAULT_FREQ_RX,
        .tx_power = NVMA_DEFAULT_TX_POWER,
        .tx_sf = NVMA_DEFAULT_SF,
        .rx_sf = NVMA_DEFAULT_SF,
        .tx_bw = NVMA_DEFAULT_BW,
        .rx_bw = NVMA_DEFAULT_BW,
        .tx_iq = NVMA_DEFAULT_IQ,
        .rx_iq = NVMA_DEFAULT_IQ,
        .tx_cr = NVMA_DEFAULT_CR,
        .rx_cr = NVMA_DEFAULT_CR,
        .header_tx = NVMA_DEFAULT_HEADER_MODE,
        .header_rx = NVMA_DEFAULT_HEADER_MODE,
        .crc_tx = NVMA_DEFAULT_CRC,
        .crc_rx = NVMA_DEFAULT_CRC,
        .preamble_tx = NVMA_DEFAULT_PREAMBLE,
        .preamble_rx = NVMA_DEFAULT_PREAMBLE,
        .syncword_tx = NVMA_DEFAULT_SYNC_WORD,
        .syncword_rx = NVMA_DEFAULT_SYNC_WORD,
        .tx_period = NVMA_DEFAULT_TX_PERIOD,
        .rx_to_uart = NVMA_DEFAULT_RX_TO_UART,
        .tx_ldro = NVMA_DEFAULT_LDRO,
        .rx_ldro = NVMA_DEFAULT_LDRO,
        .rx_payload_length = NVMA_DEFAULT_RX_PLDLEN,
        .uart_baud = NVMA_DEFAULT_UART_BAUD,
        .rx_format = NVMA_DEFAULT_RX_FORMAT
    };
    NVMA_SetV2Defaults(&defaults);
    return defaults;
}

static int NVMA_WriteLocked(const nvma_config_t *next)
{
    ssize_t result = nvs_write(&storage, NVMA_NVS_ID, next, sizeof(*next));
    if (result < 0)
    {
        return (int)result;
    }

    /* nvs_write returns zero when the value was already stored. Verify both
     * newly written and unchanged records before acknowledging a setter. */
    nvma_config_t readback;
    result = nvs_read(&storage, NVMA_NVS_ID, &readback, sizeof(readback));
    if (result != sizeof(readback) || memcmp(next, &readback, sizeof(readback)) != 0)
    {
        return result < 0 ? (int)result : -EIO;
    }
    return 0;
}

static void NVMA_SaveLocked(void)
{
    if (read_only)
    {
        /* GSC refuses setters in this mode; keep the stored record intact. */
        LOG_WRN("Configuration is read-only, change not stored");
        return;
    }

    int result = NVMA_WriteLocked(&config);
    if (result != 0)
    {
        NVMA_Fatal(result);
    }
}

void NVMA_Init(void)
{
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    if (init_attempted)
    {
        k_mutex_unlock(&eeprom_mutex);
        return;
    }
    init_attempted = true;

    const struct flash_area *area = NULL;
    int init_error = flash_area_open(FIXED_PARTITION_ID(storage_partition), &area);
    if (init_error == 0 && !device_is_ready(area->fa_dev))
    {
        init_error = -ENODEV;
    }

    struct flash_pages_info page;
    if (init_error == 0)
    {
        init_error = flash_get_page_info_by_offs(area->fa_dev, area->fa_off, &page);
    }
    if (init_error == 0)
    {
        if (page.size > UINT16_MAX || page.size < 1024 ||
            area->fa_off % page.size != 0 || area->fa_size % page.size != 0 ||
            area->fa_size / page.size < 2 || area->fa_size / page.size > UINT16_MAX)
        {
            init_error = -EINVAL;
        }
        else
        {
            storage.flash_device = area->fa_dev;
            storage.offset = area->fa_off;
            storage.sector_size = page.size;
            storage.sector_count = area->fa_size / page.size;
            init_error = nvs_mount(&storage);
        }
    }

    bool migrated = false;
    if (init_error == 0)
    {
        memset(&config, 0, sizeof(config));
        ssize_t result = nvs_read(&storage, NVMA_NVS_ID, &config, sizeof(config));
        bool v1_record = (result == (ssize_t)NVMA_RECORD_V1_SIZE && config.version == 1);
        if (result == -ENOENT)
        {
            /* A new NVS has no record. InitDefaults writes the first one. */
            config_loaded = false;
        }
        else if (result != sizeof(config) && !v1_record)
        {
            init_error = result < 0 ? (int)result : -EBADMSG;
        }
        else if (config.magic != NVMA_INIT_MAGIC_VALUE ||
                 (config.version != NVMA_STORAGE_VERSION && !v1_record) ||
                 config.saved_packet_size > NVMA_MAX_PACKET_SIZE)
        {
            /* Unknown version or damaged record */
            init_error = -EBADMSG;
        }
        else
        {
            if (v1_record)
            {
                /* Keep every version 1 value, add the version 2 defaults */
                NVMA_SetV2Defaults(&config);
                migrated = true;
            }
            config_loaded = true;
        }
    }

    if (init_error == 0 && migrated)
    {
        /* Store the migrated record now, so a failed write shows at start-up
         * and not at the first setter. If it fails, the version 1 record
         * stays untouched and the dongle runs read-only on defaults. */
        init_error = NVMA_WriteLocked(&config);
        if (init_error == 0)
        {
            LOG_INF("Configuration migrated to version %d", NVMA_STORAGE_VERSION);
        }
    }

    if (area != NULL)
    {
        flash_area_close(area);
    }
    if (init_error != 0)
    {
        /* Do not erase the record: run on defaults without writing until
         * AT+FACTORY_RST explicitly replaces it. */
        LOG_ERR("Cannot load configuration (%d), running read-only on defaults", init_error);
        config = NVMA_Defaults();
        config_loaded = true;
        read_only = true;
    }
    k_mutex_unlock(&eeprom_mutex);
}

bool NVMA_InitDefaults(void)
{
    NVMA_Init();
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    if (!config_loaded)
    {
        /* Empty storage: the first record holds the defaults. */
        nvma_config_t defaults = NVMA_Defaults();
        int result = NVMA_WriteLocked(&defaults);
        config = defaults;
        config_loaded = true;
        if (result != 0)
        {
            LOG_ERR("Cannot persist default configuration (%d), running read-only", result);
            read_only = true;
        }
    }
    k_mutex_unlock(&eeprom_mutex);
    return true;
}

bool NVMA_IsReadOnly(void)
{
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    bool result = read_only;
    k_mutex_unlock(&eeprom_mutex);
    return result;
}

bool NVMA_FactoryReset(void)
{
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    if (!storage.ready)
    {
        k_mutex_unlock(&eeprom_mutex);
        return false;
    }

    /* One new record is the reset transaction. A power interruption leaves
     * either the preceding configuration or all defaults, never half of each. */
    nvma_config_t defaults = NVMA_Defaults();
    int result = NVMA_WriteLocked(&defaults);
    if (result == 0)
    {
        config = defaults;
        config_loaded = true;
        read_only = false;
    }
    else
    {
        LOG_ERR("Factory reset persistence failed: %d", result);
    }
    k_mutex_unlock(&eeprom_mutex);
    return result == 0;
}

#define NVMA_SCALAR_ACCESSORS(name, member, value_type)           \
    void NVMA_Set_##name(value_type value)                       \
    {                                                           \
        k_mutex_lock(&eeprom_mutex, K_FOREVER);                   \
        NVMA_RequireReadyLocked();                              \
        config.member = value;                                  \
        NVMA_SaveLocked();                                      \
        k_mutex_unlock(&eeprom_mutex);                           \
    }                                                           \
    void NVMA_Get_##name(value_type *value)                      \
    {                                                           \
        k_mutex_lock(&eeprom_mutex, K_FOREVER);                   \
        NVMA_RequireReadyLocked();                              \
        *value = (value_type)config.member;                      \
        k_mutex_unlock(&eeprom_mutex);                           \
    }

NVMA_SCALAR_ACCESSORS(LR_Freq_TX, freq_tx, uint32_t)
NVMA_SCALAR_ACCESSORS(LR_Freq_RX, freq_rx, uint32_t)
NVMA_SCALAR_ACCESSORS(LR_TX_Power, tx_power, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_TX_SF, tx_sf, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_RX_SF, rx_sf, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_TX_BW, tx_bw, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_RX_BW, rx_bw, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_TX_IQ, tx_iq, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_RX_IQ, rx_iq, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_TX_CR, tx_cr, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_RX_CR, rx_cr, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_HeaderMode_TX, header_tx, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_HeaderMode_RX, header_rx, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_CRC_TX, crc_tx, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_CRC_RX, crc_rx, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_PreamSize_TX, preamble_tx, uint16_t)
NVMA_SCALAR_ACCESSORS(LR_PreamSize_RX, preamble_rx, uint16_t)
NVMA_SCALAR_ACCESSORS(LR_SyncWord_TX, syncword_tx, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_SyncWord_RX, syncword_rx, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_Active_RX_To_UART, active_rx_to_uart, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_TX_Period_TX, tx_period, uint32_t)
NVMA_SCALAR_ACCESSORS(LR_TX_LDRO, tx_ldro, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_RX_LDRO, rx_ldro, uint8_t)
NVMA_SCALAR_ACCESSORS(LR_RX_PldLen, rx_payload_length, uint8_t)

#undef NVMA_SCALAR_ACCESSORS

bool NVMA_Set_LR_Saved_Packet(const uint8_t *pckt, uint16_t size)
{
    if (size > NVMA_MAX_PACKET_SIZE || (size != 0 && pckt == NULL))
    {
        return false;
    }
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    NVMA_RequireReadyLocked();
    /* Length and data go into one NVS record, so a reader or a power loss
     * sees either the previous packet or the new one. */
    config.saved_packet_size = size;
    memset(config.saved_packet, 0, sizeof(config.saved_packet));
    if (size != 0)
    {
        memcpy(config.saved_packet, pckt, size);
    }
    NVMA_SaveLocked();     // a failed write is fatal, see NVMA_SaveLocked
    k_mutex_unlock(&eeprom_mutex);
    return true;
}

uint16_t NVMA_Get_LR_Saved_Packet(uint8_t *pckt, size_t capacity)
{
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    NVMA_RequireReadyLocked();
    uint16_t size = (uint16_t)config.saved_packet_size;
    if (size > capacity || pckt == NULL)
    {
        size = 0;
    }
    if (size != 0)
    {
        memcpy(pckt, config.saved_packet, size);
    }
    k_mutex_unlock(&eeprom_mutex);
    return size;
}

void NVMA_Get_LR_Config(bool tx, NVMA_LoraConfig_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    NVMA_RequireReadyLocked();
    if (tx)
    {
        cfg->freq = config.freq_tx;
        cfg->power = (uint8_t)config.tx_power;
        cfg->sf = (uint8_t)config.tx_sf;
        cfg->bw = (uint8_t)config.tx_bw;
        cfg->cr = (uint8_t)config.tx_cr;
        cfg->iq = (uint8_t)config.tx_iq;
        cfg->header_mode = (uint8_t)config.header_tx;
        cfg->crc = (uint8_t)config.crc_tx;
        cfg->preamble = (uint16_t)config.preamble_tx;
        cfg->ldro = (uint8_t)config.tx_ldro;
        cfg->sync_word = (uint8_t)config.syncword_tx;
    }
    else
    {
        cfg->freq = config.freq_rx;
        cfg->sf = (uint8_t)config.rx_sf;
        cfg->bw = (uint8_t)config.rx_bw;
        cfg->cr = (uint8_t)config.rx_cr;
        cfg->iq = (uint8_t)config.rx_iq;
        cfg->header_mode = (uint8_t)config.header_rx;
        cfg->crc = (uint8_t)config.crc_rx;
        cfg->preamble = (uint16_t)config.preamble_rx;
        cfg->ldro = (uint8_t)config.rx_ldro;
        cfg->sync_word = (uint8_t)config.syncword_rx;
        cfg->payload_len = (uint8_t)config.rx_payload_length;
    }
    k_mutex_unlock(&eeprom_mutex);
}

void NVMA_Set_LR_Config(bool tx, const NVMA_LoraConfig_t *cfg)
{
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    NVMA_RequireReadyLocked();
    if (tx)
    {
        config.freq_tx = cfg->freq;
        config.tx_power = cfg->power;
        config.tx_sf = cfg->sf;
        config.tx_bw = cfg->bw;
        config.tx_cr = cfg->cr;
        config.tx_iq = cfg->iq;
        config.header_tx = cfg->header_mode;
        config.crc_tx = cfg->crc;
        config.preamble_tx = cfg->preamble;
        config.tx_ldro = cfg->ldro;
        config.syncword_tx = cfg->sync_word;
    }
    else
    {
        config.freq_rx = cfg->freq;
        config.rx_sf = cfg->sf;
        config.rx_bw = cfg->bw;
        config.rx_cr = cfg->cr;
        config.rx_iq = cfg->iq;
        config.header_rx = cfg->header_mode;
        config.crc_rx = cfg->crc;
        config.preamble_rx = cfg->preamble;
        config.rx_ldro = cfg->ldro;
        config.syncword_rx = cfg->sync_word;
        config.rx_payload_length = cfg->payload_len;
    }
    /* All fields of the command become durable in one record. */
    NVMA_SaveLocked();
    k_mutex_unlock(&eeprom_mutex);
}

void NVMA_Set_RX_To_UART(uint8_t active)
{
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    NVMA_RequireReadyLocked();
    config.rx_to_uart = active;
    NVMA_SaveLocked();
    k_mutex_unlock(&eeprom_mutex);
}

void NVMA_Get_RX_TO_UART(uint8_t *active)
{
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    NVMA_RequireReadyLocked();
    *active = config.rx_to_uart;
    k_mutex_unlock(&eeprom_mutex);
}

bool NVMA_Is_Valid_Baud(uint32_t baud)
{
    const uint32_t valid_bauds[] = {9600, 19200, 38400, 57600, 115200, 230400};
    for (size_t i = 0; i < ARRAY_SIZE(valid_bauds); i++)
    {
        if (baud == valid_bauds[i])
        {
            return true;
        }
    }
    return false;
}

void NVMA_Set_UART_Baud(uint32_t baud)
{
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    NVMA_RequireReadyLocked();
    config.uart_baud = baud;
    NVMA_SaveLocked();
    k_mutex_unlock(&eeprom_mutex);
}

void NVMA_Get_UART_Baud(uint32_t *baud)
{
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    NVMA_RequireReadyLocked();
    *baud = config.uart_baud;
    k_mutex_unlock(&eeprom_mutex);
    if (!NVMA_Is_Valid_Baud(*baud))
    {
        *baud = NVMA_DEFAULT_UART_BAUD;
    }
}

void NVMA_Set_RX_Format(uint8_t format)
{
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    NVMA_RequireReadyLocked();
    config.rx_format = format;
    NVMA_SaveLocked();
    k_mutex_unlock(&eeprom_mutex);
}

void NVMA_Get_RX_Format(uint8_t *format)
{
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    NVMA_RequireReadyLocked();
    *format = config.rx_format;
    k_mutex_unlock(&eeprom_mutex);
    if (*format > RX_FORMAT_ASCII)
    {
        *format = RX_FORMAT_HEX;
    }
}

void NVMA_Get_FSK_Config(bool tx, NVMA_GfskConfig_t *cfg)
{
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    NVMA_RequireReadyLocked();
    *cfg = tx ? config.gfsk_tx : config.gfsk_rx;
    k_mutex_unlock(&eeprom_mutex);
}

void NVMA_Set_FSK_Config(bool tx, const NVMA_GfskConfig_t *cfg)
{
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    NVMA_RequireReadyLocked();
    if (tx)
    {
        config.gfsk_tx = *cfg;
    }
    else
    {
        config.gfsk_rx = *cfg;
    }
    /* All fields of the command become durable in one record. */
    NVMA_SaveLocked();
    k_mutex_unlock(&eeprom_mutex);
}

uint8_t NVMA_Get_Modem(bool tx)
{
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    NVMA_RequireReadyLocked();
    uint32_t modem = tx ? config.tx_modem : config.rx_modem;
    k_mutex_unlock(&eeprom_mutex);
    return (modem == NVMA_MODEM_GFSK) ? NVMA_MODEM_GFSK : NVMA_MODEM_LORA;
}

void NVMA_Set_Modem(bool tx, uint8_t modem)
{
    k_mutex_lock(&eeprom_mutex, K_FOREVER);
    NVMA_RequireReadyLocked();
    if (tx)
    {
        config.tx_modem = modem;
    }
    else
    {
        config.rx_modem = modem;
    }
    NVMA_SaveLocked();
    k_mutex_unlock(&eeprom_mutex);
}
