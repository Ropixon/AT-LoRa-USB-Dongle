/* Run the production AT_cmd.c against an in-memory serial transport. These
 * tests deliberately do not model an RTOS, radio, or persistent storage. */
#include "main.h"
#include "AT_cmd.h"
#include "NVMA.h"
#include "semphr.h"

#include <stdio.h>

UART_HandleTypeDef huart1;

static uint8_t rx_buffer[MAX_UART_RX_BUFFER];
static uint8_t tx_buffer[MAX_UART_TX_BUFFER];
static char output[32768];
static size_t output_length;
static SP_Context_t *platform_context;
static unsigned int completed;
static unsigned int uart_errors;
static unsigned int resets;
static uint32_t delay_ms;
static unsigned int forwards;
static eATCommands forwarded_command;
static char forwarded_params[MAX_UART_RX_BUFFER];
static uint16_t forwarded_size;
static bool accept_forward = true;
static bool factory_success = true;
static int binary_semaphore;
static unsigned int semaphores_created;
static unsigned int checks;

#define CHECK(condition)                                              \
    do                                                               \
    {                                                                \
        checks++;                                                    \
        if (!(condition))                                            \
        {                                                            \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition); \
            exit(EXIT_FAILURE);                                      \
        }                                                            \
    } while (0)

void Error_Handler(void)
{
    CHECK(false);
}

void osDelay(uint32_t milliseconds)
{
    delay_ms += milliseconds;
}

void NVIC_SystemReset(void)
{
    resets++;
}

uint32_t HAL_GetUIDw0(void)
{
    return 0x11223344;
}

uint32_t HAL_GetUIDw1(void)
{
    return 0xAABBCCDD;
}

uint32_t HAL_GetUIDw2(void)
{
    return 0;
}

SemaphoreHandle_t xSemaphoreCreateBinary(void)
{
    semaphores_created++;
    return &binary_semaphore;
}

int xSemaphoreGive(SemaphoreHandle_t semaphore)
{
    CHECK(semaphore == &binary_semaphore);
    *semaphore = 1;
    return 1;
}

bool NVMA_FactoryReset(void)
{
    return factory_success;
}

bool SP_PlatformInit(SP_Context_t *context)
{
    platform_context = context;
    return true;
}

HAL_StatusTypeDef SP_HandleUARTError(SP_Context_t *context)
{
    CHECK(context == platform_context);
    uart_errors++;
    return HAL_OK;
}

bool SP_RxComplete(SP_Context_t *context, uint16_t size)
{
    CHECK(context == platform_context);
    for (uint16_t i = 0; i < size; i++)
    {
        CHECK(rx_buffer[i] == 0);
    }
    completed++;
    return true;
}

void SP_SendString(const char *response)
{
    size_t size = strlen(response);
    CHECK(output_length + size < sizeof(output));
    memcpy(output + output_length, response, size + 1);
    output_length += size;
}

static bool Forward(char *params, eATCommands command, uint16_t size)
{
    forwards++;
    forwarded_command = command;
    forwarded_size = size;
    CHECK(strlen(params) < sizeof(forwarded_params));
    strcpy(forwarded_params, params);
    return accept_forward;
}

static void ClearOutput(void)
{
    output_length = 0;
    output[0] = '\0';
    forwards = 0;
    forwarded_params[0] = '\0';
}

static void Feed(const char *command)
{
    size_t length = strlen(command);
    CHECK(length < sizeof(rx_buffer));
    ClearOutput();
    memcpy(rx_buffer, command, length + 1);
    unsigned int previous_completed = completed;
    AT_HandleATCommand((uint16_t)length);
    CHECK(completed == previous_completed + 1);
}

static void ExpectOutput(const char *expected)
{
    CHECK(output_length == strlen(expected));
    CHECK(strcmp(output, expected) == 0);
}

static void CheckCrlf(const char *text)
{
    for (size_t i = 0; text[i] != '\0'; i++)
    {
        if (text[i] == '\n')
        {
            CHECK(i != 0 && text[i - 1] == '\r');
        }
        if (text[i] == '\r')
        {
            CHECK(text[i + 1] == '\n');
        }
    }
}

int main(void)
{
    AT_cmd_t context =
    {
        .sp_ctx =
        {
            .phuart = &huart1,
            .rxStorage = {.raw_data = rx_buffer, .size = sizeof(rx_buffer)},
            .txStorage = {.raw_data = tx_buffer, .size = sizeof(tx_buffer)}
        },
        .onDataReceivedFromISR = Forward
    };
    AT_Init(&context);
    CHECK(platform_context != &context.sp_ctx);
    CHECK(platform_context->phuart == &huart1);
    CHECK(platform_context->rxStorage.raw_data == rx_buffer);
    CHECK(platform_context->txStorage.raw_data == tx_buffer);
    CHECK(platform_context->rxStorage.size == sizeof(rx_buffer));
    CHECK(semaphores_created == 1);

    Feed("AT+CAPS\r\n");
    ExpectOutput("+CAPS:HOST_V1,TX_DONE,RX_TO_UART,RX_FORMAT,RX_SNR,RADIO_ERR,TX_SAVED,TX_CW,TX_LBT,CAD,TOA,UART_BAUD\r\n");
    CHECK(forwards == 0);

    Feed("AT+IDENTIFY\r\n");
    const char *prefix = "Ropixon AT-USB LoRa Dongle, FW: v1.4.0, HW: 868 MHz XTAL host-test, Build: ";
    CHECK(strncmp(output, prefix, strlen(prefix)) == 0);
    const char *uid = strstr(output, "UID: ");
    CHECK(uid != NULL);
    CHECK(strcmp(uid, "UID: 00000000AABBCCDD11223344\r\n") == 0);
    CheckCrlf(output);
    CHECK(forwards == 0);

    Feed("at+lr_rx_freq?\r\n\r\n");
    ExpectOutput("");
    CHECK(forwards == 1);
    CHECK(forwarded_command == SYS_CMD_RX_FREQ);
    CHECK(strcmp(forwarded_params, "?") == 0);
    CHECK(forwarded_size == strlen("at+lr_rx_freq?\r\n\r\n"));

    Feed("AT+RF_TX_TXT=Hello,=World\r\n");
    ExpectOutput("");
    CHECK(forwards == 1);
    CHECK(forwarded_command == SYS_CMD_RF_TX_TXT);
    CHECK(strcmp(forwarded_params, "Hello,=World") == 0);

    Feed("AT+RF_CAD");
    ExpectOutput("");
    CHECK(forwards == 1 && forwarded_command == SYS_CMD_RF_CAD);
    CHECK(forwarded_params[0] == '\0');

    Feed("AT+LR_TX_FREQ");
    ExpectOutput("ERROR - Missing parameters\r\n");
    CHECK(forwards == 0);

    const char *invalid[] = {"ATXYZ", "AT+LR_TX_FREQUENCY=1", "AT+CAPSX", " AT", "garbage"};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++)
    {
        Feed(invalid[i]);
        ExpectOutput("ERROR - Unknown command\r\n");
        CHECK(forwards == 0);
    }

    accept_forward = false;
    Feed("AT+RF_TX_HEX=0102\r\n");
    ExpectOutput("ERROR - Previous data was not processed yet!\r\n");
    CHECK(forwards == 1);
    accept_forward = true;

    context.onDataReceivedFromISR = NULL;
    AT_Init(&context);
    Feed("AT+RF_CAD");
    ExpectOutput("ERROR - No handler for this command\r\n");
    context.onDataReceivedFromISR = Forward;
    AT_Init(&context);
    CHECK(semaphores_created == 1);

    char maximum_packet[sizeof("AT+RF_TX_HEX=") + 510];
    strcpy(maximum_packet, "AT+RF_TX_HEX=");
    memset(maximum_packet + strlen(maximum_packet), 'A', 510);
    maximum_packet[sizeof(maximum_packet) - 1] = '\0';
    Feed(maximum_packet);
    ExpectOutput("");
    CHECK(forwards == 1 && forwarded_command == SYS_CMD_RF_TX_HEX);
    CHECK(strlen(forwarded_params) == 510);

    Feed("AT\r\n");
    CHECK(strncmp(output, "\r\nSupported AT commands:\r\n", 26) == 0);
    CHECK(strstr(output, "+TX:DONE - RF transmission finished\r\n") != NULL);
    CHECK(strstr(output, "+CAD:FREE|BUSY|ERROR") != NULL);
    CHECK(strstr(output, "+RADIO:ERROR") != NULL);
    CHECK(strcmp(output, "OK\r\n") != 0);
    CheckCrlf(output);
    char help_output[sizeof(output)];
    strcpy(help_output, output);
    Feed("AT+HELP\r\n");
    ExpectOutput(help_output);

    ClearOutput();
    AT_HandleUartError();
    CHECK(uart_errors == 1);
    ExpectOutput("ERROR - UART error\r\n");

    Feed("AT+FACTORY_RST\r\n");
    ExpectOutput("OK\r\nFactory reset complete. Rebooting...\r\n");
    CHECK(resets == 1 && delay_ms == 100);
    factory_success = false;
    Feed("AT+FACTORY_RST\r\n");
    ExpectOutput("ERROR: Factory reset failed\r\n");
    CHECK(resets == 1 && delay_ms == 100);

    Feed("AT+SYS_RESTART");
    ExpectOutput("");
    CHECK(resets == 2);

    printf("AT parser contract: %u checks passed\n", checks);
    return EXIT_SUCCESS;
}
