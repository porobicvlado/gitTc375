#include <string.h>
#include <stdio.h>

#include "App_UartTasks.h"
#include "Asclin/Asc/IfxAsclin_Asc.h"
#include "IfxAsclin_PinMap.h"
#include "App_Config.h"
#include "App_Rtc.h"
#include "eeprom5.h"

/*-------------------------------------------------- Globals -----------------------------------------------------*/
SemaphoreHandle_t g_uartRxSem   = NULL;
QueueHandle_t     g_uartTxQueue = NULL;

static IfxAsclin_Asc     g_ascHandle;
static uint8_t           g_rxBuf[UART_RX_RINGBUF_SIZE];
static volatile uint16_t g_rxHead = 0, g_rxTail = 0;

#define UART_MODULE   (&MODULE_ASCLIN0)
#define UART_TX_PIN   (&IfxAsclin0_TX_P14_0_OUT)
#define UART_RX_PIN   (&IfxAsclin0_RXA_P14_1_IN)

volatile sint32 g_uartVar = 0;

#define UART_CMD_BUF_SIZE 32
static char    g_cmdBuf[UART_CMD_BUF_SIZE];
static uint8_t g_cmdLen = 0;

/* Command prefix lengths (string literal length without '\0') */
#define TESTVAR_LENGTH          (sizeof("testvar=") - 1u)
#define SET_TIME_LENGTH         (sizeof("set_time=") - 1u)
#define SET_DATE_LENGTH         (sizeof("set_date=") - 1u)
#define EEPROM_WRITE_LENGTH     (sizeof("eeprom_write=") - 1u)
#define EEPROM_READ_LENGTH      (sizeof("eeprom_read=") - 1u)

#define EEPROM_READ_MAX_LEN     64u             /* max bytes per eeprom_read command */
#define EEPROM_BYTES_PER_LINE   16u             /* bytes per output line             */

/* Forward declarations of static helpers used by init_uart / ISR below */
static void    uart_rx_buffer_push(uint8_t ch);
static uint8_t uart_rx_buffer_pop(void);
static void    uart_send_msg(const char *data, uint16_t len);

/*-------------------------------------------------- Hardware init ------------------------------------------------*/
void init_uart(void)
{
    IfxAsclin_Asc_Config ascConfig;
    IfxAsclin_Asc_initModuleConfig(&ascConfig, UART_MODULE);

    ascConfig.baudrate.baudrate = (float32)UART_BAUDRATE;
    ascConfig.baudrate.oversampling         = IfxAsclin_OversamplingFactor_16;
    ascConfig.bitTiming.medianFilter        = IfxAsclin_SamplesPerBit_three;
    ascConfig.bitTiming.samplePointPosition = IfxAsclin_SamplePointPosition_8;

    const IfxAsclin_Asc_Pins pins = {
        NULL_PTR, IfxPort_InputMode_pullUp,
        UART_RX_PIN, IfxPort_InputMode_pullUp,
        NULL_PTR, IfxPort_OutputMode_pushPull,
        UART_TX_PIN, IfxPort_OutputMode_pushPull,
        IfxPort_PadDriver_cmosAutomotiveSpeed1
    };
    ascConfig.pins = &pins;

    ascConfig.interrupt.txPriority = 0;
    ascConfig.interrupt.rxPriority = ISR_PRIORITY_UART_RX;
    ascConfig.interrupt.erPriority = 0;
    ascConfig.interrupt.typeOfService = IfxCpu_Irq_getTos(IfxCpu_getCoreIndex());

    IfxAsclin_Asc_initModule(&g_ascHandle, &ascConfig);

    UART_MODULE->FLAGSSET.B.TFLS = 1;
}

/*-------------------------------------------------- ISR -----------------------------------------------------------*/
IFX_INTERRUPT(UART0_RxISR, 0, ISR_PRIORITY_UART_RX);
void UART0_RxISR(void)
{
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;

    while (UART_MODULE->RXFIFOCON.B.FILL > 0)
    {
        uint8_t ch = (uint8_t)IfxAsclin_readRxData(UART_MODULE);
        uart_rx_buffer_push(ch);
    }
    IfxAsclin_clearRxFifoFillLevelFlag(UART_MODULE);

    xSemaphoreGiveFromISR(g_uartRxSem, &xHigherPriorityTaskWoken);
    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

/*-------------------------------------------------- Ring buffer helpers -------------------------------------------*/
static void uart_rx_buffer_push(uint8_t ch)
{
    uint16_t next = (uint16_t)((g_rxHead + 1u) & (UART_RX_RINGBUF_SIZE - 1u));
    if (next != g_rxTail)
    {
        g_rxBuf[g_rxHead] = ch;
        g_rxHead = next;
    }
}

static uint8_t uart_rx_buffer_pop(void)
{
    uint8_t ch = 0;
    if (g_rxHead != g_rxTail)
    {
        ch = g_rxBuf[g_rxTail];
        g_rxTail = (uint16_t)((g_rxTail + 1u) & (UART_RX_RINGBUF_SIZE - 1u));
    }
    return ch;
}

static void uart_send_msg(const char *data, uint16_t len)
{
    UartTxMsg_t msg;

    if (len > UART_TX_MSG_MAX_LEN)
    {
        len = UART_TX_MSG_MAX_LEN;
    }

    memcpy(msg.data, data, len);
    msg.len = len;

    (void)xQueueSend(g_uartTxQueue, &msg, portMAX_DELAY);
}

/*-------------------------------------------------- Tasks ---------------------------------------------------------*/
void task_uart_rx(void *arg)
{
    (void)arg;

    for (;;)
    {
        xSemaphoreTake(g_uartRxSem, portMAX_DELAY);
        while (g_rxHead != g_rxTail)
        {
            uint8_t ch = uart_rx_buffer_pop();

            if ((ch == '\r') || (ch == '\n'))
            {
                if (g_cmdLen > 0)
                {
                    g_cmdBuf[g_cmdLen] = '\0';
                    uart_process_command(g_cmdBuf);
                    g_cmdLen = 0;
                }
            }
            else if ((ch == 0x08u) || (ch == 0x7Fu))        /* Backspace / DEL - remove last char */
            {
                if (g_cmdLen > 0)
                {
                    g_cmdLen--;
                }
            }
            else if ((ch >= 0x20u) && (ch <= 0x7Eu))        /* printable ASCII only */
            {
                if (g_cmdLen < (UART_CMD_BUF_SIZE - 1u))
                {
                    g_cmdBuf[g_cmdLen++] = (char)ch;
                }
            }
            /* all other control characters (e.g. 0x03 Ctrl+C) are ignored */
        }
    }
}

void task_uart_tx(void *arg)
{
    UartTxMsg_t msg;
    (void)arg;

    for (;;)
    {
        xQueueReceive(g_uartTxQueue, &msg, portMAX_DELAY);
        for (uint16_t i = 0; i < msg.len; i++)
        {
            while (IfxAsclin_getTxFifoFillLevelFlagStatus(UART_MODULE) != TRUE)
            {
            }
            IfxAsclin_clearTxFifoFillLevelFlag(UART_MODULE);
            IfxAsclin_writeTxData(UART_MODULE, (uint8_t)msg.data[i]);
        }
    }
}

/*-------------------------------------------------- Public API ----------------------------------------------------*/
uint8_t uart_receive_char(void)
{
    uint8_t ch;
    while (g_rxHead == g_rxTail)
    {
        xSemaphoreTake(g_uartRxSem, portMAX_DELAY);
    }
    ch = uart_rx_buffer_pop();
    return ch;
}

void uart_send_string(const char *str)
{
    uart_send_msg(str, (uint16_t)strlen(str));
}

void uart_send_uint(uint32 value)
{
    char   buf[UART_TX_MSG_MAX_LEN];
    char   digits[10];
    uint8  count = 0;
    uint32 v = value;
    uint16_t idx = 0;

    if (v == 0)
    {
        digits[count++] = '0';
    }
    else
    {
        while (v > 0 && count < sizeof(digits))
        {
            digits[count++] = (char)('0' + (v % 10u));
            v /= 10u;
        }
    }

    while ((count > 0) && (idx < sizeof(buf)))
    {
        count--;
        buf[idx++] = digits[count];
    }

    uart_send_msg(buf, idx);
}

static boolean parse_uint(const char **p, unsigned *out)
{
    unsigned v = 0;

    if ((**p < '0') || (**p > '9'))
    {
        return FALSE;
    }
    while ((**p >= '0') && (**p <= '9'))
    {
        v = v * 10u + (unsigned)(**p - '0');
        (*p)++;
    }
    *out = v;
    return TRUE;
}

/* Parse unsigned number: decimal (14), hex (0x0E) or binary (0b1110) */
static boolean parse_num(const char **p, uint32 *out)
{
    uint32  base = 10u;
    uint32  v    = 0u;
    boolean any  = FALSE;

    if (((*p)[0] == '0') && (((*p)[1] == 'x') || ((*p)[1] == 'X')))
    {
        base = 16u;
        *p += 2;
    }
    else if (((*p)[0] == '0') && (((*p)[1] == 'b') || ((*p)[1] == 'B')))
    {
        base = 2u;
        *p += 2;
    }

    for (;;)
    {
        char   c = **p;
        uint32 d;

        if ((c >= '0') && (c <= '9'))      { d = (uint32)(c - '0'); }
        else if ((c >= 'a') && (c <= 'f')) { d = (uint32)(c - 'a') + 10u; }
        else if ((c >= 'A') && (c <= 'F')) { d = (uint32)(c - 'A') + 10u; }
        else                               { break; }

        if (d >= base)
        {
            break;
        }
        if (v > ((0xFFFFFFFFu - d) / base))
        {
            return FALSE;                                       /* overflow */
        }
        v = (v * base) + d;
        any = TRUE;
        (*p)++;
    }

    if (any)
    {
        *out = v;
    }
    return any;
}

/* eeprom_write=ADDR:BYTE - write one byte and verify by reading it back */
static void eeprom_cmd_write(const char *args)
{
    const char *p = args;
    uint32      addr;
    uint32      val;
    uint8       byte;
    uint8       check = 0;
    char        resp[UART_TX_MSG_MAX_LEN];

    if (!(parse_num(&p, &addr) && (*p++ == ':') &&
          parse_num(&p, &val) && (*p == '\0') &&
          (addr <= EEPROM5_MEMORY_ADDR_END) && (val <= 0xFFu)))
    {
        uart_send_string("ERR: eeprom_write=ADDR:BYTE\r\n");
        return;
    }

    byte = (uint8)val;

    if ((eeprom5_write(addr, &byte, 1u) != EEPROM5_OK) ||
        (eeprom5_read(addr, &check, 1u) != EEPROM5_OK))
    {
        uart_send_string("ERR: EEPROM access failed\r\n");
        return;
    }

    if (check != byte)
    {
        (void)snprintf(resp, sizeof(resp), "ERR: verify @0x%05lX: wrote %02X, read %02X\r\n",
                       (unsigned long)addr, (unsigned)byte, (unsigned)check);
    }
    else
    {
        (void)snprintf(resp, sizeof(resp), "EEPROM[0x%05lX] = 0x%02X\r\n",
                       (unsigned long)addr, (unsigned)byte);
    }
    uart_send_string(resp);
}

/* eeprom_read=ADDR:LEN - read LEN bytes, print as hex dump (16 bytes per line) */
static void eeprom_cmd_read(const char *args)
{
    const char *p = args;
    uint32      addr;
    uint32      len;
    uint8       data[EEPROM_BYTES_PER_LINE];
    char        line[UART_TX_MSG_MAX_LEN];

    if (!(parse_num(&p, &addr) && (*p++ == ':') &&
          parse_num(&p, &len) && (*p == '\0') &&
          (len >= 1u) && (len <= EEPROM_READ_MAX_LEN) &&
          (addr <= EEPROM5_MEMORY_ADDR_END) && (len <= (EEPROM5_MEMORY_SIZE - addr))))
    {
        uart_send_string("ERR: eeprom_read=ADDR:LEN (LEN 1-64)\r\n");
        return;
    }

    while (len > 0u)
    {
        uint32 chunk = (len > EEPROM_BYTES_PER_LINE) ? EEPROM_BYTES_PER_LINE : len;
        uint32 i;
        int    k;

        if (eeprom5_read(addr, data, chunk) != EEPROM5_OK)
        {
            uart_send_string("ERR: EEPROM access failed\r\n");
            return;
        }

        /* "0000E: A5 42 ..." -> max 6 + 16*3 + 2 = 56 chars, fits in one UART message */
        k = snprintf(line, sizeof(line), "%05lX:", (unsigned long)addr);
        for (i = 0; i < chunk; i++)
        {
            k += snprintf(line + k, sizeof(line) - (size_t)k, " %02X", (unsigned)data[i]);
        }
        k += snprintf(line + k, sizeof(line) - (size_t)k, "\r\n");
        uart_send_msg(line, (uint16_t)k);

        addr += chunk;
        len  -= chunk;
    }
}

void uart_process_command(const char *cmd)
{
    {
        char   dbg[UART_TX_MSG_MAX_LEN];
        size_t i = 0;

        while (cmd[i] != '\0')
        {
            size_t j;
            int    k = snprintf(dbg, sizeof(dbg), "HEX:");

            for (j = 0; (j < 16u) && (cmd[i] != '\0'); j++, i++)
            {
                k += snprintf(dbg + k, sizeof(dbg) - (size_t)k, " %02X", (unsigned)(uint8)cmd[i]);
            }
            k += snprintf(dbg + k, sizeof(dbg) - (size_t)k, "\r\n");
            uart_send_msg(dbg, (uint16_t)k);
        }
    }

    if (strncmp(cmd, "testvar=", TESTVAR_LENGTH) == 0)
    {
        const char *numStr = cmd + TESTVAR_LENGTH;
        sint32 sign   = 1;
        sint32 result = 0;
        char   resp[UART_TX_MSG_MAX_LEN];
        int    n;

        if (*numStr == '-')
        {
            sign = -1;
            numStr++;
        }

        while (*numStr >= '0' && *numStr <= '9')
        {
            result = result * 10 + (sint32)(*numStr - '0');
            numStr++;
        }

        g_uartVar = sign * result;

        n = snprintf(resp, sizeof(resp), "testvar=%ld\r\n", (long)g_uartVar);
        if (n > 0)
        {
            uart_send_msg(resp, (uint16_t)n);
        }
    }
    else if (strcmp(cmd, "get_time") == 0)
    {
        rtc_print_time();
    }
    else if (strcmp(cmd, "get_date") == 0)
    {
        rtc_print_date();
    }
    else if (strncmp(cmd, "set_time=", SET_TIME_LENGTH) == 0)           /* set_time=HH:MM:SS */
    {
        const char *p = cmd + SET_TIME_LENGTH;
        unsigned h, m, s;

        if (parse_uint(&p, &h) && (*p++ == ':') &&
            parse_uint(&p, &m) && (*p++ == ':') &&
            parse_uint(&p, &s) && (h < 24) && (m < 60) && (s < 60))
        {
            rtc_set_time((uint8)h, (uint8)m, (uint8)s);
            rtc_print_time();
        }
        else
        {
            uart_send_string("ERR: set_time=HH:MM:SS\r\n");
        }
    }
    else if (strncmp(cmd, "set_date=", SET_DATE_LENGTH) == 0)           /* set_date=DD.MM.YYYY */
    {
        const char *p = cmd + SET_DATE_LENGTH;
        unsigned d, mo, y;

        if (parse_uint(&p, &d) && (*p++ == '.') &&
            parse_uint(&p, &mo) && (*p++ == '.') &&
            parse_uint(&p, &y) && rtc_set_date((uint8)d, (uint8)mo, (uint16)y))
        {
            rtc_print_date();
        }
        else
        {
            uart_send_string("ERR: set_date=DD.MM.YYYY\r\n");
        }
    }
    else if (strncmp(cmd, "eeprom_write=", EEPROM_WRITE_LENGTH) == 0)   /* eeprom_write=ADDR:BYTE */
    {
        eeprom_cmd_write(cmd + EEPROM_WRITE_LENGTH);
    }
    else if (strncmp(cmd, "eeprom_read=", EEPROM_READ_LENGTH) == 0)     /* eeprom_read=ADDR:LEN */
    {
        eeprom_cmd_read(cmd + EEPROM_READ_LENGTH);
    }
    else if (strcmp(cmd, "regs") == 0)
    {
        rtc_print_regs();
    }
}
